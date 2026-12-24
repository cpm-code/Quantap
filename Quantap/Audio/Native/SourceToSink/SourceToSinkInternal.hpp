#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>

#include <CoreAudio/AudioHardware.h>
#include <AudioUnit/AudioUnit.h>

#include "ControlPrivate.hpp"
#include "SourceToSink.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "Control.h"
#include "DSPKernelDoor.h"
#include "LivePipelineDoor.h"
#include "StartIngestExecutionDoor.h"
#include "PolicyTables.h"
#include "QuantapNow.h"
#include "SilenceKindDoor.h"
#include "USBPhysicalFormatDoor.h"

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

extern std::mutex gDSPStageMu;
extern QuantapLivePipelineKernelSnap gStagedDSPKernel;
extern QuantapSourceToSinkLiveRun gStagedLiveRun;
/// Guards hal.path and hal.dspRun create/destroy against Analyser readers.
extern std::mutex gTapPathMu;
extern int gStagedDSPPending;
inline thread_local int gHALListenDepth = 0;
enum class Yield { kContinue,
                   kPaused,
                   kOpDone,
                   kStop };

enum class PauseHoldPhase : int32_t {
    kIdle = 0,
    kQueued = 1,
};

enum class Job : int32_t {
    kIdle = 0,
    kMonitor,
    kArmed,
    kStart,
    kStop,
};

enum class JobSub : int32_t {
    kInit = 0,
    kAdvance = 1,
    kRunOp = 2,
};

enum class OpSub : int32_t {
    kEntry = 0,
    kWaiting = 1,
    kReady = 2,
};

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
    QuantapTapHandoff* handoff = nullptr;
    QuantapSyntheticTapFeed* syntheticFeed = nullptr;
    double syntheticSampleRate = 0;
    QuantapPCMRing* egressRing = nullptr;
    QuantapPCMRing* ingressRing = nullptr;
    QuantapDACDeadline* deadline = nullptr;
    AudioUnit unit = nullptr;
    QuantapDSPLiveGraph* dspGraph = nullptr;
    QuantapDSPRun* dspRun = nullptr;
    QuantapToneEQ* dspTone = nullptr;
    double dspParkHz = 0;
    int32_t dspMultiplier = 0;
    int32_t dspEmitBits = 0;
    int32_t dspRingBpf = 0;
    QuantapDSPLiveGraph* dspCompareGraph = nullptr;
    QuantapToneEQ* dspCompareTone = nullptr;
    QuantapSourceToSinkLiveRun dspCompareBuilt{};
    int32_t dspCompareToneDelayA = 0;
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
};

enum class UpstreamSource : int32_t {
    kMusicTap = 0,
    kFile = 1,
    kSyntheticTest = 2,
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
    Job job = Job::kIdle;
    int32_t playing = 0;
    int32_t sourceDepthHeld24 = 0;
    int32_t pendingKick = 0;
    int32_t pendingMonitor = 0;
    JobSub sub = JobSub::kInit;
    int32_t opIndex = 0;
    OpSub opSub = OpSub::kEntry;
    int32_t parkSkip = 0;
    int32_t rateWaits = 0;
    int32_t retargetClockWait = 0;
    int32_t tapAttempts = 0;
    int32_t tapMax = 0;
    uint64_t waitToken = 0;
    double parkHz = 0, pendingTrackHz = 0;
    float vuPeakL = 0.f;
    int vuEmptyL = 0;
    float vuPeakR = 0.f;
    int vuEmptyR = 0;
    QuantapLivePipelineKernelSnap dspKernel{};
    QuantapSourceToSinkLiveRun dspLive = [] {
        QuantapSourceToSinkLiveRun r{};
        r.limitCeilingDb = -1.0;
        return r;
    }();
    int32_t dspKernelStaged = 0;
    uint64_t lastMusicIOProbeNs = 0;
    uint64_t lastSilentNudgeNs = 0;
    int32_t silentNudgeCount = 0;
    std::atomic<int32_t> pauseHoldPhase{static_cast<int32_t>(PauseHoldPhase::kIdle)};
    int32_t pauseHoldFIRFrozen = 0;
    std::atomic<int32_t> pubOccupied{0};
    std::atomic<int32_t> upstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
    std::atomic<int32_t> preSyntheticUpstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
    std::atomic<int32_t> pubGridPhase{0};
    std::atomic<double> pubLockedHz{0};
    std::atomic<int32_t> pubPlaying{0};
    std::atomic<uint32_t> pubOutput{0};
    std::atomic<int32_t> huntWaitAudio{0};
    int32_t huntSweeps = 0;
    std::atomic<uint32_t> musicControlsSeq{0};
    void* spectrumArmedPath = nullptr;
    uint32_t* spectrumArmedWord = nullptr;
    int32_t spectrumLogged = 0;
    void* dspSpectrumLoggedRun = nullptr;
    void* dspSpectrumLoggedRunB = nullptr;
    void* dspSpectrumSyncRun = nullptr;
    int32_t listenEgressPolls = 0, listenHoldPolls = 0, listenEgressWaitArmed = 0, listenHoldFaded = 0, liveRateHandoff = 0, playFromZeroCause = 0, postLockClockArmed = 0, postLockSeekTries = 0, postLockSpliceStep = 0, openingFillArmed = 0, huntSeekLeftoverWipe = 0, powerHoldPolls = 0;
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
    double openingFillHz = 0;
    double postLockPreSeekSec = 0.0;
    uint64_t postLockRestartNs = 0, postLockSeekNs = 0, trackStartNs = 0;
    QuantapSilenceDoorState silence{};
    uintptr_t chromePathID = 0;
    uint64_t chromeLastCallbacks = 0;
    uint64_t chromeLastCallbackNs = 0;
};

inline void publishHuntLock(Slot* slot) {
    if (slot == nullptr) return;
    slot->pubGridPhase.store(slot->facts.gridPhase, std::memory_order_release);
    slot->pubLockedHz.store(slot->facts.lockedHz, std::memory_order_release);
    slot->pubPlaying.store(slot->playing, std::memory_order_release);
    slot->pubOutput.store(slot->hal.output, std::memory_order_release);
    slot->pubOccupied.store(slot->occupied ? 1 : 0, std::memory_order_release);
}

inline int slotKeepsOpeningFill(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    return quantap_sourcesink_keep_opening_fill_at(
        slot->openingFillArmed, slot->openingFillHz, slot->facts.lockedHz, slot->parkHz);
}

void slotTrimKeptFillDSPLead(Slot* slot);
void halTeardownDACOutput(Slot* slot, bool detachTimingHealth);

inline void slotArmOpeningFillAt(Slot* slot, double hz) {
    if (slot == nullptr || hz < quantap_pcm_min_rate()) {
        return;
    }
    slot->openingFillArmed = 1;
    slot->openingFillHz = hz;
    slotTrimKeptFillDSPLead(slot);
}

inline void slotArmOpeningFill(Slot* slot) {
    slotArmOpeningFillAt(slot, slot != nullptr ? slot->facts.lockedHz : 0);
}

inline void slotClearOpeningFill(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    slot->openingFillArmed = 0;
    slot->openingFillHz = 0;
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

#include "SourceToSinkInternalHAL.hpp"

} // namespace sourcesink
} // namespace quantap

quantap::sourcesink::Slot* sourceToSinkSlotForMixSet(void);

#include "SourceToSinkDSPWidths.hpp"
