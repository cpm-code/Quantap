#include "GridHuntPlayExecutionDoor.h"
#include "Control.h"
#include "GridSessionDoor.h"
#include "MusicPostLockDoor.h"
#include "MusicRateSeedDoor.h"
#include "KeepLeaveDoor.h"
#include "GridHuntJobSpawnExecutionDoor.h"
#include "TrackRateNotify.h"
#include <cstring>
#include "GridProveApplyExecutionDoor.h"
#include "SessionExecutionRunnerRun.h"

namespace {

template <int Cap, typename Plan>
void push(Plan* plan, int op) {
    if (plan == nullptr || plan->count >= Cap) {
        return;
    }
    plan->ops[plan->count++] = op;
}

} // namespace

extern "C" {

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
    QuantapGridHuntPlayExecutionPlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    outPlan->sessionFacts = 1;
    outPlan->phase = phase;
    outPlan->hold = hold;
    outPlan->historyEnabled = historyEnabled;
    outPlan->hasIdentity = hasIdentity;
    outPlan->identityTrusted = identityTrusted;
    outPlan->dspOn = dspOn;
    outPlan->jobEpoch = jobEpoch;
    outPlan->currentEpoch = currentEpoch;
    outPlan->cancelled = cancelled;
    outPlan->hz = candidateHz;
    outPlan->bits = bits;
    if (quantap_grid_hunt_generation_should_abort_apply(jobEpoch, currentEpoch, cancelled) != 0) {
        outPlan->aborted = 1;
        return;
    }
    const int scrubToZero = quantap_music_post_lock_should_scrub_to_zero(phase, hold);
    outPlan->scrubToZero = scrubToZero;
    outPlan->musicLockAction = quantap_music_lock_action(
        historyEnabled,
        hasIdentity,
        identityTrusted,
        candidateHz,
        hasMusicFile);
    // DSP off: drop a stale Mix×L final before restamp so the file-rate
    // play is not skipped.
    if (dspOn == 0) {
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpClearFinalEgress);
    }
    if (scrubToZero != 0) {
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpSetHandingOff);
    }
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpSetLockedHz);
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpNoteWalkRelock);
    if (scrubToZero != 0) {
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpSetMixHuntWaitHold);
    }
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpSetProvenRate);
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpRememberMusicFormat);
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpApplyTrackRateLock);
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpLogPlayChrome);
    if (scrubToZero != 0) {
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpRunPostLockRestart);
    } else {
        // Playing lands before KeepOpen. The egress gate reads that phase.
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpSetPlaying);
        push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpKeepOpenPlay);
    }
    push<quantapGridHuntPlayExecMaxOps>(outPlan, quantapGridHuntPlayOpClearHuntTask);
}

void quantap_grid_hunt_apply_wake_plan(
    int mayParkFromTap,
    int mayDriveHunt,
    QuantapGridHuntApplyWakePlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    if (mayParkFromTap == 0 || mayDriveHunt == 0) {
        return;
    }
    push<quantapGridHuntApplyWakeMaxOps>(outPlan, quantapGridHuntApplyWakeOpTickProveRelease);
    push<quantapGridHuntApplyWakeMaxOps>(outPlan, quantapGridHuntApplyWakeOpTickHardLeave);
    push<quantapGridHuntApplyWakeMaxOps>(outPlan, quantapGridHuntApplyWakeOpWipeDSPHopOnLockedGate);
    push<quantapGridHuntApplyWakeMaxOps>(outPlan, quantapGridHuntApplyWakeOpOpenPendingKeepIfPlaying);
    push<quantapGridHuntApplyWakeMaxOps>(outPlan, quantapGridHuntApplyWakeOpDrainApply);
}

void quantap_grid_hunt_job_spawn_execution_plan(
    int32_t jobKind,
    int invalidateFirst,
    int disarmOnInvalidate,
    int mintBeforeStepPlay,
    int forceColdStart,
    int32_t playBits,
    double hz,
    uint64_t epoch,
    QuantapGridHuntJobSpawnExecutionPlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    outPlan->jobKind = jobKind;
    outPlan->disarmOnInvalidate = disarmOnInvalidate;
    outPlan->forceColdStart = forceColdStart;
    outPlan->playBits = playBits;
    outPlan->hz = hz;
    outPlan->epoch = epoch;
    if (invalidateFirst != 0) {
        push<quantapGridHuntJobSpawnExecMaxOps>(outPlan, quantapGridHuntJobSpawnOpInvalidate);
    }
    if (jobKind == quantapGridHuntJobKindPark) {
        push<quantapGridHuntJobSpawnExecMaxOps>(outPlan, quantapGridHuntJobSpawnOpSetParkInFlight);
    } else if (mintBeforeStepPlay != 0) {
        push<quantapGridHuntJobSpawnExecMaxOps>(outPlan, quantapGridHuntJobSpawnOpMintEpoch);
    }
    push<quantapGridHuntJobSpawnExecMaxOps>(outPlan, quantapGridHuntJobSpawnOpSpawnTask);
}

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
    QuantapGridHuntPlayApplyResult* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    out->nextPhase = phase;
    out->hz = candidateHz;
    out->bits = bits;
    QuantapGridHuntPlayExecutionPlan plan{};
    quantap_grid_hunt_play_execution_plan(
        phase, hold, historyEnabled, hasIdentity, identityTrusted, candidateHz, bits, dspOn,
        jobEpoch, currentEpoch, cancelled, hasMusicFile, &plan);
    out->aborted = plan.aborted;
    out->scrubToZero = plan.scrubToZero;
    out->musicLockAction = plan.musicLockAction;
    out->hz = plan.hz;
    out->bits = plan.bits;
    if (plan.aborted != 0) return;
    for (int32_t index = 0; index < plan.count; ++index) {
        switch (plan.ops[index]) {
        case quantapGridHuntPlayOpSetHandingOff:
            out->nextPhase = quantapTrackRatePhaseHandingOff;
            break;
        case quantapGridHuntPlayOpSetPlaying:
            out->nextPhase = quantapTrackRatePhasePlaying;
            break;
        case quantapGridHuntPlayOpSetMixHuntWaitHold:
            out->setMixHuntWaitHold = 1;
            break;
        case quantapGridHuntPlayOpClearFinalEgress:
            out->clearFinalEgress = 1;
            break;
        case quantapGridHuntPlayOpRunPostLockRestart:
            out->runPostLockRestart = 1;
            break;
        case quantapGridHuntPlayOpKeepOpenPlay:
            out->keepOpenPlay = 1;
            break;
        case quantapGridHuntPlayOpSetProvenRate:
            out->setProvenRate = 1;
            break;
        case quantapGridHuntPlayOpRememberMusicFormat:
            out->rememberMusicFormat = 1;
            break;
        case quantapGridHuntPlayOpApplyTrackRateLock:
            out->applyTrackRateLock = 1;
            break;
        case quantapGridHuntPlayOpLogPlayChrome:
            out->logPlayChrome = 1;
            break;
        case quantapGridHuntPlayOpClearHuntTask:
            out->clearHuntTask = 1;
            break;
        case quantapGridHuntPlayOpNoteWalkRelock:
            out->noteWalkRelock = 1;
            break;
        default:
            break;
        }
    }
}

} // extern "C"

namespace {

void push(QuantapGridProveApplyExecutionPlan* plan, int op) {
    if (plan == nullptr || plan->count >= quantapGridProveApplyExecMaxOps) {
        return;
    }
    plan->ops[plan->count++] = op;
}

void planArmKeep(QuantapGridProveApplyExecutionPlan* plan, int gaplessPreFence) {
    push(plan, quantapGridProveApplyOpClearCounts);
    if (quantap_grid_prove_mask_may_skip_grid_reset_on_arm(gaplessPreFence) != 0) {
        push(plan, quantapGridProveApplyOpSetGaplessKeepPack);
        push(plan, quantapGridProveApplyOpResetSlidingDepthOnly);
    } else {
        push(plan, quantapGridProveApplyOpClearGaplessKeepPack);
        push(plan, quantapGridProveApplyOpResetGridRamp);
        push(plan, quantapGridProveApplyOpWipePlayPath);
    }
    push(plan, quantapGridProveApplyOpCommitStateKind);
    push(plan, quantapGridProveApplyOpTapGridProveOff);
    push(plan, quantapGridProveApplyOpTapSoftFeedFromGapless);
    push(plan, quantapGridProveApplyOpSetGaplessPreFence);
    push(plan, quantapGridProveApplyOpArmKeepCounter);
    if (quantap_grid_prove_mask_may_use_gapless_pre_fence(gaplessPreFence) != 0) {
        push(plan, quantapGridProveApplyOpLogArmKeepGapless);
    } else {
        push(plan, quantapGridProveApplyOpLogArmKeepGrace);
    }
}

void planArmScrub(QuantapGridProveApplyExecutionPlan* plan) {
    push(plan, quantapGridProveApplyOpClearScrubFreshWindow);
    push(plan, quantapGridProveApplyOpClearCounts);
    push(plan, quantapGridProveApplyOpClearGaplessPreFenceFlag);
    push(plan, quantapGridProveApplyOpTapSoftFeedOff);
    push(plan, quantapGridProveApplyOpCommitStateKind);
    push(plan, quantapGridProveApplyOpTapGridProveFromShield);
    push(plan, quantapGridProveApplyOpArmScrubAllowance);
    push(plan, quantapGridProveApplyOpLogArmScrub);
}

void planRelease(QuantapGridProveApplyExecutionPlan* plan, int kind) {
    plan->releaseFromKeep = kind == quantapGridProveKindKeep ? 1 : 0;
    plan->releaseFromScrub = kind == quantapGridProveKindScrub ? 1 : 0;
    push(plan, quantapGridProveApplyOpClearScrubFreshWindow);
    push(plan, quantapGridProveApplyOpClearCounts);
    push(plan, quantapGridProveApplyOpClearGaplessPreFenceFlag);
    push(plan, quantapGridProveApplyOpSoftReleaseReopenEgress);
    push(plan, quantapGridProveApplyOpTapSoftFeedOff);
    push(plan, quantapGridProveApplyOpCommitStateKind);
    push(plan, quantapGridProveApplyOpTapGridProveOff);
    push(plan, quantapGridProveApplyOpKeepReleaseReenterGate);
    push(plan, quantapGridProveApplyOpKeepReleaseReopenDownstream);
    push(plan, quantapGridProveApplyOpKeepReleaseClearHold);
    push(plan, quantapGridProveApplyOpKeepReleaseHoldDownstream);
    push(plan, quantapGridProveApplyOpLogKeepReleaseSoft);
    push(plan, quantapGridProveApplyOpLogKeepRelease);
    push(plan, quantapGridProveApplyOpLogScrubSettle);
}

void planWipeAndClear(QuantapGridProveApplyExecutionPlan* plan) {
    push(plan, quantapGridProveApplyOpClearGaplessKeepPack);
    push(plan, quantapGridProveApplyOpClearScrubFreshWindow);
    push(plan, quantapGridProveApplyOpClearCounts);
    push(plan, quantapGridProveApplyOpClearGaplessPreFenceFlag);
    push(plan, quantapGridProveApplyOpTapSoftFeedOff);
    push(plan, quantapGridProveApplyOpClearScrubSeekPending);
    push(plan, quantapGridProveApplyOpCommitStateKind);
    push(plan, quantapGridProveApplyOpTapGridProveOff);
    push(plan, quantapGridProveApplyOpWipeDropHoldMixHuntWait);
    push(plan, quantapGridProveApplyOpWipeDropHoldDownstream);
    push(plan, quantapGridProveApplyOpLogWipeDrop);
}

void planClearOnly(QuantapGridProveApplyExecutionPlan* plan) {
    push(plan, quantapGridProveApplyOpClearGaplessKeepPack);
    push(plan, quantapGridProveApplyOpClearScrubFreshWindow);
    push(plan, quantapGridProveApplyOpClearCounts);
    push(plan, quantapGridProveApplyOpClearGaplessPreFenceFlag);
    push(plan, quantapGridProveApplyOpTapSoftFeedOff);
    push(plan, quantapGridProveApplyOpClearScrubSeekPending);
    push(plan, quantapGridProveApplyOpCommitStateKind);
    push(plan, quantapGridProveApplyOpTapGridProveOff);
    push(plan, quantapGridProveApplyOpClearOnlyClearHold);
}

} // namespace

extern "C" {

void quantap_grid_prove_apply_execution_plan(
    int state,
    int kind,
    int event,
    int gaplessPreFence,
    QuantapGridProveApplyExecutionPlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    const int action = quantap_grid_prove_mask_action(state, kind, event);
    outPlan->action = action;
    if (action == quantapGridProveActionNone) {
        return;
    }
    outPlan->nextState = quantap_grid_prove_mask_next_state(state, action);
    outPlan->nextKind = quantap_grid_prove_mask_next_kind(kind, action);
    outPlan->useGaplessPreFence =
        quantap_grid_prove_mask_may_use_gapless_pre_fence(gaplessPreFence);
    switch (action) {
    case quantapGridProveActionArmKeep:
        planArmKeep(outPlan, gaplessPreFence);
        break;
    case quantapGridProveActionArmScrub:
        planArmScrub(outPlan);
        break;
    case quantapGridProveActionRelease:
        planRelease(outPlan, kind);
        break;
    case quantapGridProveActionWipeAndClear:
        planWipeAndClear(outPlan);
        break;
    case quantapGridProveActionClearOnly:
        planClearOnly(outPlan);
        break;
    default:
        break;
    }
}

void quantap_grid_prove_apply_run_inputs_from_plan(
    const QuantapGridProveApplyExecutionPlan* plan,
    int32_t tapGridSoftFeed,
    int32_t gridProveGaplessPreFence,
    QuantapGridProveApplyRunInputs* outInputs) {
    if (plan == nullptr || outInputs == nullptr) {
        return;
    }
    const int32_t wasKeep = plan->releaseFromKeep;
    const int32_t softKeep =
        wasKeep != 0 && (tapGridSoftFeed != 0 || gridProveGaplessPreFence != 0) ? 1 : 0;
    outInputs->gapless = plan->useGaplessPreFence;
    outInputs->softKeep = softKeep;
    outInputs->wasKeep = wasKeep;
    outInputs->wasScrub = plan->releaseFromScrub;
}

} // extern "C"
