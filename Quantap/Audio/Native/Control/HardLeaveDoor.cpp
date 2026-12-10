#include "HardLeaveDoor.h"
#include "TapGridBins.h"
#include "GridHuntListenState.h"
#include "KeepLeaveDoor.h"
#include "PolicyTables.h"
#include "AudioDeadlinePolicy.h"
#include "GridHuntListen.h"
#include "MusicRateSeedDoor.h"
#include <climits>
#include "HardLeaveCommitExecution.h"
#include "MixClockControl.h"
#include "DACDeadline.h"
#include "LockFreePCMRingBuffer.h"
#include "SourceToSink.h"
#include "PCMFanoutRT.h"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "FixedText.hpp"
#include <cstring>

namespace {

constexpr int kCommitPhases[] = {
    quantapHardLeaveCommitMute,
    quantapHardLeaveCommitFanoutStop,
    quantapHardLeaveCommitWipe,
    quantapHardLeaveCommitGate,
};

constexpr const char* kLogTokens[] = {
    "hard_leave_arm",
    "hard_leave_abort",
    "hard_leave_mute",
    "hard_leave_fanout_stop",
    "hard_leave_wipe",
    "hard_leave_gate",
    "hard_leave_walk_same_rate",
    "hard_leave_notify_keep",
};

} // namespace

extern "C" {

int quantap_hard_leave_may_arm(int ownsLock, uint64_t armedEpoch) {
    return ((ownsLock != 0 && armedEpoch == 0) ? 1 : 0);
}

int quantap_hard_leave_may_abort_keep_prove(int proveKind, int32_t verdict) {
    if (proveKind != quantapGridProveKindKeep) return 0;
    return ((verdict == (int32_t)quantapKeepProveRelease) ? 1 : 0);
}

int quantap_hard_leave_commit_hold_ticks(double sampleRate) {
    const int frames = quantap_play_hold_samples(sampleRate);
    const int hold = frames > 1 ? frames : 1;
    const long long quantum = quantapTapIOProcFrames;
    const long long ticks = ((long long)hold + quantum - 1) / quantum;
    if (ticks > INT_MAX) return INT_MAX;
    return (int)ticks;
}

int quantap_hard_leave_tick_action(
    uint64_t armedEpoch, int ticksRemaining, int* outNextTicks) {
    if (outNextTicks == nullptr) return quantapHardLeaveTickNoop;
    if (armedEpoch == 0) {
        *outNextTicks = 0;
        return quantapHardLeaveTickNoop;
    }
    if (ticksRemaining <= 0) {
        *outNextTicks = 0;
        return quantapHardLeaveTickCommit;
    }
    const int next = ticksRemaining - 1;
    *outNextTicks = next;
    if (next == 0) return quantapHardLeaveTickCommit;
    return quantapHardLeaveTickHold;
}

int quantap_hard_leave_may_commit(int ownsLock) { return ((ownsLock != 0) ? 1 : 0); }

int quantap_hard_leave_commit_phase_count(void) {
    return (int)(sizeof(kCommitPhases) / sizeof(kCommitPhases[0]));
}

int quantap_hard_leave_commit_phase_at(int index) {
    if (index < 0 || index >= quantap_hard_leave_commit_phase_count()) return -1;
    return kCommitPhases[index];
}

double quantap_hard_leave_arm_hold_sample_rate(double lockedHz, double candidateHz) {
    const double minR = quantap_pcm_min_rate();
    const double picked = lockedHz >= minR ? lockedHz : candidateHz;
    return picked >= minR ? picked : minR;
}

int quantap_hard_leave_force_commit_needs_mint(uint64_t armedEpoch) {
    return ((armedEpoch == 0) ? 1 : 0);
}

int quantap_hard_leave_walk_relock_action(double fromHz, double landedHz) {
    const double minR = quantap_pcm_min_rate();
    if (!(fromHz >= minR)) return quantapHardLeaveWalkNoop;
    const double keptFrom = quantap_play_rate_keep_hz(fromHz);
    const double keptLanded = quantap_play_rate_keep_hz(landedHz);
    if (keptFrom > 0.0 && quantap_hal_rate_matches(keptFrom, keptLanded) != 0) {
        return quantapHardLeaveWalkSameRate;
    }
    return quantapHardLeaveWalkClear;
}

void quantap_hard_leave_state_zero(QuantapHardLeaveState* state) {
    if (state == nullptr) return;
    *state = QuantapHardLeaveState{};
}

const char* quantap_hard_leave_log_token(int which) {
    if (which < 0 || which >= (int)(sizeof(kLogTokens) / sizeof(kLogTokens[0]))) {
        return "";
    }
    return kLogTokens[which];
}

int quantap_hard_leave_orchestrate_tick(
    QuantapHardLeaveState* state, int32_t* outNextTicks) {
    if (state == nullptr || outNextTicks == nullptr) return quantapHardLeaveTickNoop;
    int32_t next = 0;
    const int action = quantap_hard_leave_tick_action(
        state->armedEpoch, state->commitTicksRemaining, &next);
    if (action == quantapHardLeaveTickHold || action == quantapHardLeaveTickCommit) {
        state->commitTicksRemaining = next;
    }
    *outNextTicks = next;
    return action;
}

int quantap_hard_leave_orchestrate_walk_relock(
    QuantapHardLeaveState* state, double landedHz, int* outLogSameRate) {
    if (outLogSameRate != nullptr) *outLogSameRate = 0;
    if (state == nullptr) return quantapHardLeaveWalkNoop;
    const int action =
        quantap_hard_leave_walk_relock_action(state->walkFromHz, landedHz);
    switch (action) {
    case quantapHardLeaveWalkSameRate:
        if (outLogSameRate != nullptr) *outLogSameRate = 1;
        state->walkFromHz = 0.0;
        state->committed = 0;
        break;
    case quantapHardLeaveWalkClear:
        // Any relock after hard leave (same or stepped rate) ends committed soft-keep, so the keep soft-rides once playing again.
        state->walkFromHz = 0.0;
        state->committed = 0;
        break;
    default:
        break;
    }
    return action;
}

int quantap_hard_leave_notify_decide(
    uint64_t armedEpoch, int ownsLock, int notifyKind) {
    if (armedEpoch == 0) return quantapHardLeaveNotifyNoop;
    if (ownsLock == 0) return quantapHardLeaveNotifyProceed;
    switch (notifyKind) {
    case quantapHardLeaveNotifyMonitorGone:
        return quantapHardLeaveNotifyKeep;
    case quantapHardLeaveNotifyMixNominal:
    case quantapHardLeaveNotifyMonitorBack:
    default:
        return quantapHardLeaveNotifyProceed;
    }
}

} // extern "C"

extern "C" {

void quantap_hard_leave_commit_apply_mute(
    const QuantapHardLeaveCommitBindings* bindings,
    const char* reason) {
    if (reason == nullptr) {
        return;
    }
    const char* muteToken = quantap_hard_leave_log_token(quantapHardLeaveLogMute);
    char buf[192];
    (void)formatInto(buf, "{} — {}", muteToken != nullptr ? muteToken : "hard-leave mute", reason);
    pushMixClockNote(buf);

    if (bindings == nullptr) {
        return;
    }
    if (bindings->deadline != nullptr) {
        quantap_dac_deadline_io_phase_apply_mute_stop(bindings->deadline);
        quantap_dac_deadline_snap_gain(bindings->deadline, 0.f);
        quantap_dac_deadline_set_egress_accepting(bindings->deadline, 0);
        quantap_dac_deadline_reset_preroll(bindings->deadline);
    }
}

void quantap_hard_leave_commit_apply_fanout_stop(
    const QuantapHardLeaveCommitBindings* bindings) {
    pushMixClockNote(quantap_hard_leave_log_token(quantapHardLeaveLogFanoutStop));
    if (bindings == nullptr) {
        return;
    }
    quantapSessionExecutionDisablePlayPathIngest(bindings);
    if (bindings->fanout != nullptr) {
        quantap_fanout_stop(bindings->fanout);
    }
}

void quantap_hard_leave_commit_apply_wipe(
    const QuantapHardLeaveCommitBindings* bindings,
    int32_t cutFrames) {
    pushMixClockNote(quantap_hard_leave_log_token(quantapHardLeaveLogWipe));
    quantap_source_to_sink_wipe_live_slot("hard-leave wipe");
    if (bindings == nullptr) {
        return;
    }
    if (cutFrames > 0) {
        quantapSessionExecutionDisablePlayPathIngest(bindings);
        quantap_session_execution_wipe_hunt_egress_rings(bindings);
        if (bindings->fanout != nullptr) {
            quantap_fanout_stop(bindings->fanout);
        }
        pushMixClockNote("pre-roll wipe — bad tail dropped");
        return;
    }
    quantap_session_execution_wipe_hunt_egress_rings(bindings);
}

void quantap_hard_leave_commit_apply_gate(
    const QuantapHardLeaveCommitBindings* bindings,
    const char* reason,
    QuantapHardLeaveCommitGateState* outState) {
    pushMixClockNote(quantap_hard_leave_log_token(quantapHardLeaveLogGate));
    quantap_session_execution_apply_hunt_step_gate(bindings, reason, outState);
}

} // extern "C"

extern "C" {

void quantap_hard_leave_commit_execution_plan(
    int ownsLock,
    int32_t cutFrames,
    QuantapHardLeaveCommitExecutionPlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    outPlan->cutFrames = cutFrames;
    if (quantap_hard_leave_may_commit(ownsLock) == 0) {
        outPlan->clearedOnly = 1;
        return;
    }
    const int n = quantap_hard_leave_commit_phase_count();
    for (int i = 0; i < n && outPlan->count < quantapHardLeaveCommitExecMaxOps; ++i) {
        outPlan->ops[outPlan->count++] = quantap_hard_leave_commit_phase_at(i);
    }
}

} // extern "C"
