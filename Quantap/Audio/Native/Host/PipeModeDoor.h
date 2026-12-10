#pragma once

#include <stdint.h>

#include "MixPlaybackDoor.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// PipeModeState CaseIterable order.
enum {
    quantapPipeModeMixReady = 0,
    quantapPipeModeMixTimesLReady = 1,
    quantapPipeModeTransitioningOff = 2,
    quantapPipeModeTransitioningOn = 3
};

/// PipeProcessHop raw values (CaseIterable order).
enum {
    quantapPipeProcessHopDirect = 0,
    quantapPipeProcessHopNoop = 1,
    quantapPipeProcessHopDSP = 2
};

int32_t quantap_pipe_process_hop_for_pipe(int dspOn, int hasIngressRing);

/// PipeModeReadyHandoff.Step CaseIterable order.
enum {
    quantapPipeModeStepWaitSourceRate = 0,
    quantapPipeModeStepConfigure = 1,
    quantapPipeModeStepWaitDACReadyHeld = 2,
    quantapPipeModeStepPlayZeroWipeOpen = 3
};

int quantap_pipe_mode_source_rate_confirmed(
    int ownsLockRate, double lockedHz);
/// Live hunt slot when one exists; otherwise the bound snapshot. 0 when neither is present.
int quantap_pipe_mode_source_confirmed_now(void);
/// Control-loop wait for that confirmation. Polls immediately, then every 50 ms, for 3 s.
void quantap_pipe_mode_source_wait_budget(uint64_t* _Nullable timeoutNs, uint64_t* _Nullable periodNs);

/// Source lock pair (GridSessionPhase + rate); Main-only writer, sequence-locked for control-loop readers.
typedef struct QuantapPipeSourceSnapshot {
    uint64_t sequence;
    uint64_t lockedHzBits;
    uint64_t phase;
} QuantapPipeSourceSnapshot;

void quantap_pipe_source_snapshot_publish(
    QuantapPipeSourceSnapshot* _Nonnull snapshot, int phase, double lockedHz);
/// Writer-side reads (no race).
int quantap_pipe_source_snapshot_phase(QuantapPipeSourceSnapshot* _Nonnull snapshot);
double quantap_pipe_source_snapshot_locked_hz(QuantapPipeSourceSnapshot* _Nonnull snapshot);
int quantap_pipe_source_snapshot_confirmed(QuantapPipeSourceSnapshot* _Nonnull snapshot);

int quantap_pipe_mode_may_configure_on(int sourceConfirmed);
int quantap_pipe_mode_may_configure_without_source(int streaming);

int quantap_pipe_mode_arms_session_before_source_confirm(
    int turningOn, int streaming, int preview);

int quantap_pipe_mode_may_open(int dacReady, int playZeroWipeDone);

/// `completedMask` bit i set when step i finished (see quantapPipeModeStep*).
int quantap_pipe_mode_may_perform(
    int step, uint32_t completedMask, int sourceConfirmed, int dacReady);

double quantap_pipe_mode_egress_rate(double mixHz, int multiplierL, int wantsDSPOn);
int quantap_pipe_mode_rates_match(double a, double b);
int quantap_pipe_mode_all_match(double pack, double ring, double usb, double client);
int quantap_pipe_mode_is_dsp_rate_hop(double pack, double ring, double usb, double client);
/// 1 if DAC is accepting, handoff idle, and clientHz matches targetHz or a DSP multiple.
int quantap_pipe_ready_dac_fail_leaves_live(
    int egressAccepting, int handoffIdle, double targetHz, double clientHz);
int quantap_pipe_mode_should_assert_ready_quad(double usb, double client);
int quantap_pipe_mode_programmed_triple_matches(
    double clock, double client, double ring);

int quantap_pipe_mode_may_request_confirm_adopt_egress(
    int pipeReady, int holdsUntilLock);
int quantap_pipe_mode_may_program_pipe_ready_usb(int holdsUntilLock);
int quantap_pipe_mode_may_restore_playback_after_ready(
    int holdsUntilLock, int postLockScrubPending);
int quantap_pipe_mode_ignores_duplicate_click(int wantOn, int pipeMode);

/// pipeReadyOff play — sole USB Set for the Off stamp.
int quantap_dsp_off_restamp_pipe_ready_off_play_usb_sets(void);

/// afterOffProgram → 0; else mixLiveAtTarget → 0 else 1.
int quantap_dsp_off_restamp_rebuild_usb_sets(int mixLiveAtTarget, int afterOffProgram);

/// One Off toggle = play sets + rebuild(afterOffProgram=1).
int quantap_dsp_off_restamp_usb_sets_per_off_toggle(int mixLiveAfterPipeReadyOff);

/// generations * usbSetsPerOffToggle (generations clamped >= 0).
int quantap_dsp_off_restamp_usb_sets_across_generations(
    int generations, int mixLiveAfterEachPipeReadyOff);

enum {
    quantapRemoteProfileDSPIntentKeep = 0,
    quantapRemoteProfileDSPIntentOn = 1,
    quantapRemoteProfileDSPIntentOff = 2
};

int quantap_remote_profile_dsp_intent_resolve(
    int profileEnabled, int allowed, int sessionOn, int* _Nonnull outShowProfileNotice);

int quantap_dsp_intent_persisted_want_on(int userChoseOff, int hasGlobal, int global, int hasUID, int uidEnabled);
int quantap_dsp_intent_uid_needs_heal(int userChoseOff, int globalOff, int hasUID, int uidEnabled);
int quantap_dsp_intent_ready_mirrors_match(int sessionOn, int pipeModeReady, int pipeModeDSPOnReady);
int32_t quantap_cold_start_dac_usb_should_defer(
    int32_t sessionOn,
    int32_t userChoseOff,
    int32_t globalOff,
    int32_t storedOn,
    int32_t blocked);

/// Host step order for an On/Off transition.
enum {
    quantapPipeModeExecStepNone = 0,
    quantapPipeModeExecStepMute = 1,
    quantapPipeModeExecStepWaitSourceRate = 2,
    quantapPipeModeExecStepDecide = 3,
    quantapPipeModeExecStepPrepareOn = 4,
    quantapPipeModeExecStepPrepareOff = 5,
    quantapPipeModeExecStepRestoreReady = 6,
    /// Segment yield only. `quantap_pipe_mode_exec_next` never returns this step.
    quantapPipeModeExecStepApplyPlan = 7
};

/// Decide points: after the Source wait (On), after prepare (On and Off).
enum {
    quantapPipeModeExecPointConfigure = 1,
    quantapPipeModeExecPointCommit = 2
};

enum {
    quantapPipeModeExecActionNone = 0,
    quantapPipeModeExecActionHoldDownstream = 1,
    quantapPipeModeExecActionRevertOn = 2,
    quantapPipeModeExecActionConfigureOn = 3,
    quantapPipeModeExecActionCommitReady = 4
};

/// Decide action duty bitmask; applicator runs in declaration order.
enum {
    quantapPipeModeActionDutyNone = 0,
    quantapPipeModeActionDutyHoldDownstream = 1 << 0,
    quantapPipeModeActionDutyClearUpsampling = 1 << 1,
    quantapPipeModeActionDutyArmOffOversampleGate = 1 << 2,
    quantapPipeModeActionDutySetMultiplierOne = 1 << 3,
    quantapPipeModeActionDutyBumpPipeGeneration = 1 << 4,
    quantapPipeModeActionDutySetPipeMode = 1 << 5,
    quantapPipeModeActionDutySetHoldCauseMixHuntWait = 1 << 6,
    quantapPipeModeActionDutyPushDSPSettings = 1 << 7,
    quantapPipeModeActionDutySetUpsampling = 1 << 8,
    quantapPipeModeActionDutyAllowOversampledClock = 1 << 9,
    quantapPipeModeActionDutyApplyDSPMultiplier = 1 << 10,
    quantapPipeModeActionDutyRefreshTapEgressLead = 1 << 11,
    quantapPipeModeActionDutyAdoptDSPLastStage = 1 << 12,
    quantapPipeModeActionDutyApplyRememberedMusicChain = 1 << 13,
    /// Host still gates with reenterPipeReadyUSBGate before volume.
    quantapPipeModeActionDutyTryApplyOutputVolume = 1 << 14,
    quantapPipeModeActionDutyApplyLiveBuffer = 1 << 15,
    quantapPipeModeActionDutyCommitPipeMode = 1 << 16,
    quantapPipeModeActionDutyLogCommit = 1 << 17
};

typedef struct QuantapPipeModeActionPlan {
    int32_t action;
    uint32_t duties;
    /// Ready code when `DutySetPipeMode` / `DutyCommitPipeMode` is set; else 0.
    int32_t pipeMode;
} QuantapPipeModeActionPlan;

typedef struct QuantapPipeModeExecutionPlan {
    int32_t wantsOn;
    int32_t reserved;
    uint64_t jobGeneration;
} QuantapPipeModeExecutionPlan;

/// Advance cursor (0 = start); `streaming` is read post-mute. Returns next cursor.
int32_t quantap_pipe_mode_exec_next(
    int32_t wantsOn,
    int32_t cursor,
    int32_t streaming,
    int32_t lastAction,
    int32_t* outStep,
    int32_t* outPoint);

/// Decide action for `point` using Main-turn `currentGeneration` and `sessionDSPOn`.
int32_t quantap_pipe_mode_exec_decide(
    int32_t point,
    int32_t wantsOn,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sourceConfirmed,
    int32_t sessionDSPOn);

/// Populate `out` for `point`; `deferShrink` drops `DutyApplyLiveBuffer` on ConfigureOn.
int32_t quantap_pipe_mode_exec_decide_plan(
    int32_t point,
    int32_t wantsOn,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sourceConfirmed,
    int32_t sessionDSPOn,
    int32_t deferShrink,
    QuantapPipeModeActionPlan* out);

int32_t quantap_pipe_mode_code_from_product(int32_t productOrdinal);
int32_t quantap_pipe_mode_product_from_code(int32_t code);

QUANTAP_C_BRIDGE_END
