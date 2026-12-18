#include "PipeModePlanApply.h"
#include "PipeModePlanApplyInternal.hpp"

#include "DACDeadline.h"
#include "DSPEngineControlSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeDSPChromeDoor.h"
#include "HostPostLockInternal.hpp"
#include "PCMFanoutRT.h"
#include "PolicyTablesAudio.h"
#include "SessionExecutionPlayPath.h"

#include "FixedText.hpp"
#include <cstring>

namespace {

struct PlanState {
    int enabled = 0;
    int32_t mult = 1;
    uint64_t generation = 0;
    uint64_t onJob = 0;
    uint64_t offJob = 0;
    uint64_t offEpoch = 0;
};

int hasDuty(uint32_t duties, uint32_t bit) {
    return (duties & bit) != 0 ? 1 : 0;
}

void rememberEnabled(PlanState* state, QuantapPipeModePlanResult* result, int enabled) {
    state->enabled = enabled;
    result->enabledValid = 1;
    result->isUpsamplingEnabled = enabled;
}

void rememberGeneration(PlanState* state, QuantapPipeModePlanResult* result) {
    result->generationValid = 1;
    result->dspPipeGeneration = state->generation;
}

void pushSettings(const QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result, int enabled) {
    if (work->hasSettings == 0 || result->settingsCount >= quantapPipeModePlanSettingsCap) {
        return;
    }
    QuantapControlSessionPayload payload = work->settings;
    payload.op = quantapControlSessionSettings;
    payload.dspOn = enabled != 0 ? 1 : 0;
    payload.multiplier = enabled != 0 ? work->modeWire : 1;
    payload.pipeMode = enabled != 0 ? quantapPipeModeMixTimesLReady : quantapPipeModeMixReady;
    result->settings[result->settingsCount] = payload;
    result->settingsCount += 1;
}

void takeClamp(QuantapPipeModeHostWork* work, PlanState* state, QuantapPipeModePlanResult* result) {
    if (work->clampFn == nullptr) {
        return;
    }
    work->clampFn(work->clampCtx, work);
    state->enabled = work->currentEnabled;
    state->mult = work->currentMultiplier;
    state->generation = work->generation;
    rememberEnabled(state, result, state->enabled);
    result->multiplierValid = 1;
    result->upsampleMultiplier = state->mult;
    rememberGeneration(state, result);
}

int32_t runMultiplier(
    QuantapPipeModeHostWork* work,
    PlanState* state,
    QuantapPipeModePlanResult* result,
    int reconfigure) {
    if (work->hasMultiplier == 0) {
        return state->mult;
    }
    QuantapDSPMultiplierSession session{};
    quantap_dsp_multiplier_sample_preamble(reconfigure, &session);
    QuantapDSPMultiplierApplySampleIn in = work->multiplier;
    in.currentMultiplier = state->mult;
    in.rates = work->rateCount > 0 ? work->rates : nullptr;
    in.rateCount = work->rateCount;
    in.modeRates = work->modeCount > 0 ? work->modeRates : nullptr;
    in.modeDepths = work->modeCount > 0 ? work->modeDepths : nullptr;
    in.modeCount = work->modeCount;
    in.bitDepths = work->depthCount > 0 ? work->bitDepths : nullptr;
    in.depthCount = work->depthCount;
    in.allowed = work->allowedCount > 0 ? work->allowed : nullptr;
    in.allowedCount = work->allowedCount;
    for (;;) {
        const int32_t op = quantap_dsp_multiplier_session_step(&session);
        if (op == quantapDSPMultiplierHostDone) {
            break;
        }
        switch (op) {
        case quantapDSPMultiplierHostSampleEnable: {
            QuantapDSPMultiplierSampleEnableIn enable{};
            enable.sessionOn = state->enabled;
            enable.blocked = work->blocked;
            quantap_dsp_multiplier_sample_policy_fill(op, &enable, nullptr, &session);
            break;
        }
        case quantapDSPMultiplierHostSampleApply:
            in.currentMultiplier = state->mult;
            quantap_dsp_multiplier_sample_policy_fill(op, nullptr, &in, &session);
            break;
        case quantapDSPMultiplierHostClamp:
            if (session.didClamp != 0) {
                takeClamp(work, state, result);
            }
            break;
        case quantapDSPMultiplierHostApply:
            state->mult = session.liveMultiplier;
            result->multiplierValid = 1;
            result->upsampleMultiplier = state->mult;
            result->ditherValid = 1;
            result->ditherCode = quantap_dsp_last_stage_dither(state->mult);
            pushSettings(work, result, state->enabled);
            result->publishDelay = 1;
            if (session.changed != 0) {
                result->syncAB = 1;
            }
            break;
        case quantapDSPMultiplierHostReconfigure:
            quantap_host_reconfigure_capture(work->clockIntent);
            break;
        default:
            break;
        }
    }
    return state->mult;
}

void applyLead(const QuantapPipeModeHostWork* work, int enabled) {
    int fanoutLead = 0;
    int sinkLead = 0;
    quantap_tap_egress_lead_plan(enabled, work->needsFanout, work->leadRate, &fanoutLead, &sinkLead);
    if (work->fanout != nullptr) {
        quantap_fanout_set_lead_frames(static_cast<QuantapFanout*>(work->fanout), fanoutLead);
    }
    if (QuantapDACDeadline* deadline = quantap_source_to_sink_deadline()) {
        quantap_dac_deadline_set_egress_lead(deadline, sinkLead, 0);
    }
}

void recordBuffer(const QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result, int enabled) {
    const double seconds = quantap_pcm_ring_live_target_seconds(work->syncMs, enabled, work->bufferTapRate);
    result->bufferValid = 1;
    result->liveSeconds = seconds;
    result->packedCeiling = quantap_clock_domain_fill_ceiling_seconds(
        seconds, work->lanLeadSeconds, work->usesRemoteHTTP, 0);
    result->dacCeiling = quantap_clock_domain_fill_ceiling_seconds(
        seconds, work->lanLeadSeconds, work->usesRemoteHTTP, 1);
}

void recordVolume(
    const QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result, int allowRestart, int gate) {
    if (work->hasVolume == 0) {
        return;
    }
    result->volume = work->volume;
    result->volume.allowClientRestart = allowRestart;
    result->volumePending = 1;
    result->volumeNeedsUSBGate = gate;
}

void armOff(QuantapPipeModeHostWork* work, PlanState* state, QuantapPipeModePlanResult* result) {
    int cleared = 0;
    state->offEpoch = quantap_dac_clock_intent_arm_off(work->clockIntent, work->mixHzOff, &cleared);
    result->clockCleared = cleared;
    result->spawnOffEpoch = state->offEpoch;
}

void armOn(QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result) {
    quantap_dac_clock_intent_arm_on(work->clockIntent);
    result->clockArmedOn = 1;
}

void applyChain(
    QuantapPipeModeHostWork* work, PlanState* state, QuantapPipeModePlanResult* result) {
    const int32_t saved = work->hasMultiplier;
    const double savedHz = work->multiplier.musicHz;
    work->hasMultiplier = 1;
    work->multiplier.musicHz = work->musicHz;
    runMultiplier(work, state, result, 0);
    work->hasMultiplier = saved;
    work->multiplier.musicHz = savedHz;
    result->chainValid = 1;
    result->chainMusicHz = work->musicHz;
    result->chainMusicBits = work->musicBits;
    result->chainMusicChannels = work->musicChannels;
    result->chainWaiting = quantap_dsp_remembered_chain_shows_waiting(
        work->enginePlaying, work->tapIOStartArmed);
}

void setMultiplierOne(PlanState* state, QuantapPipeModePlanResult* result) {
    state->mult = 1;
    result->multiplierValid = 1;
    result->upsampleMultiplier = 1;
}

void bumpGeneration(PlanState* state, QuantapPipeModePlanResult* result, uint64_t* job) {
    state->generation += 1;
    *job = state->generation;
    rememberGeneration(state, result);
}

void adoptDither(const PlanState* state, QuantapPipeModePlanResult* result) {
    const int32_t mult = state->mult > 0 ? state->mult : 1;
    result->ditherValid = 1;
    result->ditherCode = quantap_dsp_last_stage_dither(mult);
}

} // namespace

void quantap_pipe_mode_plan_exec_duties(
    QuantapPipeModeExecStepSession* session,
    const QuantapPipeModeActionPlan* plan,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result) {
    const uint32_t duties = plan->duties;
    if (hasDuty(duties, quantapPipeModeActionDutyHoldDownstream) != 0) {
        (void)quantap_play_path_hold_downstream();
    }
    PlanState state{};
    state.enabled = session->isUpsamplingEnabled;
    state.mult = work->currentMultiplier > 0 ? work->currentMultiplier : 1;
    state.generation = session->dspPipeGeneration;
    if (hasDuty(duties, quantapPipeModeActionDutyClearUpsampling) != 0) {
        rememberEnabled(&state, result, 0);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyArmOffOversampleGate) != 0) {
        armOff(work, &state, result);
    }
    if (hasDuty(duties, quantapPipeModeActionDutySetMultiplierOne) != 0) {
        setMultiplierOne(&state, result);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyBumpPipeGeneration) != 0) {
        uint64_t ignored = 0;
        bumpGeneration(&state, result, &ignored);
    }
    if (hasDuty(duties, quantapPipeModeActionDutySetPipeMode | quantapPipeModeActionDutyCommitPipeMode) != 0) {
        result->pipeModeValid = 1;
        result->pipeMode = plan->pipeMode;
    }
    if (hasDuty(duties, quantapPipeModeActionDutySetHoldCauseMixHuntWait) != 0) {
        result->holdMixHuntWait = 1;
    }
    if (hasDuty(duties, quantapPipeModeActionDutyPushDSPSettings) != 0) {
        pushSettings(work, result, state.enabled);
    }
    if (hasDuty(duties, quantapPipeModeActionDutySetUpsampling) != 0) {
        rememberEnabled(&state, result, 1);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyAllowOversampledClock) != 0) {
        armOn(work, result);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyApplyDSPMultiplier) != 0) {
        runMultiplier(work, &state, result, 1);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyRefreshTapEgressLead) != 0) {
        applyLead(work, state.enabled);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyAdoptDSPLastStage) != 0) {
        adoptDither(&state, result);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyApplyRememberedMusicChain) != 0) {
        applyChain(work, &state, result);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyTryApplyOutputVolume) != 0) {
        recordVolume(work, result, 0, 1);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyApplyLiveBuffer) != 0) {
        recordBuffer(work, result, state.enabled);
    }
    if (hasDuty(duties, quantapPipeModeActionDutyLogCommit) != 0) {
        char buf[128] = {};
        if (quantap_pipe_mode_exec_commit_log_format(
                plan->pipeMode, session->reason, buf, static_cast<int32_t>(sizeof(buf))) != 0) {
            hostPostLockLog(work->clockIntent, buf);
        }
    }
    session->isUpsamplingEnabled = state.enabled;
    session->dspPipeGeneration = state.generation;
}

namespace {

void applyHopModeDuties(
    uint32_t duties,
    const QuantapPipeModeHopEffect* effect,
    QuantapPipeModeHostWork* work,
    PlanState& state,
    QuantapPipeModePlanResult* result) {
    if (hasDuty(duties, quantapPipeModeHopDutyClearAutoOff) != 0) result->clearAutoOff = 1;
    if (hasDuty(duties, quantapPipeModeHopDutyClearHold) != 0) result->refreshHoldChrome = 1;
    if (hasDuty(duties, quantapPipeModeHopDutySetSessionEnabled) != 0) rememberEnabled(&state, result, effect->wantOn);
    if (hasDuty(duties, quantapPipeModeHopDutyBumpOnGen) != 0) bumpGeneration(&state, result, &state.onJob);
    if (hasDuty(duties, quantapPipeModeHopDutyClearUserChoseOff) != 0) result->userChoseOff = 2;
    if (hasDuty(duties, quantapPipeModeHopDutyAllowOversampled) != 0) armOn(work, result);
    if (hasDuty(duties, quantapPipeModeHopDutySetUserChoseOff) != 0) result->userChoseOff = 1;
    if (hasDuty(duties, quantapPipeModeHopDutyClearDSPAB) != 0) result->clearDSPAB = 1;
    if (hasDuty(duties, quantapPipeModeHopDutySetMultiplierOne) != 0) setMultiplierOne(&state, result);
    if (hasDuty(duties, quantapPipeModeHopDutyBumpOffGen) != 0) bumpGeneration(&state, result, &state.offJob);
    if (hasDuty(duties, quantapPipeModeHopDutyArmOffGate) != 0) armOff(work, &state, result);
    if (hasDuty(duties, quantapPipeModeHopDutyWriteLocalDACPrefs) != 0) {
        result->persistEnabledValid = 1;
        result->persistEnabled = effect->wantOn;
    }
    if (hasDuty(duties, quantapPipeModeHopDutyUpdateProfile) != 0) {
        result->profileValid = 1;
        result->profileOn = effect->profileOn;
    }
    if (hasDuty(duties, quantapPipeModeHopDutyLogBlock) != 0) {
        copyCStrSigned(result->blockLog, static_cast<int>(sizeof(result->blockLog)), effect->blockLog);
    }
}

void applyHopSessionOutputDuties(
    uint32_t duties,
    const QuantapPipeModeHopEffect* effect,
    QuantapPipeModeHostWork* work,
    PlanState& state,
    QuantapPipeModePlanResult* result) {
    if (hasDuty(duties, quantapPipeModeHopDutyComputeMultiplier) != 0) runMultiplier(work, &state, result, 1);
    if (hasDuty(duties, quantapPipeModeHopDutyRefreshTapEgressLead) != 0) applyLead(work, state.enabled);
    if (hasDuty(duties, quantapPipeModeHopDutyAdoptLastStage) != 0) adoptDither(&state, result);
    if (hasDuty(duties, quantapPipeModeHopDutyLogEnabled) != 0) {
        copyCStrSigned(result->enabledLog, static_cast<int>(sizeof(result->enabledLog)), effect->enabledLog);
    }
    if (hasDuty(duties, quantapPipeModeHopDutyPublishDelayVisual) != 0) result->publishDelay = 1;
    if (hasDuty(duties, quantapPipeModeHopDutyPushSettings) != 0) pushSettings(work, result, state.enabled);
    if (hasDuty(duties, quantapPipeModeHopDutyApplyChain) != 0) applyChain(work, &state, result);
    if (hasDuty(duties, quantapPipeModeHopDutyApplyVolume) != 0) {
        recordVolume(work, result, effect->deferClient == 0 ? 1 : 0, 0);
    }
    if (hasDuty(duties, quantapPipeModeHopDutyApplyBuffer) != 0) recordBuffer(work, result, state.enabled);
    if (hasDuty(duties, quantapPipeModeHopDutySetPipeMode) != 0) {
        result->pipeModeValid = 1;
        result->pipeMode = effect->pipeMode;
    }
    if (hasDuty(duties, quantapPipeModeHopDutySpawnOnPlan) != 0) {
        result->spawn = 1;
        result->spawnJob = state.onJob;
        result->spawnDeferShrink = effect->deferShrink;
        result->spawnWillRebuild = effect->willRebuild;
    }
    if (hasDuty(duties, quantapPipeModeHopDutySpawnOffPlan) != 0) {
        result->spawn = 2;
        result->spawnJob = state.offJob;
        result->spawnOffEpoch = state.offEpoch;
        result->spawnDeferShrink = effect->deferShrink;
        result->spawnWillRebuild = effect->willRebuild;
    }
}

} // namespace

void quantap_pipe_mode_plan_hop_duties(
    const QuantapPipeModeHopEffect* effect,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result) {
    const uint32_t duties = effect->duties;
    PlanState state{};
    state.enabled = work->currentEnabled;
    state.mult = work->currentMultiplier > 0 ? work->currentMultiplier : 1;
    state.generation = work->generation;
    applyHopModeDuties(duties, effect, work, state, result);
    applyHopSessionOutputDuties(duties, effect, work, state, result);
    work->currentEnabled = state.enabled;
    work->currentMultiplier = state.mult;
    work->generation = state.generation;
}
