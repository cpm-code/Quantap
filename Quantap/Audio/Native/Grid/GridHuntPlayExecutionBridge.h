#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Ordered post-lock play path (scrub vs keep-open terminal).
enum {
    quantapGridHuntPlayOpSetHandingOff = 1,
    quantapGridHuntPlayOpSetLockedHz = 2,
    quantapGridHuntPlayOpNoteWalkRelock = 3,
    quantapGridHuntPlayOpSetMixHuntWaitHold = 4,
    quantapGridHuntPlayOpSetProvenRate = 5,
    quantapGridHuntPlayOpRememberMusicFormat = 6,
    quantapGridHuntPlayOpApplyTrackRateLock = 7,
    quantapGridHuntPlayOpLogPlayChrome = 8,
    quantapGridHuntPlayOpRunPostLockRestart = 9,
    quantapGridHuntPlayOpKeepOpenPlay = 10,
    quantapGridHuntPlayOpClearHuntTask = 11,
    quantapGridHuntPlayOpClearFinalEgress = 12,
    quantapGridHuntPlayOpSetPlaying = 13
};

enum { quantapGridHuntPlayExecMaxOps = 14 };

typedef struct QuantapGridHuntPlayExecutionPlan {
    int32_t count;
    int32_t ops[quantapGridHuntPlayExecMaxOps];
    double hz;
    int32_t bits;
    int32_t scrubToZero;
    int32_t musicLockAction;
    /// Stale epoch or cancel. Runner logs and stops. It does not hold the DAC.
    int32_t aborted;
    /// 1 when this plan was built by `quantap_grid_hunt_play_execution_plan`.
    /// The runner may apply the control loop's DSP setting. Phase and hold stay here.
    int32_t sessionFacts;
    int32_t phase;
    int32_t hold;
    int32_t historyEnabled;
    int32_t hasIdentity;
    int32_t identityTrusted;
    int32_t dspOn;
    uint64_t jobEpoch;
    uint64_t currentEpoch;
    int32_t cancelled;
} QuantapGridHuntPlayExecutionPlan;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Phase and hold are facts. Scrub versus keep-open is `quantap_music_post_lock_should_scrub_to_zero`.
void quantap_grid_hunt_play_execution_plan(
    int phase,
    int hold,
    int historyEnabled,
    int hasIdentity,
    int identityTrusted,
    double candidateHz,
    int32_t bits,
    int dspOn,
    uint64_t jobEpoch,
    uint64_t currentEpoch,
    int cancelled,
    int hasMusicFile,
    QuantapGridHuntPlayExecutionPlan* outPlan);
#endif

enum {
    quantapGridHuntApplyWakeOpTickProveRelease = 1,
    quantapGridHuntApplyWakeOpTickHardLeave = 2,
    quantapGridHuntApplyWakeOpWipeDSPHopOnLockedGate = 3,
    quantapGridHuntApplyWakeOpOpenPendingKeepIfPlaying = 4,
    quantapGridHuntApplyWakeOpDrainApply = 5
};

enum { quantapGridHuntApplyWakeMaxOps = 6 };

typedef struct QuantapGridHuntApplyWakePlan {
    int32_t count;
    int32_t ops[quantapGridHuntApplyWakeMaxOps];
} QuantapGridHuntApplyWakePlan;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_apply_wake_plan(
    int mayParkFromTap,
    int mayDriveHunt,
    QuantapGridHuntApplyWakePlan* outPlan);
#endif

typedef struct QuantapGridHuntPlayApplyResult {
    int32_t aborted;
    int32_t scrubToZero;
    int32_t musicLockAction;
    int32_t nextPhase;
    int32_t setMixHuntWaitHold;
    int32_t clearFinalEgress;
    int32_t runPostLockRestart;
    int32_t keepOpenPlay;
    int32_t setProvenRate;
    int32_t rememberMusicFormat;
    int32_t applyTrackRateLock;
    int32_t logPlayChrome;
    int32_t clearHuntTask;
    int32_t noteWalkRelock;
    double hz;
    int32_t bits;
} QuantapGridHuntPlayApplyResult;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_play_execution_consult(
    int phase,
    int hold,
    int historyEnabled,
    int hasIdentity,
    int identityTrusted,
    double candidateHz,
    int32_t bits,
    int dspOn,
    uint64_t jobEpoch,
    uint64_t currentEpoch,
    int cancelled,
    int hasMusicFile,
    QuantapGridHuntPlayApplyResult* out);
#endif

QUANTAP_C_BRIDGE_END
