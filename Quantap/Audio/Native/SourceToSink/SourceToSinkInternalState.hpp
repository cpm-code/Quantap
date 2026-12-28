#pragma once

#include <cstdint>
#include <mutex>
#include <type_traits>
#include <variant>

#include "DSPKernelBridge.h"
#include "LivePipelineBridge.h"

namespace quantap {
namespace sourcesink {

enum class Yield {
    kContinue,
    kPaused,
    kOpDone,
    kStop,
};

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

enum class UpstreamSource : int32_t {
    kMusicTap = 0,
    kFile = 1,
    kSyntheticTest = 2,
};

struct PublishedSlotState {
    int32_t occupied = 0;
    int32_t executionPlaying = 0;
    int32_t slotPlaying = 0;
    int32_t kickAllowed = 1;
    int32_t pendingKick = 0;
    int32_t gridPhase = 0;
    double lockedHz = 0.0;
    uint32_t outputDevice = 0;
    int32_t upstreamSource = static_cast<int32_t>(UpstreamSource::kMusicTap);
};

static_assert(std::is_trivially_copyable<PublishedSlotState>::value, "PublishedSlotState must be trivially copyable");

struct SlotJobState {
    Job job = Job::kIdle;
    JobSub sub = JobSub::kInit;
    int32_t opIndex = 0;
    OpSub opSub = OpSub::kEntry;
    int32_t playing = 0;
    int32_t pendingMonitor = 0;
    int32_t sourceDepthHeld24 = 0;
    double parkHz = 0.0;
};

struct MusicTapSourceState {
    int32_t listenEgressPolls = 0;
    int32_t listenHoldPolls = 0;
    int32_t listenEgressWaitArmed = 0;
    int32_t listenHoldFaded = 0;
    int32_t liveRateHandoff = 0;
    int32_t playFromZeroCause = 0;
    int32_t postLockClockArmed = 0;
    int32_t postLockSeekTries = 0;
    int32_t postLockSpliceStep = 0;
    int32_t openingFillArmed = 0;
    int32_t huntSeekLeftoverWipe = 0;
    int32_t powerHoldPolls = 0;
    double openingFillHz = 0.0;
    double postLockPreSeekSec = 0.0;
    uint64_t postLockRestartNs = 0;
    uint64_t postLockSeekNs = 0;
    uint64_t trackStartNs = 0;
    uint64_t lastMusicIOProbeNs = 0;
    uint64_t lastSilentNudgeNs = 0;
    int32_t silentNudgeCount = 0;
    int32_t huntSweeps = 0;
};

struct FileSourceState {};
struct SyntheticSourceState {};

using SourceStateVariant = std::variant<MusicTapSourceState, FileSourceState, SyntheticSourceState>;

inline QuantapSourceToSinkLiveRun defaultLiveRun() {
    QuantapSourceToSinkLiveRun r{};
    r.limitCeilingDb = -1.0;
    return r;
}

struct StagedDSPState {
    std::mutex mu;
    QuantapLivePipelineKernelSnap kernel{};
    QuantapSourceToSinkLiveRun liveRun = defaultLiveRun();
    int32_t pending = 0;
};

} // namespace sourcesink
} // namespace quantap
