#pragma once

#include <atomic>
#include <cassert>
#include <cstdint>
#include <functional>
#include <mutex>

#include "PCMRingBridge.h"

#include <CoreAudio/AudioHardware.h>
#include <AudioUnit/AudioUnit.h>

#include "ControlPrivate.hpp"
#include "LoopOwned.hpp"
#include "RTHandoff.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternalState.hpp"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "Control.h"
#include "DSPKernelBridge.h"
#include "LivePipelineBridge.h"
#include "StartIngestExecutionBridge.h"
#include "PolicyTables.h"
#include "QuantapNow.h"
#include "SilenceKindBridge.h"
#include "USBPhysicalFormatBridge.h"

struct QuantapGridHuntDecision;
struct QuantapGridHunt;
struct QuantapTapPath;
struct QuantapTapHandoff;
struct QuantapSyntheticTapFeed;
struct QuantapPCMRing;
struct QuantapDACDeadline;
struct QuantapDSPLiveGraph;
struct QuantapDSPRun;
namespace quantap {
namespace sourcesink {

using ::kCadenceLostBit;
using ::kCadenceMilliMask;
constexpr intptr_t kRingBytes = 8 * 1024 * 1024;

/// Guards hal.path and hal.dspRun create/destroy against Analyser readers.
extern std::mutex gTapPathMu;
uint64_t nextHALObjectID();
inline thread_local int gHALListenDepth = 0;

struct Facts {
    int32_t tapInstalled = 0;
    int32_t ioRunning = 0;
    int32_t tapHALBusy = 0;
    int32_t micGranted = 0;
    int32_t musicPIDLive = 0;
    int32_t ioStartArmed = 0;
    int32_t tccMinted = 0;
    int32_t reclocking = 0;
    int32_t processTapInstalled = 0;
    int32_t usesLoopback = 0;
    int32_t installInFlight = 0;
    int32_t inBackoff = 0;
    int32_t hasLastAttempt = 0;
    double secondsSinceAttempt = 0;
    int32_t gridPhase = 0;
    double lockedHz = 0;
    double candidateHz = 0;
    double mixHz = 0;
    int32_t followsMusic = 0;
    int32_t huntArmed = 0;
    int32_t aliveWindows = 0;
    int32_t streaming = 0;
    int32_t cadenceMatches = 0;
    int32_t cadenceLost = 0;
    double measuredHz = 0;
    double huntWant = 0;
    int32_t dacRendering = 0;
    int32_t reclockReady = 0;
    int32_t holds = 0;
    int32_t digitallySilent = 0;
    int32_t currentHold = 0;
    int32_t confirmWindows = 0;
    int32_t confirmBits = 0;
    int32_t slidingOn = 0;
    int32_t slidingOff = 0;
    int32_t slidingBuilding = 0;
    int32_t sourceBits = 0;
    int32_t musicRunningOutput = 0;
};

struct HAL {
    int32_t pid = 0;
    uint32_t process = 0;
    uint32_t tap = 0;
    uint32_t aggregate = 0;
    uint32_t output = 0;
    uint32_t mixDevice = 0;
    uint32_t savedDefaultOutput = 0;
    uint32_t unitDevice = 0;
    int32_t didStealDefault = 0;
    /// Forces one mix Nominal write after moving System Default to mix dump.
    int32_t mixKickAfterSteal = 0;
    int32_t monitorMixParked = 0;
    int32_t musicGraphKicked = 0;
    void* description = nullptr;
    void* aggregateDict = nullptr;
    AudioDeviceIOProcID proc = nullptr;
    QuantapTapPath* path = nullptr;
    uint64_t pathID = 0;
    QuantapTapHandoff* handoff = nullptr;
    uint64_t handoffID = 0;
    QuantapSyntheticTapFeed* syntheticFeed = nullptr;
    double syntheticSampleRate = 0;
    QuantapPCMRing* egressRing = nullptr;
    QuantapPCMRing* ingressRing = nullptr;
    QuantapDACDeadline* deadline = nullptr;
    AudioUnit unit = nullptr;
    QuantapDSPLiveGraph* dspGraph = nullptr;
    QuantapDSPRun* dspRun = nullptr;
    uint64_t dspRunID = 0;
    QuantapToneEQ* dspTone = nullptr;
    double dspParkHz = 0;
    int32_t dspMultiplier = 0;
    int32_t dspEmitBits = 0;
    int32_t dspRingBpf = 0;
    QuantapDSPLiveGraph* dspCompareGraph = nullptr;
    QuantapToneEQ* dspCompareTone = nullptr;
    QuantapSourceToSinkLiveRun dspCompareBuilt{};
    int32_t dspCompareToneDelayA = 0;
    int32_t dspCompareToneDelayB = 0;
    int32_t dspHoldDelay = -1;
    int32_t dspDryHoldDelay = -1;
    int32_t dspMixLTeardown = 0;
    uint64_t cadenceWord = 0;
    uint64_t cadenceWindowSeq = 0;
    QuantapGridHunt* hunt = nullptr;
    double mixHz = 0;
    int32_t ioArmed = 0;
    int32_t unitRunning = 0;
    int32_t unitUninitialized = 0;
    int32_t auClientContainerBytes = 0;
    int32_t auClientBits = 0;
    int32_t auClientAlignedHigh = 0;
    int32_t auClientIsFloat = 0;
    int32_t exclusive = 0;
    double physicalHz = 0;
    QuantapPhysicalASBD physical{};
    uint32_t liveDACMaxHz = 0;
    double clientHz = 0;
    int32_t integerDeclined = 0;
    int32_t integerDeclineStatus = 0;
    double integerDeclineRateHz = 0;
    int dopPassthrough = 0;
};

inline constexpr int kSourceVUEmptyHoldTicks = 6;

inline float sourceVUHeldPeak(float current, float* peak, int* emptyTicks, int emptyBudget) {
    if (peak == nullptr || emptyTicks == nullptr) {
        return current > 0.f ? current : 0.f;
    }
    if (!(current > 0.f)) {
        if (*peak > 0.f && *emptyTicks < emptyBudget) {
            *emptyTicks += 1;
            return *peak;
        }
        *peak = 0.f;
        *emptyTicks = 0;
        return 0.f;
    }
    const float shown = (*emptyTicks == 0 && *peak > current) ? *peak : current;
    *peak = shown;
    *emptyTicks = 0;
    return shown;
}

struct SourceChromeSnapshot {
    Facts facts{};
    int32_t sourceDepthHeld24 = 0;
    int32_t tapInstalled = 0;
    double parkHz = 0;
    int32_t ioArmed = 0;
    int32_t huntSweeps = 0;
    int32_t dspOn = 0;
    int32_t multiplier = 1;
    double egressHz = 0;
    int32_t liveRateHandoff = 0;
    uint32_t outputDevice = 0;
    int32_t endpointBits = 0;
    int32_t dspOutputCeilingBits = 0;
    int32_t dspEmitBits = 0;
    int32_t dspRingBpf = 0;
    int32_t auClientContainerBytes = 0;
    int32_t auClientBits = 0;
    int32_t auClientAlignedHigh = 0;
    int32_t auClientIsFloat = 0;
};

struct Slot {
    bool occupied = false;
    QuantapControl* control = nullptr;
    quantap::control::ControlLoop* loop = nullptr;
    QuantapControlSessionPayload settings{};
    Facts facts{};
    QuantapStartIngestExecutionPlan plan{};
    HAL hal{};
    std::atomic<int32_t> busy{0};
    std::atomic<int32_t> cancel{0};
    quantap::support::LoopOwned<SlotJobState> loopState;
    SourceStateVariant sourceState{MusicTapSourceState{}};
    int32_t parkSkip = 0;
    int32_t rateWaits = 0;
    int32_t retargetClockWait = 0;
    int32_t tapAttempts = 0;
    int32_t tapMax = 0;
    uint64_t waitToken = 0;
    std::atomic<double> pendingTrackHz{0.0};
    std::mutex vuMu;
    float vuPeakL = 0.f;
    int vuEmptyL = 0;
    float vuPeakR = 0.f;
    int vuEmptyR = 0;
    StagedDSPState stagedDSP;
    QuantapLivePipelineKernelSnap dspKernel{};
    QuantapSourceToSinkLiveRun dspLive = defaultLiveRun();
    int32_t dspKernelStaged = 0;
    std::atomic<int32_t> silentNudgeQueued{0};
    std::atomic<float> silentNudgePeak{0.f};
    std::atomic<int32_t> pauseHoldPhase{static_cast<int32_t>(PauseHoldPhase::kIdle)};
    int32_t pauseHoldFIRFrozen = 0;
    std::atomic<int32_t> pauseHoldFreezeQueued{0};
    std::atomic<int32_t> pauseHoldFreezeWant{0};
    mutable std::mutex publishedMu;
    Seqlock<PublishedSlotState> published;
    std::atomic<int32_t> pendingKick{0};
    std::atomic<int32_t> upstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
    std::atomic<int32_t> preSyntheticUpstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
    std::atomic<int32_t> huntWaitAudio{0};
    std::atomic<uint32_t> musicControlsSeq{0};
    uint64_t spectrumArmedPathID = 0;
    uint32_t* spectrumArmedWord = nullptr;
    int32_t spectrumLogged = 0;
    uint64_t dspSpectrumLoggedRunID = 0;
    uint64_t dspSpectrumLoggedRunBID = 0;
    uint64_t dspSpectrumSyncRunID = 0;
    struct PowerFSM {
        std::atomic<int32_t> systemAsleep{0};
        /// Wake clears only after sleep Stop has been queued (or user Start).
        std::atomic<int32_t> sleepStop{0};
        std::atomic<int32_t> sleepStopPosted{0};
        std::atomic<int32_t> sleepStopRan{0};

        int asleep() const { return systemAsleep.load(std::memory_order_acquire); }
        int stopped() const { return sleepStop.load(std::memory_order_acquire); }
        int stopPosted() const { return sleepStopPosted.load(std::memory_order_acquire); }
        int stopRan() const { return sleepStopRan.load(std::memory_order_acquire); }
        int blocksEgress() const {
            return quantap_sourcesink_sleep_blocks_egress(asleep(), stopped());
        }
        void enterSleep() {
            systemAsleep.store(1, std::memory_order_release);
            sleepStop.store(1, std::memory_order_release);
            sleepStopRan.store(0, std::memory_order_release);
            sleepStopPosted.store(0, std::memory_order_release);
        }
        void beginWake() {
            systemAsleep.store(0, std::memory_order_release);
        }
        void markStopPosted() {
            sleepStopPosted.store(1, std::memory_order_release);
        }
        void clearStopPosted() {
            sleepStopPosted.store(0, std::memory_order_release);
        }
        void forceSleepStop() {
            sleepStop.store(1, std::memory_order_release);
        }
        void clearSleepStop() {
            sleepStop.store(0, std::memory_order_release);
        }
        void markStopRan() {
            sleepStopRan.store(1, std::memory_order_release);
        }
    } power{};
    std::atomic<int32_t> resumeAfterDeviceChange{0};
    std::atomic<int32_t> restartAfterUnplug{0};
    std::atomic<int32_t> depthPromoteQueued{0};
    std::atomic<int32_t> preparedMusicBits{0};
    std::atomic<uint32_t> unplugRecoveryDevice{0};
    std::mutex chromeMu;
    std::mutex drainEndMu;
    SourceChromeSnapshot chromeSnap{};
    bool chromeSnapValid = false;
    QuantapSilenceBridgeState silence{};
    uint64_t chromePathID = 0;
    uint64_t chromeLastCallbacks = 0;
    uint64_t chromeLastCallbackNs = 0;
};

/// Plain control-loop fields stay private to that thread; other threads read the drain snapshot.
void publishPlayingSnapshots(Slot* slot);
void publishSourceChromeSnapshot(Slot* slot);
SourceChromeSnapshot copySourceChromeSnapshot(Slot* slot);

inline SlotJobState& slotLoopState(Slot* slot) {
    assert(slot != nullptr);
    return slot->loopState.get(slot->loop);
}

inline const SlotJobState& slotLoopState(const Slot* slot) {
    assert(slot != nullptr);
    return slot->loopState.get(slot->loop);
}

inline MusicTapSourceState* musicStateIf(Slot* slot) {
    return slot != nullptr ? std::get_if<MusicTapSourceState>(&slot->sourceState) : nullptr;
}

inline const MusicTapSourceState* musicStateIf(const Slot* slot) {
    return slot != nullptr ? std::get_if<MusicTapSourceState>(&slot->sourceState) : nullptr;
}

inline MusicTapSourceState& musicState(Slot* slot) {
    assert(slot != nullptr && std::holds_alternative<MusicTapSourceState>(slot->sourceState));
    return std::get<MusicTapSourceState>(slot->sourceState);
}

inline const MusicTapSourceState& musicState(const Slot* slot) {
    assert(slot != nullptr && std::holds_alternative<MusicTapSourceState>(slot->sourceState));
    return std::get<MusicTapSourceState>(slot->sourceState);
}

inline FileSourceState* fileStateIf(Slot* slot) {
    return slot != nullptr ? std::get_if<FileSourceState>(&slot->sourceState) : nullptr;
}

inline const FileSourceState* fileStateIf(const Slot* slot) {
    return slot != nullptr ? std::get_if<FileSourceState>(&slot->sourceState) : nullptr;
}

inline SyntheticSourceState* syntheticStateIf(Slot* slot) {
    return slot != nullptr ? std::get_if<SyntheticSourceState>(&slot->sourceState) : nullptr;
}

inline const SyntheticSourceState* syntheticStateIf(const Slot* slot) {
    return slot != nullptr ? std::get_if<SyntheticSourceState>(&slot->sourceState) : nullptr;
}

inline void resetSourceState(Slot* slot, UpstreamSource source) {
    if (slot == nullptr) {
        return;
    }
    switch (source) {
    case UpstreamSource::kMusicTap:
        slot->sourceState.emplace<MusicTapSourceState>();
        break;
    case UpstreamSource::kFile:
        slot->sourceState.emplace<FileSourceState>();
        break;
    case UpstreamSource::kSyntheticTest:
        slot->sourceState.emplace<SyntheticSourceState>();
        break;
    }
}

inline PublishedSlotState copyPublishedState(const Slot* slot) {
    if (slot == nullptr) {
        return PublishedSlotState{};
    }
    return slot->published.read();
}

template <typename Fn>
inline void updatePublishedState(Slot* slot, Fn&& fn) {
    if (slot == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(slot->publishedMu);
    PublishedSlotState next = slot->published.writerView();
    fn(next);
    slot->published.write(next);
}

inline bool isOnControlLoop(const Slot* slot) {
    return slot == nullptr || slot->loop == nullptr ||
           slot->loop->mode() != quantap::control::ControlLoop::Mode::kThreaded ||
           slot->loop->isLoopThread();
}

inline void setPendingKick(Slot* slot, int32_t value) {
    if (slot == nullptr) {
        return;
    }
    updatePublishedState(slot, [slot, value](PublishedSlotState& s) {
        slot->pendingKick.store(value, std::memory_order_release);
        s.pendingKick = value;
    });
}

inline int32_t slotPendingKick(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    return slot->pendingKick.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

inline bool isOffLoop(const Slot* slot) {
    return slot != nullptr && !isOnControlLoop(slot);
}

inline int32_t slotPlayingForReader(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    if (isOffLoop(slot)) {
        return copyPublishedState(slot).slotPlaying;
    }
    return slotLoopState(slot).playing;
}

inline void publishHuntLock(Slot* slot) {
    if (slot == nullptr) return;
    const int32_t phase = slot->facts.gridPhase;
    const double lockedHz = slot->facts.lockedHz;
    const int32_t playing = isOnControlLoop(slot) ? slot->loopState.get(slot->loop).playing : copyPublishedState(slot).slotPlaying;
    const uint32_t output = slot->hal.output;
    const int32_t occupied = slot->occupied ? 1 : 0;
    const int32_t upstream = slot->upstreamSource.load(std::memory_order_acquire);
    updatePublishedState(slot, [=](PublishedSlotState& s) {
        s.gridPhase = phase;
        s.lockedHz = lockedHz;
        s.slotPlaying = playing;
        s.outputDevice = output;
        s.occupied = occupied;
        s.upstreamSource = upstream;
    });
}

inline int slotKeepsOpeningFill(const Slot* slot) {
    const MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr) {
        return 0;
    }
    return quantap_sourcesink_keep_opening_fill_at(
        music->openingFillArmed, music->openingFillHz, slot->facts.lockedHz, slotLoopState(slot).parkHz);
}

void slotTrimKeptFillDSPLead(Slot* slot);
void halTeardownDACOutput(Slot* slot, bool detachTimingHealth);

inline void slotArmOpeningFillAt(Slot* slot, double hz) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr || hz < quantap_pcm_min_rate()) {
        return;
    }
    music->openingFillArmed = 1;
    music->openingFillHz = hz;
    slotTrimKeptFillDSPLead(slot);
}

inline void slotArmOpeningFill(Slot* slot) {
    slotArmOpeningFillAt(slot, slot != nullptr ? slot->facts.lockedHz : 0);
}

inline void slotClearOpeningFill(Slot* slot) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr) {
        return;
    }
    music->openingFillArmed = 0;
    music->openingFillHz = 0;
}

template <typename T, void (*ReleaseFn)(T*)>
class RetainedRef {
  public:
    RetainedRef() = default;
    explicit RetainedRef(T* ptr) noexcept : mPtr(ptr) {}
    ~RetainedRef() {
        if (mPtr != nullptr) {
            ReleaseFn(mPtr);
        }
    }
    RetainedRef(const RetainedRef&) = delete;
    RetainedRef& operator=(const RetainedRef&) = delete;
    RetainedRef(RetainedRef&& other) noexcept : mPtr(other.mPtr) { other.mPtr = nullptr; }
    RetainedRef& operator=(RetainedRef&& other) noexcept {
        if (this != &other) {
            if (mPtr != nullptr) {
                ReleaseFn(mPtr);
            }
            mPtr = other.mPtr;
            other.mPtr = nullptr;
        }
        return *this;
    }
    T* get() const noexcept { return mPtr; }
    explicit operator bool() const noexcept { return mPtr != nullptr; }

  private:
    T* mPtr = nullptr;
};

template <typename T, void (*RetainFn)(T*), void (*ReleaseFn)(T*)>
inline RetainedRef<T, ReleaseFn> retainFrom(void* field) noexcept {
    auto* ptr = static_cast<T*>(field);
    if (ptr != nullptr) {
        RetainFn(ptr);
    }
    return RetainedRef<T, ReleaseFn>(ptr);
}

/// Cross-thread access to slot->hal.* pointers goes through these, under gTapPathMu.
template <typename T>
inline T* copyHALPointer(Slot* slot, T* HAL::* field) {
    if (slot == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gTapPathMu);
    return slot->hal.*field;
}

template <typename T, void (*RetainFn)(T*), void (*ReleaseFn)(T*)>
inline RetainedRef<T, ReleaseFn> retainHALPointer(Slot* slot, T* HAL::* field) {
    std::lock_guard<std::mutex> lock(gTapPathMu);
    return retainFrom<T, RetainFn, ReleaseFn>(slot != nullptr ? slot->hal.*field : nullptr);
}

inline void setHALObjectIDLocked(Slot* slot, QuantapTapPath* HAL::*, QuantapTapPath* value) {
    slot->hal.pathID = value != nullptr ? nextHALObjectID() : 0;
}

inline void setHALObjectIDLocked(Slot* slot, QuantapTapHandoff* HAL::*, QuantapTapHandoff* value) {
    slot->hal.handoffID = value != nullptr ? nextHALObjectID() : 0;
}

inline void setHALObjectIDLocked(Slot* slot, QuantapDSPRun* HAL::*, QuantapDSPRun* value) {
    slot->hal.dspRunID = value != nullptr ? nextHALObjectID() : 0;
}

template <typename T>
inline void setHALObjectIDLocked(Slot*, T* HAL::*, T*) {}

template <typename T>
inline void storeHALPointer(Slot* slot, T* HAL::* field, T* value) {
    if (slot == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(gTapPathMu);
    slot->hal.*field = value;
    setHALObjectIDLocked(slot, field, value);
}

template <typename T>
inline T* takeHALPointer(Slot* slot, T* HAL::* field) {
    if (slot == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gTapPathMu);
    T* value = slot->hal.*field;
    slot->hal.*field = nullptr;
    setHALObjectIDLocked(slot, field, static_cast<T*>(nullptr));
    return value;
}

#include "SourceToSinkInternalHAL.hpp"

} // namespace sourcesink
} // namespace quantap

quantap::sourcesink::Slot* sourceToSinkSlotForMixSet(void);
extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw);

#include "SourceToSinkDSPWidths.hpp"
