#include "FormatCoordinatorBridge.h"
#include "MusicFileRateBridge.h"
#include "PolicyTables.h"
#include "SourceToSink.h"
#include "SerialQueueSources.hpp"
#include "UnfairLock.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

#include "FixedText.hpp"
#include "FormatCoordinatorBridgePack.hpp"

namespace {

using quantap::format_coordinator::appendCFString;
using quantap::format_coordinator::appendCString;
using quantap::format_coordinator::packNumber;
using quantap::format_coordinator::packUserInfo;

template <typename Fn>
struct CallbackSlot {
    Fn fn = nullptr;
    void* ctx = nullptr;
    QuantapFormatCoordinatorReleaseCtxFn release = nullptr;
    CallbackSlot(Fn inFn, void* inCtx, QuantapFormatCoordinatorReleaseCtxFn inRelease)
        : fn(inFn), ctx(inCtx), release(inRelease) {}
    CallbackSlot(const CallbackSlot&) = delete;
    CallbackSlot& operator=(const CallbackSlot&) = delete;
    ~CallbackSlot() {
        if (release != nullptr) release(ctx);
    }
};

using PlayerInfoCallback = CallbackSlot<QuantapFormatCoordinatorPlayerInfoFn>;
using PlaybackCallback = CallbackSlot<QuantapFormatCoordinatorPlaybackFn>;

struct CoordinatorState {
    std::weak_ptr<CoordinatorState> self;
    std::atomic<bool> alive{true};
    quantap::support::UnfairLock lock;
    int32_t isPlaying = 0;
    int32_t playerInfoSeen = 0;
    int32_t wasPlaying = 0;
    std::atomic<int32_t> publishedPlaying{0};
    std::atomic<int32_t> publishedPlayerInfoSeen{0};
    int started = 0;
    dispatch_queue_t applyQueue = nullptr;
    quantap::support::OwnedSerialQueue fallbackQueue{"com.quantap.music.playerinfo"};
    std::shared_ptr<PlayerInfoCallback> infoSlot;
    std::shared_ptr<PlaybackCallback> playbackSlot;

    CoordinatorState() = default;
    CoordinatorState(const CoordinatorState&) = delete;
    CoordinatorState& operator=(const CoordinatorState&) = delete;
    ~CoordinatorState() {
        CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetDistributedCenter(), this);
        if (applyQueue != nullptr) dispatch_release(applyQueue);
    }
};

dispatch_queue_t infoQueue(CoordinatorState* c) {
    if (c == nullptr) return nullptr;
    quantap::support::UnfairLockGuard guard(c->lock);
    const dispatch_queue_t custom = c->applyQueue;
    const dispatch_queue_t fallback = c->fallbackQueue.get();
    return custom != nullptr ? custom : fallback;
}

int applyPlaybackLocked(CoordinatorState* c, int playing) {
    c->isPlaying = playing != 0 ? 1 : 0;
    c->playerInfoSeen = 1;
    c->publishedPlaying.store(c->isPlaying, std::memory_order_release);
    c->publishedPlayerInfoSeen.store(1, std::memory_order_release);
    const int changed = c->isPlaying != c->wasPlaying ? 1 : 0;
    c->wasPlaying = c->isPlaying;
    return changed;
}

struct PlaybackDeliverContext {
    std::shared_ptr<CoordinatorState> state;
    std::shared_ptr<PlaybackCallback> slot;
    int playing = 0;
};

void deliverPlaybackOnMain(PlaybackDeliverContext* ctx) {
    if (ctx != nullptr && ctx->state && ctx->slot && ctx->slot->fn != nullptr &&
        ctx->state->alive.load(std::memory_order_acquire)) {
        ctx->slot->fn(ctx->slot->ctx, ctx->playing);
    }
}

void firePlaybackIfChanged(const std::shared_ptr<CoordinatorState>& state, int playing, int changed) {
    if (!state || changed == 0 || !state->alive.load(std::memory_order_acquire)) return;
    std::shared_ptr<PlaybackCallback> slot;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        slot = state->playbackSlot;
    }
    if (!slot || slot->fn == nullptr) return;
    quantap::support::dispatchAsyncOwned<PlaybackDeliverContext, deliverPlaybackOnMain>(
        dispatch_get_main_queue(),
        std::make_unique<PlaybackDeliverContext>(PlaybackDeliverContext{state, std::move(slot), playing}));
}

struct ApplyPlaybackContext {
    std::shared_ptr<CoordinatorState> state;
    int playing = 0;
};

void runApplyPlayback(ApplyPlaybackContext* ctx) {
    if (ctx == nullptr || !ctx->state || !ctx->state->alive.load(std::memory_order_acquire)) return;
    int changed = 0;
    {
        quantap::support::UnfairLockGuard guard(ctx->state->lock);
        changed = applyPlaybackLocked(ctx->state.get(), ctx->playing);
    }
    firePlaybackIfChanged(ctx->state, ctx->playing, changed);
}

int extractLocalFileLocation(CFDictionaryRef userInfo, char* out, size_t cap) {
    if (userInfo == nullptr || out == nullptr || cap == 0) return 0;
    out[0] = '\0';
    const void* raw = CFDictionaryGetValue(userInfo, CFSTR("Location"));
    if (raw == nullptr || CFGetTypeID(raw) != CFStringGetTypeID()) return 0;
    CFURLRef url = CFURLCreateWithString(kCFAllocatorDefault, static_cast<CFStringRef>(raw), nullptr);
    if (url == nullptr) return 0;
    int ok = 0;
    CFStringRef scheme = CFURLCopyScheme(url);
    if (scheme != nullptr) {
        if (CFStringCompare(scheme, CFSTR("file"), kCFCompareCaseInsensitive) == kCFCompareEqualTo &&
            CFURLGetFileSystemRepresentation(
                url, true, reinterpret_cast<UInt8*>(out), static_cast<CFIndex>(cap))) {
            ok = out[0] != '\0' ? 1 : 0;
        }
        CFRelease(scheme);
    }
    CFRelease(url);
    return ok;
}

void handlePlayerInfo(const std::shared_ptr<CoordinatorState>& state, CFDictionaryRef userInfo) {
    if (!state || !state->alive.load(std::memory_order_acquire)) return;
    std::vector<char> packed;
    packed.reserve(512);
    packUserInfo(userInfo, &packed);
    QuantapMusicPlayerInfo info{};
    quantap_music_player_info_fill_from_packed(packed.data(), static_cast<int>(packed.size()), &info);
    char locPath[1024];
    const int probedLocal =
        extractLocalFileLocation(userInfo, locPath, sizeof(locPath)) != 0 &&
        quantap_music_player_info_attach_file_rate_from_location(&info, locPath) != 0;
    if (probedLocal == 0 && info.playingCode == 1 &&
        quantap_music_file_rate_query_on_player_info(quantap_sourcesink_is_playing()) != 0) {
        quantap_music_player_info_attach_file_rate(&info);
    }
    double seconds = 0;
    if (quantap_music_player_info_playback_position(
            packed.data(), static_cast<int>(packed.size()), &seconds) != 0) {
        quantap_music_player_position_note(seconds);
    }
    std::shared_ptr<PlayerInfoCallback> slot;
    dispatch_queue_t applyQueue = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        slot = state->infoSlot;
        applyQueue = state->applyQueue;
    }
    if (slot && slot->fn != nullptr) slot->fn(slot->ctx, &info);
    if (info.playingCode >= 0) {
        const int playing = info.playingCode != 0 ? 1 : 0;
        const dispatch_queue_t q = applyQueue != nullptr ? applyQueue : dispatch_get_main_queue();
        quantap::support::dispatchAsyncOwned<ApplyPlaybackContext, runApplyPlayback>(
            q, std::make_unique<ApplyPlaybackContext>(ApplyPlaybackContext{state, playing}));
    }
}

struct PlayerInfoNotificationContext {
    std::shared_ptr<CoordinatorState> state;
    CFDictionaryRef userInfo = nullptr;
    ~PlayerInfoNotificationContext() {
        if (userInfo != nullptr) CFRelease(userInfo);
    }
};

void runPlayerInfoNotification(PlayerInfoNotificationContext* ctx) {
    if (ctx != nullptr && ctx->state && ctx->state->alive.load(std::memory_order_acquire)) {
        handlePlayerInfo(ctx->state, ctx->userInfo);
    }
}

void notificationCallback(
    CFNotificationCenterRef, void* observer, CFNotificationName, const void*, CFDictionaryRef userInfo) {
    auto* raw = static_cast<CoordinatorState*>(observer);
    if (raw == nullptr || !raw->alive.load(std::memory_order_acquire)) return;
    std::shared_ptr<CoordinatorState> state = raw->self.lock();
    if (!state || !state->alive.load(std::memory_order_acquire)) return;
    dispatch_queue_t queue = infoQueue(state.get());
    if (queue == nullptr) return;
    if (userInfo != nullptr) CFRetain(userInfo);
    auto job = std::make_unique<PlayerInfoNotificationContext>();
    job->state = std::move(state);
    job->userInfo = userInfo;
    quantap::support::dispatchAsyncOwned<PlayerInfoNotificationContext, runPlayerInfoNotification>(
        queue, std::move(job));
}

void addObservers(CoordinatorState* c) {
    CFNotificationCenterRef center = CFNotificationCenterGetDistributedCenter();
    for (CFStringRef name : {CFSTR("com.apple.Music.playerInfo"), CFSTR("com.apple.iTunes.playerInfo")}) {
        CFNotificationCenterAddObserver(
            center, c, notificationCallback, name,
            nullptr, CFNotificationSuspensionBehaviorDeliverImmediately);
    }
}

void runAddObserversOnMain(std::shared_ptr<CoordinatorState>* holder) {
    if (holder == nullptr || !*holder) return;
    CoordinatorState* s = holder->get();
    bool shouldAdd = false;
    {
        quantap::support::UnfairLockGuard guard(s->lock);
        shouldAdd = s->alive.load(std::memory_order_acquire) && s->started != 0;
    }
    if (!shouldAdd) return;
    addObservers(s);
    bool cancelled = false;
    {
        quantap::support::UnfairLockGuard guard(s->lock);
        cancelled = !s->alive.load(std::memory_order_acquire) || s->started == 0;
    }
    if (cancelled) CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetDistributedCenter(), s);
}

template <typename Fn>
void replaceCallbackSlot(
    CoordinatorState* c,
    std::shared_ptr<CallbackSlot<Fn>> CoordinatorState::* member,
    Fn fn,
    void* ctx,
    QuantapFormatCoordinatorReleaseCtxFn releaseCtx) {
    std::shared_ptr<CallbackSlot<Fn>> next = (fn != nullptr || releaseCtx != nullptr)
                                                 ? std::make_shared<CallbackSlot<Fn>>(fn, ctx, releaseCtx)
                                                 : nullptr;
    std::shared_ptr<CallbackSlot<Fn>> oldSlot;
    {
        quantap::support::UnfairLockGuard guard(c->lock);
        oldSlot = std::move(c->*member);
        c->*member = std::move(next);
    }
    oldSlot.reset();
}

} // namespace

struct QuantapFormatCoordinator {
    std::shared_ptr<CoordinatorState> state;
};

extern "C" QuantapFormatCoordinator* quantap_format_coordinator_create(void) {
    auto state = std::make_shared<CoordinatorState>();
    state->self = state;
    return std::make_unique<QuantapFormatCoordinator>(std::move(state)).release();
}

extern "C" void quantap_format_coordinator_destroy(QuantapFormatCoordinator* coordinator) {
    if (coordinator == nullptr) return;
    const std::shared_ptr<CoordinatorState> state = coordinator->state;
    state->alive.store(false, std::memory_order_release);
    quantap_format_coordinator_stop(coordinator);
    std::shared_ptr<PlayerInfoCallback> oldInfo;
    std::shared_ptr<PlaybackCallback> oldPlayback;
    dispatch_queue_t applyQueue = nullptr;
    dispatch_queue_t fallbackQueue = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        oldInfo = std::move(state->infoSlot);
        oldPlayback = std::move(state->playbackSlot);
        applyQueue = state->applyQueue;
        fallbackQueue = state->fallbackQueue.get();
    }
    oldInfo.reset();
    oldPlayback.reset();
    if (applyQueue != nullptr && applyQueue != dispatch_get_main_queue()) {
        quantap::support::drainSerialQueue(applyQueue);
    }
    quantap::support::drainSerialQueue(fallbackQueue);
    auto owned = std::unique_ptr<QuantapFormatCoordinator>(coordinator);
}

extern "C" void quantap_format_coordinator_start(
    QuantapFormatCoordinator* coordinator, dispatch_queue_t applyQueue) {
    if (coordinator == nullptr) return;
    const std::shared_ptr<CoordinatorState> state = coordinator->state;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        if (state->started != 0) {
            return;
        }
        state->started = 1;
        if (applyQueue != nullptr && state->applyQueue == nullptr) {
            dispatch_retain(applyQueue);
            if (applyQueue != dispatch_get_main_queue()) {
                quantap::support::tagSerialQueue(applyQueue);
            }
            state->applyQueue = applyQueue;
        }
    }
    quantap::support::dispatchAsyncOwned<std::shared_ptr<CoordinatorState>, runAddObserversOnMain>(
        dispatch_get_main_queue(), std::make_unique<std::shared_ptr<CoordinatorState>>(state));
}

extern "C" void quantap_format_coordinator_stop(QuantapFormatCoordinator* coordinator) {
    if (coordinator == nullptr) return;
    CoordinatorState* c = coordinator->state.get();
    bool wasStarted = false;
    {
        quantap::support::UnfairLockGuard guard(c->lock);
        wasStarted = c->started != 0;
        c->started = 0;
    }
    if (wasStarted) CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetDistributedCenter(), c);
}

extern "C" int quantap_format_coordinator_is_playing(QuantapFormatCoordinator* coordinator) {
    if (coordinator == nullptr) return 0;
    return coordinator->state->publishedPlaying.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

extern "C" int quantap_format_coordinator_notified_playing(QuantapFormatCoordinator* coordinator) {
    if (coordinator == nullptr) return -1;
    CoordinatorState* c = coordinator->state.get();
    if (c->publishedPlayerInfoSeen.load(std::memory_order_acquire) == 0) {
        return -1;
    }
    return c->publishedPlaying.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

extern "C" int quantap_format_coordinator_chrome_playing(
    QuantapFormatCoordinator* coordinator, int tapMusicIO) {
    const int notified = quantap_format_coordinator_notified_playing(coordinator);
    return notified < 0 ? (tapMusicIO != 0 ? 1 : 0) : (notified != 0 ? 1 : 0);
}

extern "C" int quantap_format_coordinator_apply_playback(
    QuantapFormatCoordinator* coordinator, int playing) {
    if (coordinator == nullptr) return 0;
    const std::shared_ptr<CoordinatorState> state = coordinator->state;
    int changed = 0;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        changed = applyPlaybackLocked(state.get(), playing);
    }
    firePlaybackIfChanged(state, playing != 0 ? 1 : 0, changed);
    return changed;
}

extern "C" void quantap_format_coordinator_set_on_player_info(
    QuantapFormatCoordinator* coordinator,
    QuantapFormatCoordinatorPlayerInfoFn fn,
    void* ctx,
    QuantapFormatCoordinatorReleaseCtxFn releaseCtx) {
    if (coordinator != nullptr) {
        replaceCallbackSlot(coordinator->state.get(), &CoordinatorState::infoSlot, fn, ctx, releaseCtx);
    }
}

extern "C" void quantap_format_coordinator_set_on_playback_change(
    QuantapFormatCoordinator* coordinator,
    QuantapFormatCoordinatorPlaybackFn fn,
    void* ctx,
    QuantapFormatCoordinatorReleaseCtxFn releaseCtx) {
    if (coordinator != nullptr) {
        replaceCallbackSlot(coordinator->state.get(), &CoordinatorState::playbackSlot, fn, ctx, releaseCtx);
    }
}

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_format_coordinator_test_handle_player_info(
    QuantapFormatCoordinator* coordinator, CFDictionaryRef userInfo) {
    if (coordinator != nullptr) handlePlayerInfo(coordinator->state, userInfo);
}
#endif
