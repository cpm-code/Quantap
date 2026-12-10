#include "PipeModeDoor.h"

#include "AudioDeadlinePolicy.h"
#include "Control.h"
#include "GridSessionDoor.h"
#include "MixPlaybackDoor.h"

#include <cmath>
#include <cstring>
#include "AudioDeadlineShared.h"

namespace {

using quantap::policy::ratesMatch;

} // namespace

extern "C" {

int quantap_pipe_mode_source_rate_confirmed(
    int ownsLockRate, double lockedHz) {
    return ((ownsLockRate != 0 && lockedHz >= quantap_pcm_min_rate()) ? 1 : 0);
}

static int32_t pollPipeModeSource(void*) {
    return quantap_pipe_mode_source_confirmed_now();
}

void quantap_pipe_mode_source_wait_budget(uint64_t* timeoutNs, uint64_t* periodNs) {
    if (timeoutNs != nullptr) *timeoutNs = 3ull * 1000ull * 1000ull * 1000ull;
    if (periodNs != nullptr) *periodNs = 50ull * 1000ull * 1000ull;
}

int32_t quantap_control_post_pipe_mode_source_wait(QuantapControl* control, uint64_t token) {
    uint64_t timeoutNs = 0;
    uint64_t periodNs = 0;
    quantap_pipe_mode_source_wait_budget(&timeoutNs, &periodNs);
    return quantap_control_post_wait(
        control, pollPipeModeSource, nullptr, nullptr, periodNs, timeoutNs, token);
}

void quantap_pipe_source_snapshot_publish(
    QuantapPipeSourceSnapshot* snapshot, int phase, double lockedHz) {
    uint64_t bits = 0;
    std::memcpy(&bits, &lockedHz, sizeof bits);
    const uint64_t seq = __atomic_load_n(&snapshot->sequence, __ATOMIC_RELAXED);
    __atomic_store_n(&snapshot->sequence, seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&snapshot->lockedHzBits, bits, __ATOMIC_RELAXED);
    __atomic_store_n(&snapshot->phase, static_cast<uint64_t>(phase), __ATOMIC_RELAXED);
    __atomic_store_n(&snapshot->sequence, seq + 2, __ATOMIC_RELEASE);
}

int quantap_pipe_source_snapshot_confirmed(QuantapPipeSourceSnapshot* snapshot) {
    while (true) {
        const uint64_t before = __atomic_load_n(&snapshot->sequence, __ATOMIC_ACQUIRE);
        if ((before & 1u) != 0) {
            continue;
        }
        const uint64_t bits = __atomic_load_n(&snapshot->lockedHzBits, __ATOMIC_RELAXED);
        const uint64_t phase = __atomic_load_n(&snapshot->phase, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&snapshot->sequence, __ATOMIC_RELAXED) != before) {
            continue;
        }
        double lockedHz = 0;
        std::memcpy(&lockedHz, &bits, sizeof lockedHz);
        const int owns = quantap_grid_session_owns_lock_rate(static_cast<int>(phase));
        return quantap_pipe_mode_source_rate_confirmed(owns, lockedHz);
    }
}

int quantap_pipe_source_snapshot_phase(QuantapPipeSourceSnapshot* snapshot) {
    return static_cast<int>(__atomic_load_n(&snapshot->phase, __ATOMIC_RELAXED));
}

double quantap_pipe_source_snapshot_locked_hz(QuantapPipeSourceSnapshot* snapshot) {
    const uint64_t bits = __atomic_load_n(&snapshot->lockedHzBits, __ATOMIC_RELAXED);
    double lockedHz = 0;
    std::memcpy(&lockedHz, &bits, sizeof lockedHz);
    return lockedHz;
}

int quantap_pipe_mode_may_configure_on(int sourceConfirmed) {
    return ((sourceConfirmed != 0) ? 1 : 0);
}

int quantap_pipe_mode_may_configure_without_source(int streaming) {
    return ((streaming == 0) ? 1 : 0);
}

int quantap_pipe_mode_arms_session_before_source_confirm(
    int turningOn, int streaming, int preview) {
    return ((turningOn == 0 || streaming == 0 || preview != 0) ? 1 : 0);
}

int quantap_pipe_mode_may_open(int dacReady, int playZeroWipeDone) {
    return ((dacReady != 0 && playZeroWipeDone != 0) ? 1 : 0);
}

int quantap_pipe_mode_may_perform(
    int step, uint32_t completedMask, int sourceConfirmed, int dacReady) {
    const auto has = [completedMask](int s) -> bool {
        return (completedMask & (uint32_t{1} << static_cast<uint32_t>(s))) != 0;
    };
    switch (step) {
    case quantapPipeModeStepWaitSourceRate:
        return ((completedMask == 0) ? 1 : 0);
    case quantapPipeModeStepConfigure:
        return ((has(quantapPipeModeStepWaitSourceRate) && sourceConfirmed != 0) ? 1 : 0);
    case quantapPipeModeStepWaitDACReadyHeld:
        return ((has(quantapPipeModeStepConfigure)) ? 1 : 0);
    case quantapPipeModeStepPlayZeroWipeOpen:
        return ((has(quantapPipeModeStepWaitDACReadyHeld) && dacReady != 0) ? 1 : 0);
    default:
        return 0;
    }
}

double quantap_pipe_mode_egress_rate(double mixHz, int multiplierL, int wantsDSPOn) {
    const double mix = mixHz > 0.0 ? mixHz : 0.0;
    if (wantsDSPOn == 0) return mix;
    const int factor = multiplierL > 1 ? multiplierL : 1;
    if (factor <= 1 || mix <= 0) return mix;
    return mix * static_cast<double>(factor);
}

int quantap_pipe_mode_all_match(double pack, double ring, double usb, double client) {
    return ((
                ratesMatch(pack, ring) && ratesMatch(pack, usb) && ratesMatch(pack, client))
                ? 1
                : 0);
}

int quantap_pipe_mode_is_dsp_rate_hop(double pack, double ring, double usb, double client) {
    if (!ratesMatch(pack, ring) || !ratesMatch(usb, client)) {
        return 0;
    }
    const double hi = pack > usb ? pack : usb;
    const double lo = pack < usb ? pack : usb;
    if (lo < kPCMMinRate || ratesMatch(hi, lo)) {
        return 0;
    }
    constexpr int kFactors[] = {2, 4, 8, 16};
    for (int factor : kFactors) {
        if (ratesMatch(hi, lo * static_cast<double>(factor))) {
            return 1;
        }
    }
    return 0;
}

int quantap_pipe_ready_dac_fail_leaves_live(
    int egressAccepting, int handoffIdle, double targetHz, double clientHz) {
    if (egressAccepting == 0 || handoffIdle == 0) return 0;
    if (!(clientHz >= quantap_pcm_min_rate()) || !(targetHz >= quantap_pcm_min_rate())) return 0;
    if (quantap_hal_rate_matches(clientHz, targetHz) != 0) return 1;
    return quantap_pipe_mode_is_dsp_rate_hop(targetHz, targetHz, clientHz, clientHz);
}

int quantap_pipe_mode_should_assert_ready_quad(double usb, double client) {
    return ((usb > 0 || client > 0) ? 1 : 0);
}

int quantap_pipe_mode_programmed_triple_matches(
    double clock, double client, double ring) {
    return ((
                clock >= quantap_pcm_min_rate() && quantap_pipe_mode_all_match(clock, ring, clock, client) != 0)
                ? 1
                : 0);
}

int quantap_pipe_mode_may_request_confirm_adopt_egress(
    int pipeReady, int holdsUntilLock) {
    return ((pipeReady != 0 && holdsUntilLock == 0) ? 1 : 0);
}

int quantap_pipe_mode_may_program_pipe_ready_usb(int holdsUntilLock) {
    return ((holdsUntilLock == 0) ? 1 : 0);
}

int quantap_pipe_mode_may_restore_playback_after_ready(
    int holdsUntilLock, int postLockScrubPending) {
    return ((holdsUntilLock == 0 && postLockScrubPending == 0) ? 1 : 0);
}

int quantap_pipe_mode_ignores_duplicate_click(int wantOn, int pipeMode) {
    return ((
                (wantOn != 0 && pipeMode == quantapPipeModeTransitioningOn) || (wantOn == 0 && pipeMode == quantapPipeModeTransitioningOff))
                ? 1
                : 0);
}

int32_t quantap_pipe_mode_exec_next(
    int32_t wantsOn,
    int32_t cursor,
    int32_t streaming,
    int32_t lastAction,
    int32_t* outStep,
    int32_t* outPoint) {
    *outStep = quantapPipeModeExecStepNone;
    *outPoint = 0;
    switch (cursor) {
    case 0:
        *outStep = quantapPipeModeExecStepMute;
        return 1;
    case 1:
        if (wantsOn == 0) {
            *outStep = quantapPipeModeExecStepPrepareOff;
            return 4;
        }
        if (streaming != 0) {
            *outStep = quantapPipeModeExecStepWaitSourceRate;
            return 2;
        }
        *outStep = quantapPipeModeExecStepPrepareOn;
        return 4;
    case 2:
        *outStep = quantapPipeModeExecStepDecide;
        *outPoint = quantapPipeModeExecPointConfigure;
        return 3;
    case 3:
        if (lastAction != quantapPipeModeExecActionConfigureOn) {
            return -1;
        }
        *outStep = quantapPipeModeExecStepPrepareOn;
        return 4;
    case 4:
        *outStep = quantapPipeModeExecStepDecide;
        *outPoint = quantapPipeModeExecPointCommit;
        return 5;
    case 5:
        if (lastAction != quantapPipeModeExecActionCommitReady) {
            return -1;
        }
        *outStep = quantapPipeModeExecStepRestoreReady;
        return 6;
    default:
        return -1;
    }
}

namespace {

void fillActionDuties(QuantapPipeModeActionPlan* out, int32_t deferShrink) {
    out->duties = quantapPipeModeActionDutyNone;
    switch (out->action) {
    case quantapPipeModeExecActionHoldDownstream:
        out->duties = quantapPipeModeActionDutyHoldDownstream;
        out->pipeMode = 0;
        break;
    case quantapPipeModeExecActionRevertOn: {
        uint32_t duties = quantapPipeModeActionDutyClearUpsampling;
        duties |= quantapPipeModeActionDutyArmOffOversampleGate;
        duties |= quantapPipeModeActionDutySetMultiplierOne;
        duties |= quantapPipeModeActionDutyBumpPipeGeneration;
        duties |= quantapPipeModeActionDutySetPipeMode;
        duties |= quantapPipeModeActionDutySetHoldCauseMixHuntWait;
        duties |= quantapPipeModeActionDutyHoldDownstream;
        duties |= quantapPipeModeActionDutyPushDSPSettings;
        out->duties = duties;
        out->pipeMode = quantapPipeModeMixReady;
        break;
    }
    case quantapPipeModeExecActionConfigureOn: {
        uint32_t duties = quantapPipeModeActionDutySetUpsampling;
        duties |= quantapPipeModeActionDutyAllowOversampledClock;
        duties |= quantapPipeModeActionDutyApplyDSPMultiplier;
        duties |= quantapPipeModeActionDutyRefreshTapEgressLead;
        duties |= quantapPipeModeActionDutyAdoptDSPLastStage;
        duties |= quantapPipeModeActionDutyPushDSPSettings;
        duties |= quantapPipeModeActionDutyApplyRememberedMusicChain;
        duties |= quantapPipeModeActionDutyTryApplyOutputVolume;
        if (deferShrink == 0) {
            duties |= quantapPipeModeActionDutyApplyLiveBuffer;
        }
        out->duties = duties;
        out->pipeMode = 0;
        break;
    }
    case quantapPipeModeExecActionCommitReady: {
        // decide_plan presets pipeMode (MixReady / MixTimesLReady).
        uint32_t duties = quantapPipeModeActionDutyCommitPipeMode;
        duties |= quantapPipeModeActionDutyLogCommit;
        out->duties = duties;
        break;
    }
    default:
        out->pipeMode = 0;
        break;
    }
}

} // namespace

int32_t quantap_pipe_mode_exec_decide_plan(
    int32_t point,
    int32_t wantsOn,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sourceConfirmed,
    int32_t sessionDSPOn,
    int32_t deferShrink,
    QuantapPipeModeActionPlan* out) {
    out->action = quantapPipeModeExecActionNone;
    out->duties = quantapPipeModeActionDutyNone;
    out->pipeMode = 0;
    const bool owns = jobGeneration == currentGeneration;
    if (point == quantapPipeModeExecPointConfigure) {
        if (!owns) {
            out->action = quantapPipeModeExecActionHoldDownstream;
        } else if (quantap_pipe_mode_may_configure_on(sourceConfirmed) != 0) {
            out->action = quantapPipeModeExecActionConfigureOn;
        } else {
            out->action = quantapPipeModeExecActionRevertOn;
        }
        fillActionDuties(out, deferShrink);
        return out->action;
    }
    if (point != quantapPipeModeExecPointCommit) {
        return quantapPipeModeExecActionNone;
    }
    const bool commits = wantsOn != 0
                             ? sessionDSPOn != 0 && quantap_dsp_pipe_may_commit_on(jobGeneration, currentGeneration, sessionDSPOn) != 0
                             : sessionDSPOn == 0 && quantap_dsp_pipe_may_commit_prepare(jobGeneration, currentGeneration, sessionDSPOn) != 0;
    if (commits) {
        out->action = quantapPipeModeExecActionCommitReady;
        out->pipeMode = wantsOn != 0 ? quantapPipeModeMixTimesLReady : quantapPipeModeMixReady;
    } else {
        out->action = quantapPipeModeExecActionHoldDownstream;
    }
    fillActionDuties(out, deferShrink);
    return out->action;
}

int32_t quantap_pipe_mode_exec_decide(
    int32_t point,
    int32_t wantsOn,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sourceConfirmed,
    int32_t sessionDSPOn) {
    QuantapPipeModeActionPlan plan{};
    return quantap_pipe_mode_exec_decide_plan(
        point,
        wantsOn,
        jobGeneration,
        currentGeneration,
        sourceConfirmed,
        sessionDSPOn,
        0,
        &plan);
}

int32_t quantap_pipe_process_hop_for_pipe(int dspOn, int hasIngressRing) {
    if (hasIngressRing == 0) {
        return quantapPipeProcessHopDirect;
    }
    return dspOn != 0 ? quantapPipeProcessHopDSP : quantapPipeProcessHopNoop;
}

int32_t quantap_pipe_mode_code_from_product(int32_t productOrdinal) {
    switch (productOrdinal) {
    case quantapPipeModeMixReady:
    case quantapPipeModeMixTimesLReady:
    case quantapPipeModeTransitioningOff:
    case quantapPipeModeTransitioningOn:
        return productOrdinal;
    default:
        return quantapPipeModeMixReady;
    }
}

int quantap_pipe_mode_rates_match(double a, double b) { return ratesMatch(a, b); }

int32_t quantap_pipe_mode_product_from_code(int32_t code) {
    return quantap_pipe_mode_code_from_product(code);
}

int32_t quantap_cold_start_dac_usb_should_defer(
    int32_t sessionOn,
    int32_t userChoseOff,
    int32_t globalOff,
    int32_t storedOn,
    int32_t blocked) {
    if (sessionOn != 0 || userChoseOff != 0 || globalOff != 0 || blocked != 0) {
        return 0;
    }
    return storedOn != 0 ? 1 : 0;
}

} // extern "C"
