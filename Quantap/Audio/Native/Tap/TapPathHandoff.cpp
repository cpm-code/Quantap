#include "QuantapAtomic.h"
#include <memory>
#include "QuantapTestHooks.h"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "AudioTimingAcc.hpp"
#include "TapPathInternal.hpp"
#include "GridHuntListen.h"

#include <cstdlib>
#include <cstring>
#include <sched.h>
#include "QuantapWake.hpp"

namespace {

struct HandoffIOScope {
    QuantapTapHandoff* handoff;
    explicit HandoffIOScope(QuantapTapHandoff* h) : handoff(h) {
        handoff->ioInflight.fetch_add(1, std::memory_order_seq_cst);
    }
    ~HandoffIOScope() {
        handoff->ioInflight.fetch_sub(1, std::memory_order_seq_cst);
    }
};

void handoffRetireAndQuiesceIO(QuantapTapHandoff* handoff) {
    if (handoff->retired.exchange(1, std::memory_order_seq_cst) == 0) {
        handoff->retireEpoch.fetch_add(1, std::memory_order_release);
    }
    // RT IO scopes cannot signal; yield until they drain.
    while (handoff->ioInflight.load(std::memory_order_seq_cst) != 0) {
        sched_yield();
    }
}

void signalHandoffWake(QuantapTapHandoff* handoff) QUANTAP_RT {
    if (handoff->asleep.load(std::memory_order_seq_cst) != 0 &&
        handoff->asleep.exchange(0, std::memory_order_seq_cst) != 0) {
        handoff->wake.signal();
    }
}

void handoffQuiescePackBacklog(QuantapTapHandoff* handoff) {
    while (handoff->pending.load(std::memory_order_acquire) != 0) {
        signalHandoffWake(handoff);
        sched_yield();
    }
}

QuantapTapPath* handoffTapPath(QuantapTapHandoff* handoff) {
    if (handoff->ctx == nullptr || handoff->fn != quantapTapPathConsume) return nullptr;
    return static_cast<QuantapTapPath*>(handoff->ctx);
}

void handoffFreeBody(QuantapTapHandoff* handoff) {
    handoff->running.store(0, std::memory_order_seq_cst);
    signalHandoffWake(handoff);
    if (handoff->threadLive) pthread_join(handoff->thread, nullptr);
    if (QuantapTapPath* path = handoffTapPath(handoff); path != nullptr && handoff->threadLive) {
        const int left = path->packThreadsLive.fetch_sub(1, std::memory_order_seq_cst) - 1;
        if (left == 0) {
            quantap_timing_unbind(kTThTapPack, &path->timingPack);
            if (QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
                hunt != nullptr &&
                path->sideThreadLive.load(std::memory_order_seq_cst) == 0 &&
                path->gridHuntLeaseHeld.exchange(0, std::memory_order_acq_rel) == 1) {
                quantap_grid_hunt_lease(hunt, 0);
            }
        }
    }
    handoff->wake.close();
    auto owned = std::unique_ptr<QuantapTapHandoff>(handoff);
}

} // namespace

/// Lowest-seq Ready slot (index order != capture order once a slot frees mid-pack).
static int oldestReadySlot(QuantapTapHandoff* handoff) {
    int best = -1;
    uint64_t bestSeq = 0;
    for (int i = 0; i < kTapSlots; i++) {
        TapSlot& slot = handoff->slots[i];
        if (slot.state.load(std::memory_order_acquire) != kSlotReady) continue;
        uint64_t seq = slot.seq.load(std::memory_order_relaxed);
        if (best < 0 || seq < bestSeq) {
            best = i;
            bestSeq = seq;
        }
    }
    return best;
}

void packReadySlots(QuantapTapHandoff* handoff) QUANTAP_RT {
    // RT-BOUND: exits when no ready slot remains.
    for (;;) {
        int i = oldestReadySlot(handoff);
        if (i < 0) break;
        TapSlot& slot = handoff->slots[i];
        int expected = kSlotReady;
        if (!slot.state.compare_exchange_strong(expected, kSlotPacking, std::memory_order_acq_rel)) {
            continue;
        }
        TapFullList full{};
        full.mNumberBuffers = slot.numberBuffers;
        for (UInt32 b = 0; b < slot.numberBuffers && b < (UInt32)kTapBuffers; b++) {
            full.mBuffers[b] = slot.buffers[b];
        }
        tapPathBindPack(handoff, i);
        if (handoff->fn != nullptr) {
            handoff->fn(handoff->ctx, reinterpret_cast<const AudioBufferList*>(&full));
        }
        tapPathBindPack(handoff, -1);
        slot.state.store(kSlotEmpty, std::memory_order_release);
        handoff->pending.fetch_sub(1, std::memory_order_release);
    }
}

static void* tapPackMain(void* arg) {
    auto* handoff = static_cast<QuantapTapHandoff*>(arg);
    pthread_setname_np("Quantap.TAP");
    // Stay off tap IO workgroup and feeder slice (blocking thread; feeder slice stalls DAC cycle).
    quantap_prefer_ftz_daz();
    (void)quantap_prefer_soft_rt();
    for (;;) {
        packReadySlots(handoff);
        if (!handoff->running.load(std::memory_order_acquire)) {
            packReadySlots(handoff);
            break;
        }
        handoff->asleep.store(1, std::memory_order_seq_cst);
        if (handoff->pending.load(std::memory_order_seq_cst) == 0 &&
            handoff->running.load(std::memory_order_seq_cst) != 0) {
            handoff->wake.wait();
        }
        handoff->asleep.store(0, std::memory_order_release);
    }
    return nullptr;
}

extern "C" {

QuantapTapHandoff* quantap_tap_handoff_create(QuantapTapIngestFn fn, void* ctx) {
    auto handoffOwned = std::make_unique<QuantapTapHandoff>();
    QuantapTapHandoff* handoff = handoffOwned.get();
    handoff->fn = fn;
    handoff->ctx = ctx;
    if (!handoff->wake.open()) {
        return nullptr;
    }
    for (int i = 0; i < kTapSlots; i++) {
        handoff->slots[i].storage = quantapHeapCalloc<uint8_t>((size_t)kTapSlotBytes);
        if (!handoff->slots[i].storage) {
            handoff->wake.close();
            return nullptr;
        }
        prefaultBytes(handoff->slots[i].storage.get(), static_cast<size_t>(kTapSlotBytes));
    }
    QuantapTapPath* path = handoffTapPath(handoff);
    if (path != nullptr) {
        const int was = path->packThreadsLive.fetch_add(1, std::memory_order_acq_rel);
        if (was == 0) {
            path->timingPack.reset();
            quantap_timing_bind(kTThTapPack, &path->timingPack);
        }
        if (QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
            hunt != nullptr &&
            path->gridHuntLeaseHeld.exchange(1, std::memory_order_acq_rel) == 0) {
            quantap_grid_hunt_lease(hunt, 1);
        }
    }
    handoff->running.store(1, std::memory_order_release);
    if (pthread_create(&handoff->thread, nullptr, tapPackMain, handoff) != 0) {
        handoff->running.store(0, std::memory_order_release);
        if (path != nullptr) {
            const int left = path->packThreadsLive.fetch_sub(1, std::memory_order_seq_cst) - 1;
            if (left == 0) {
                quantap_timing_unbind(kTThTapPack, &path->timingPack);
                if (QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
                    hunt != nullptr &&
                    path->sideThreadLive.load(std::memory_order_seq_cst) == 0 &&
                    path->gridHuntLeaseHeld.exchange(0, std::memory_order_acq_rel) == 1) {
                    quantap_grid_hunt_lease(hunt, 0);
                }
            }
        }
        handoff->wake.close();
        return nullptr;
    }
    handoff->threadLive = true;
    return handoffOwned.release();
}

void quantap_tap_handoff_drain(QuantapTapHandoff* handoff) {
    if (!handoff) return;
    while (handoff->pending.load(std::memory_order_acquire) != 0) {
        signalHandoffWake(handoff);
        sched_yield();
    }
}

void quantap_tap_handoff_teardown(QuantapTapHandoff* handoff) {
    if (!handoff) return;
    handoffRetireAndQuiesceIO(handoff);
    handoffQuiescePackBacklog(handoff);
    handoffFreeBody(handoff);
}

void quantap_tap_handoff_retire(QuantapTapHandoff* handoff) {
    if (!handoff) return;
    if (handoff->retired.load(std::memory_order_acquire) != 0) return;
    handoffRetireAndQuiesceIO(handoff);
}

void quantap_tap_handoff_finish_destroy(QuantapTapHandoff* handoff) {
    if (!handoff) return;
    if (handoff->retired.load(std::memory_order_acquire) == 0) {
        handoffRetireAndQuiesceIO(handoff);
    }
    handoffQuiescePackBacklog(handoff);
    handoffFreeBody(handoff);
}

int quantap_tap_handoff_io_inflight(const QuantapTapHandoff* handoff) {
    if (handoff == nullptr) return 0;
    return static_cast<int>(handoff->ioInflight.load(std::memory_order_acquire));
}

int quantap_tap_handoff_is_retired(const QuantapTapHandoff* handoff) {
    if (handoff == nullptr) return 0;
    return handoff->retired.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

int quantap_tap_handoff_pending(const QuantapTapHandoff* handoff) {
    if (handoff == nullptr) return 0;
    return handoff->pending.load(std::memory_order_acquire);
}

uint64_t quantap_tap_handoff_dropped(const QuantapTapHandoff* handoff) {
    if (handoff == nullptr) return 0;
    return handoff->dropped.load(std::memory_order_relaxed);
}

int quantap_tap_handoff_retire_epoch(const QuantapTapHandoff* handoff) {
    if (handoff == nullptr) return 0;
    return static_cast<int>(handoff->retireEpoch.load(std::memory_order_acquire));
}

void quantap_tap_handoff_destroy(QuantapTapHandoff* handoff) {
    quantap_tap_handoff_teardown(handoff);
}

static void noteTapIO(QuantapTapHandoff* handoff, const AudioBufferList* abl, uint64_t t0, uint64_t t1) QUANTAP_RT {
    QuantapTapPath* path = handoffTapPath(handoff);
    if (path == nullptr) return;
    const uint64_t ver = path->plan.version();
    if (ver != path->seenIOPlanVersion && path->plan.tryRead(path->lastIOPlan)) {
        path->seenIOPlanVersion = ver;
    }
    const QuantapTapPathPlan& plan = path->lastIOPlan;
    const int frames = ablFrames(abl, plan);
    double rate = inputRate(plan.mixRate, plan.tapRate, plan.ioStartArmed);
    if (rate < kPCMMinRate) rate = plan.tapRate;
    if (rate < kPCMMinRate) rate = kPCMRate48000;
    const uint64_t elapsed = t1 >= t0 ? t1 - t0 : 0;
    quantap_timing_note_single_stage(
        &path->timingIO,
        t1,
        quantap_timing_period_ns(frames, rate),
        frames,
        kTStTapIOProc,
        elapsed,
        0,
        0);
}

OSStatus quantapTapIOProc(
    UInt32,
    const AudioTimeStamp*,
    const AudioBufferList* inInputData,
    const AudioTimeStamp* inInputTime,
    AudioBufferList*,
    const AudioTimeStamp*,
    void* inClientData) QUANTAP_RT {
    QuantapFTZScope ftz;
    auto* handoff = static_cast<QuantapTapHandoff*>(inClientData);
    if (handoff == nullptr || inInputData == nullptr) return noErr;
    if (handoff->retired.load(std::memory_order_seq_cst) != 0) return noErr;
    HandoffIOScope ioScope(handoff);
    if (handoff->retired.load(std::memory_order_seq_cst) != 0) return noErr;
    const uint64_t t0 = quantap_now_ns();
    if (__builtin_expect(gQuantapAudioSignpostsOptIn, 0)) quantap_signpost_tap_begin();
    struct TapIONote {
        QuantapTapHandoff* handoff = nullptr;
        const AudioBufferList* abl = nullptr;
        uint64_t t0 = 0;
        uint64_t t1 = 0;
        ~TapIONote() QUANTAP_RT {
            if (__builtin_expect(gQuantapAudioSignpostsOptIn, 0)) quantap_signpost_tap_end();
            noteTapIO(handoff, abl, t0, t1 != 0 ? t1 : quantap_now_ns());
        }
    } ioNote{handoff, inInputData, t0, 0};
    TapSlot* slot = nullptr;
    for (int i = 0; i < kTapSlots; i++) {
        int expected = kSlotEmpty;
        if (handoff->slots[i].state.compare_exchange_strong(
                expected, kSlotFilling, std::memory_order_acq_rel)) {
            slot = &handoff->slots[i];
            break;
        }
    }
    if (slot == nullptr || slot->storage == nullptr) {
        handoff->dropped.fetch_add(1, std::memory_order_relaxed);
        return noErr;
    }
    UInt32 n = inInputData->mNumberBuffers;
    if (n > kTapBuffers) n = kTapBuffers;
    int used = 0;
    bool overflow = false;
    for (UInt32 b = 0; b < n; b++) {
        const AudioBuffer& src = inInputData->mBuffers[b];
        int size = (int)src.mDataByteSize;
        const int alignedUsed = (used + 15) & ~15;
        if (size < 0 || alignedUsed > kTapSlotBytes - size) {
            overflow = true;
            break;
        }
        used = alignedUsed;
        if (size > 0) {
            if (src.mData != nullptr) {
                std::memcpy(slot->storage.get() + used, src.mData, (size_t)size);
            } else {
                std::memset(slot->storage.get() + used, 0, (size_t)size);
            }
        }
        slot->offsets[b] = used;
        slot->sizes[b] = size;
        slot->buffers[b].mNumberChannels = src.mNumberChannels;
        slot->buffers[b].mDataByteSize = src.mDataByteSize;
        slot->buffers[b].mData = size > 0 ? slot->storage.get() + used : nullptr;
        used += size > 0 ? size : 0;
    }
    if (overflow) {
        slot->state.store(kSlotEmpty, std::memory_order_release);
        handoff->dropped.fetch_add(1, std::memory_order_relaxed);
        return noErr;
    }
    slot->numberBuffers = n;
    const uint64_t t1 = quantap_now_ns();
    slot->stampNs = t1;
    ioNote.t1 = t1;
    slot->captureNs = quantap_timing_stamp_ns(inInputTime);
    slot->seq.store(handoff->publishSeq.fetch_add(1, std::memory_order_relaxed), std::memory_order_relaxed);
    // Publish kSlotReady before pending so any consumer woken via pending sees the ready slot.
    slot->state.store(kSlotReady, std::memory_order_release);
    handoff->pending.fetch_add(1, std::memory_order_seq_cst);
    signalHandoffWake(handoff);
    return noErr;
}

#if QUANTAP_TEST_HOOKS
int quantap_tap_handoff_belt_ensure_pending(
    QuantapTapHandoff* handoff,
    const AudioBufferList* abl,
    int maxCalls) {
    if (handoff == nullptr || abl == nullptr || maxCalls < 1) return 0;
    for (int i = 0; i < maxCalls; i++) {
        (void)quantapTapIOProc(0, nullptr, abl, nullptr, nullptr, nullptr, handoff);
        const int pending = handoff->pending.load(std::memory_order_acquire);
        if (pending > 0) return pending;
    }
    return handoff->pending.load(std::memory_order_acquire);
}
#endif // QUANTAP_TEST_HOOKS

AudioDeviceIOProc quantapTapIOCallback(void) {
    return quantapTapIOProc;
}

} // extern "C"
