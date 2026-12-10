#pragma once

#include <stdint.h>
#include "MixPlaybackDoor.h"
#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Integer codes match Swift `CaseIterable` declaration order.
enum {
    quantapKeepNotifyFeedThrough = 0,
    quantapKeepNotifyOpenAfterWipe = 1,
    quantapKeepNotifyDeferUntilMusic = 2
};

enum {
    quantapGridProveKindNone = 0,
    quantapGridProveKindKeep = 1,
    quantapGridProveKindScrub = 2
};

enum {
    quantapGridProveStateIdle = 0,
    quantapGridProveStateProving = 1
};

enum {
    quantapGridProveEventTrackNotifyKeep = 0,
    quantapGridProveEventPostLockUnmute = 1,
    quantapGridProveEventProvenSame = 2,
    quantapGridProveEventProvenClean = 3,
    quantapGridProveEventDropRehunt = 4,
    quantapGridProveEventClear = 5
};

enum {
    quantapGridProveActionNone = 0,
    quantapGridProveActionArmKeep = 1,
    quantapGridProveActionArmScrub = 2,
    quantapGridProveActionRelease = 3,
    quantapGridProveActionWipeAndClear = 4,
    quantapGridProveActionClearOnly = 5
};

enum {
    quantapParkFromTapNone = 0,
    quantapParkFromTapParkIdle = 1,
    quantapParkFromTapParkResumeHeld = 2,
    quantapParkFromTapRearmHunting = 3
};

enum {
    quantapStartParkSkipNone = 0,
    quantapStartParkSkipPreserveLock = 1,
    quantapStartParkSkipPreserveHunt = 2
};

enum {
    quantapKeepLeavePhaseIdle = 0,
    quantapKeepLeavePhaseHunting = 1,
    quantapKeepLeavePhaseHandingOff = 2,
    quantapKeepLeavePhasePlaying = 3,
    quantapKeepLeavePhaseHeld = 4
};

int quantap_keep_notify_egress_decision(int softCrossTrackKeep, int musicFeeding);

int quantap_keep_notify_wipes_ring(int soft);

int quantap_keep_notify_soft_release_must_reopen(int softKeep, int gated);

/// Locked handoff may reopen before `.playing`; post-lock unmute and keep-prove still own reopen while held.
int quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(
    int egressGated,
    int ownsLockRate,
    int holdMixHuntWait,
    int holdKeepProve,
    int egressAccepting,
    int ingestEnabled);

int quantap_grid_prove_mask_action(int state, int kind, int event);

int quantap_grid_prove_mask_next_state(int state, int action);

int quantap_grid_prove_mask_next_kind(int kind, int action);

int quantap_grid_prove_mask_shields_rehunt(int state, int kind);

int quantap_grid_prove_mask_may_rehunt(int state, int kind);

int quantap_grid_prove_mask_may_use_gapless_pre_fence(int gaplessPreFence);

int quantap_grid_prove_mask_may_skip_grid_reset_on_arm(int gaplessPreFence);

int quantap_grid_prove_mask_may_release_keep(int state, int kind);

int quantap_scrub_fresh_window_is_fresh_clean(int confirmWindows, int baselineConfirm);

int quantap_scrub_fresh_window_may_release_scrub(int awaitFresh, int freshCleanWindow);

int quantap_tap_sliding_feed_skip_off_vote(int huntArmed, int cadenceGood);

int quantap_grid_hunt_disruption_locked_class(
    int packAtLock,
    int cadenceOutside,
    int playReady,
    int preferredDisagrees,
    int catalogWrongRatePunch);

int quantap_grid_hunt_soft_ride_ride_at_lock(
    int keepSoftRide,
    int packAtLock,
    int wrongDepthPoison,
    int cadenceInBand,
    int preferredDisagrees);

int quantap_grid_hunt_keep_may_release_prove(int cleanUnits, int cleanNeed, int cadenceOutside);

enum {
    quantapKeepProveVerdictHold = 0,
    quantapKeepProveVerdictRelease = 1,
    quantapKeepProveVerdictLeave = 2,
    quantapKeepProveVerdictDrop = 3
};

enum {
    quantapKeepProveLeaveTickHold = 0,
    quantapKeepProveLeaveTickArmHardLeave = 1
};

enum {
    quantapKeepProveLeaveLogWrongRate = 0,
    quantapKeepProveLeaveLogKeepWall = 1,
    quantapKeepProveLeaveLogKeepUnproven = 2
};

typedef struct QuantapKeepProveLeaveTickPlan {
    int32_t action;
    int32_t logWhy;
    int32_t dirtyCold;
    int32_t hasPreselectedHz;
    double preselectedHz;
} QuantapKeepProveLeaveTickPlan;

void quantap_keep_prove_plan_leave_tick(
    int32_t verdict,
    int softRide,
    int modified24,
    int leaveWasWall,
    double lockedHz,
    double preferredHz,
    int hasPreferred,
    QuantapKeepProveLeaveTickPlan* outPlan);

enum {
    quantapKeepProveApplyNone = 0,
    quantapKeepProveApplyRelease = 1,
    quantapKeepProveApplyArmHardLeave = 2
};

typedef struct QuantapKeepProveApply {
    int32_t kind;
    int32_t logWhy;
    int32_t dirtyCold;
    int32_t hasPreselectedHz;
    double preselectedHz;
} QuantapKeepProveApply;

/// Hard residual never drops.
int quantap_pending_wrong_hz_should_drop(
    int whyWrongHz,
    int ownsLock,
    int shieldUp,
    int hardResidual,
    int cadenceOutsideBand);

/// Same-rate gridOff Step requeued while post-lock play Task runs must not arm hard leave.
int quantap_keep_leave_should_arm_step_requeue_hard_leave(
    int ownsLockRate,
    int whyGridOff,
    double candidateHz,
    double lockedHz,
    int huntTaskInFlight);

int quantap_park_from_tap_action(
    int sessionPhase,
    int streaming,
    int tapIOArmed,
    int followsMusic,
    double measuredHz,
    int lost,
    int silent,
    int armed,
    int parkTaskInFlight);

double quantap_monitoring_start_park_hz(
    int sessionPhase,
    double lockedHz,
    double candidateHz,
    double mixHz,
    int followsMusic,
    int armed,
    int aliveWindows);

int quantap_start_park_skip(
    int sessionPhase,
    double parkHz,
    double lockedHz,
    double candidateHz,
    double mixHz,
    int followsMusic,
    int armed,
    int aliveWindows);

int quantap_grid_hunt_has_tap_data(double measuredHz, int lost);

int quantap_grid_hunt_should_listen_on_sensor_publish(
    int confirm16, int confirm24, int modified24, int silent);

double quantap_grid_hunt_follow_music_clock_hz(
    int sessionPhase, double lockedHz, double candidateHz, double mixHz);

int quantap_grid_hunt_should_enter_on_tap_data(int hasTapData, int sessionPhase);

int quantap_grid_hunt_may_park_from_tap(int streaming, int tapIOArmed);

/// Follow-Music owns Nominal — picker override must not park/rehunt.
int quantap_grid_hunt_may_drive_hunt(int followsMusic);

int quantap_grid_hunt_preserves_monitoring_hunt_on_stop(int sessionPhase);

int quantap_grid_hunt_should_cancel_for_user_override(int sessionPhase);

int quantap_grid_hunt_should_resume_from_held(
    int sessionPhase, double measuredHz, int lost, int silent);

int quantap_grid_hunt_pack_match_early_go_applies(int sessionPhase);

int quantap_grid_hunt_may_open_keep_egress(int silent, int musicIO);

int quantap_grid_hunt_should_log_skip_play(
    int sessionPhase, double candidateHz, int mayPlay);

int quantap_mix_clock_hunt_grid_verdict(
    int silent, int lost, int gridPerfect16, int gridPerfect24, int modified24);

int quantap_hunt_egress_pending_open(void);
void quantap_hunt_egress_set_pending_open(int on);

int quantap_hunt_egress_dsp_gate_flushed(void);
void quantap_hunt_egress_set_dsp_gate_flushed(int on);

int quantap_hunt_egress_preserve_lock_pending(void);
void quantap_hunt_egress_set_preserve_lock_pending(int on);

QUANTAP_C_BRIDGE_END
