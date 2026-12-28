#include "PipeModeHopSession.h"
#include "FixedText.hpp"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeDSPChromeBridge.h"
#include "HostPipeSamplePolicyBridge.h"
#include "PipeModeBridge.h"
#include <atomic>
#include <cstring>
#include "HostPostLockInternal.hpp"
#include "DACAUHALBridge.h"
#include "MixPlaybackBridge.h"
#include "MusicPostLockBridge.h"
#include "PipeModePlanApply.h"
#include "SessionOrchestrationState.h"

void quantap_pipe_mode_hop_live_sample_fill(
    const QuantapPipeModeHopLiveSampleIn* in,
    QuantapPipeModeHopSession* session) {
    if (in == nullptr || session == nullptr) {
        return;
    }
    session->diagnosticPersist =
        (in->bitExactDiagnostic != 0 && in->persistIntent != 0) ? 1 : 0;
    session->persist = in->persistIntent;
    session->wantOn = in->wantOn;
    session->sessionOn = in->sessionOn;
    session->engineOn = in->engineOn;
    session->pipeMode = in->pipeMode;
    session->blocked = in->blocked;
    session->blockCode = in->blockCode;
    session->streaming = in->streaming;
    session->isPreview = in->isPreview;
    session->holdIsHolding = in->holdIsHolding;
    QuantapPipeModeHopSamplePolicyIn hopIn = {};
    hopIn.huntPhase = in->huntPhase;
    hopIn.streaming = in->streaming;
    QuantapPipeModeHopSamplePolicyOut hopOut = {};
    quantap_pipe_mode_hop_sample_policy_fill(&hopIn, &hopOut);
    session->holdsReadyUSB = hopOut.holdsReadyUSB;
}

void quantap_pipe_mode_hop_bind_reason(
    QuantapPipeModeHopSession* session,
    const char* reason) {
    if (session != nullptr) {
        copyCStr(session->reason, reason);
    }
}

namespace {

const char* pipeModeName(int32_t code) {
    switch (code) {
    case quantapPipeModeMixTimesLReady:
        return "mixTimesLReady";
    case quantapPipeModeTransitioningOff:
        return "transitioningOff";
    case quantapPipeModeTransitioningOn:
        return "transitioningOn";
    default:
        return "mixReady";
    }
}

const char* wantRaw(int32_t wantOn) {
    return wantOn != 0 ? "mixTimesL" : "mix";
}

void setFormatLog(void* ctx, const char* line) {
    if (line == nullptr || line[0] == '\0') {
        return;
    }
    quantap_host_set_text(ctx, quantapHostTextFormatLog, line);
}

void emitFormatLog(void* ctx, int32_t op) {
    quantap_host_perform(ctx, op);
}

void emitMixClockLog(void* ctx, int32_t op) {
    quantap_host_perform(ctx, op);
}

void logBlock(void* ctx, const QuantapPipeModeHopSession* session) {
    const char* line = quantap_dsp_enable_block_reason_line(session->blockCode);
    if (line != nullptr && line[0] != '\0') {
        setFormatLog(ctx, line);
        emitFormatLog(ctx, quantapPipeModeHopHostLogBlock);
    }
}

void logTransition(void* ctx, const QuantapPipeModeHopSession* session) {
    char buf[192];
    const int32_t wrote = quantap_pipe_mode_hop_log_transition_format(
        pipeModeName(session->pipeMode),
        wantRaw(session->wantOn),
        session->reason,
        buf,
        static_cast<int32_t>(sizeof(buf)));
    if (wrote != 0) {
        setFormatLog(ctx, buf);
        emitMixClockLog(ctx, quantapPipeModeHopHostLogTransition);
    }
}

void logReady(void* ctx, const QuantapPipeModeHopSession* session) {
    char buf[128];
    const int32_t wrote = quantap_pipe_mode_hop_log_ready_format(
        session->reason,
        buf,
        static_cast<int32_t>(sizeof(buf)));
    if (wrote != 0) {
        setFormatLog(ctx, buf);
        emitMixClockLog(ctx, quantapPipeModeHopHostLogReady);
    }
}

void logEnabled(void* ctx, const QuantapPipeModeHopSession* session) {
    const char* line = quantap_pipe_mode_hop_log_enabled_line(session->wantOn);
    if (line != nullptr && line[0] != '\0') {
        setFormatLog(ctx, line);
        emitFormatLog(ctx, quantapPipeModeHopHostLogEnabled);
    }
}

void writePrefs(void* ctx, const QuantapPipeModeHopSession* session) {
    quantap_host_prefs_write_int(ctx, "isUpsamplingEnabled", session->wantOn);
    quantap_host_perform(ctx, quantapPipeModeHopHostWritePrefs);
}

} // namespace

void quantap_pipe_mode_hop_perform(
    void* ctx,
    QuantapPipeModeHopSession* session,
    int32_t op) {
    if (ctx == nullptr) {
        return;
    }
    switch (op) {
    case quantapPipeModeHopHostSample:
        if (session != nullptr) {
            quantap_host_sample(ctx, quantapHostSamplePipeModeHop, session);
        }
        return;
    case quantapPipeModeHopHostLogBlock:
        if (session != nullptr) {
            logBlock(ctx, session);
        }
        return;
    case quantapPipeModeHopHostLogTransition:
        if (session != nullptr) {
            logTransition(ctx, session);
        }
        return;
    case quantapPipeModeHopHostLogReady:
        if (session != nullptr) {
            logReady(ctx, session);
        }
        return;
    case quantapPipeModeHopHostLogEnabled:
        if (session != nullptr) {
            logEnabled(ctx, session);
        }
        return;
    case quantapPipeModeHopHostWritePrefs:
        if (session != nullptr) {
            writePrefs(ctx, session);
        }
        return;
    default:
        quantap_host_perform(ctx, op);
        return;
    }
}

namespace {

std::atomic<const QuantapPipeModeHopEffect*> gBoundHopEffect{nullptr};

void emitHopLog(void* ctx, const char* line) {
    if (line == nullptr || line[0] == '\0') {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        hostPostLockLog(ctx, line);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, line);
    }
}

int readyState(const QuantapPipeModeHopSession* session) {
    return session->wantOn != 0 ? quantapPipeModeMixTimesLReady
                                : quantapPipeModeMixReady;
}

/// The session flag and the capture engine are separate yields: On with the engine still off never pushed settings or started the loop, so the DSP meter stays dark.
int engineOutOfStep(const QuantapPipeModeHopSession* session) {
    if (session->wantOn != 0) return session->engineOn == 0 ? 1 : 0;
    return session->engineOn != 0 ? 1 : 0;
}

void setHopPipeMode(
    QuantapPipeModeHopSession* session, QuantapPipeModeHopEffect* out, int32_t mode) {
    session->pipeMode = mode;
    out->pipeMode = mode;
    out->duties |= quantapPipeModeHopDutySetPipeMode;
}

void setHopProfile(
    QuantapPipeModeHopSession* session, QuantapPipeModeHopEffect* out, int32_t on) {
    session->profileOn = on;
    out->profileOn = on;
    out->duties |= quantapPipeModeHopDutyUpdateProfile;
}

} // namespace

void quantap_pipe_mode_hop_bind_effect(const QuantapPipeModeHopEffect* effect) {
    gBoundHopEffect.store(effect, std::memory_order_release);
}

void quantap_pipe_mode_hop_collect_effect(
    QuantapPipeModeHopSession* session,
    QuantapPipeModeHopEffect* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapPipeModeHopEffect{};
    if (session == nullptr) {
        return;
    }
    out->wantOn = session->wantOn;
    if (session->diagnosticPersist != 0) {
        return;
    }
    if (session->wantOn != 0 && session->blocked != 0) {
        setHopProfile(session, out, 1);
        const char* line = quantap_dsp_enable_block_reason_line(session->blockCode);
        if (line != nullptr && line[0] != '\0') {
            copyCStr(out->blockLog, line);
            out->duties |= quantapPipeModeHopDutyLogBlock;
        }
        return;
    }
    const int outOfStep = engineOutOfStep(session);
    if (outOfStep == 0 &&
        session->sessionOn == session->wantOn && session->pipeMode == readyState(session)) {
        if (session->persist != 0 && session->wantOn == 0) {
            out->duties |= quantapPipeModeHopDutySetUserChoseOff;
        }
        return;
    }
    const int turningOffWhileEngineOn = session->wantOn == 0 && session->engineOn != 0;
    if (turningOffWhileEngineOn == 0 &&
        quantap_pipe_mode_ignores_duplicate_click(
            session->wantOn, session->pipeMode) != 0 &&
        (session->wantOn != 0 || session->sessionOn == 0)) {
        return;
    }
    session->cancelPending =
        (session->wantOn == 0 && session->sessionOn == 0 &&
         session->pipeMode == quantapPipeModeTransitioningOn)
            ? 1
            : 0;
    out->duties |= quantapPipeModeHopDutyClearAutoOff;
    setHopPipeMode(
        session,
        out,
        session->wantOn != 0 ? quantapPipeModeTransitioningOn
                             : quantapPipeModeTransitioningOff);
    (void)quantap_pipe_mode_hop_log_transition_format(
        pipeModeName(session->pipeMode),
        wantRaw(session->wantOn),
        session->reason,
        out->transitionLog,
        static_cast<int32_t>(sizeof(out->transitionLog)));
    if (session->sessionOn == session->wantOn && session->cancelPending == 0 && outOfStep == 0) {
        return;
    }
    if (session->holdsReadyUSB == 0 && session->holdIsHolding != 0) {
        out->duties |= quantapPipeModeHopDutyClearHold;
    }
    session->armSessionNow = quantap_pipe_mode_arms_session_before_source_confirm(
        session->wantOn, session->streaming, session->isPreview);
    if (session->armSessionNow != 0) {
        out->duties |= quantapPipeModeHopDutySetSessionEnabled;
    }
    if (session->wantOn != 0) {
        out->duties |= quantapPipeModeHopDutyBumpOnGen | quantapPipeModeHopDutyClearUserChoseOff;
        if (session->armSessionNow != 0) {
            out->duties |= quantapPipeModeHopDutyAllowOversampled;
        }
    } else {
        if (session->persist != 0) {
            out->duties |= quantapPipeModeHopDutySetUserChoseOff;
        }
        out->duties |= quantapPipeModeHopDutyClearDSPAB |
                       quantapPipeModeHopDutySetMultiplierOne |
                       quantapPipeModeHopDutyBumpOffGen |
                       quantapPipeModeHopDutyArmOffGate;
    }
    if (session->persist != 0 && session->isPreview == 0) {
        out->duties |= quantapPipeModeHopDutyWriteLocalDACPrefs;
    }
    setHopProfile(session, out, session->wantOn);
    // Streaming On still waits to arm USB; a flag that is already on with the engine off never took that arm, so the multiplier yield mirrors the flag into the loop.
    const int engineMissing =
        session->wantOn != 0 && session->sessionOn != 0 && session->engineOn == 0;
    if (session->armSessionNow != 0 || engineMissing != 0) {
        out->duties |= quantapPipeModeHopDutyComputeMultiplier |
                       quantapPipeModeHopDutyRefreshTapEgressLead;
        if (session->wantOn != 0) {
            out->duties |= quantapPipeModeHopDutyAdoptLastStage;
        }
    }
    const char* enabledLine = quantap_pipe_mode_hop_log_enabled_line(session->wantOn);
    if (enabledLine != nullptr && enabledLine[0] != '\0') {
        copyCStr(out->enabledLog, enabledLine);
        out->duties |= quantapPipeModeHopDutyLogEnabled;
    }
    session->rebuild = session->isPreview == 0 ? 1 : 0;
    session->deferShrink = quantap_dsp_toggle_live_buffer_should_defer_shrink(
        session->streaming, session->wantOn == 0 ? 1 : 0, session->rebuild);
    const int rebuildsStreaming = (session->rebuild != 0 && session->streaming != 0) ? 1 : 0;
    session->deferClient =
        (session->wantOn == 0 || session->rebuild != 0 ||
         quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(rebuildsStreaming) != 0)
            ? 1
            : 0;
    out->deferClient = session->deferClient;
    out->deferShrink = session->deferShrink;
    out->willRebuild = session->rebuild;
    out->duties |= quantapPipeModeHopDutyPublishDelayVisual;
    if (session->wantOn == 0) {
        out->duties |= quantapPipeModeHopDutyPushSettings | quantapPipeModeHopDutySpawnOffPlan;
        return;
    }
    if (session->rebuild == 0) {
        out->duties |= quantapPipeModeHopDutyPushSettings |
                       quantapPipeModeHopDutyApplyChain |
                       quantapPipeModeHopDutyApplyVolume;
        if (session->deferShrink == 0) {
            out->duties |= quantapPipeModeHopDutyApplyBuffer;
        }
        setHopPipeMode(session, out, quantapPipeModeMixTimesLReady);
        (void)quantap_pipe_mode_hop_log_ready_format(
            session->reason, out->readyLog, static_cast<int32_t>(sizeof(out->readyLog)));
        return;
    }
    if (session->streaming == 0) {
        out->duties |= quantapPipeModeHopDutyPushSettings |
                       quantapPipeModeHopDutyApplyChain |
                       quantapPipeModeHopDutyApplyVolume;
        if (session->deferShrink == 0) {
            out->duties |= quantapPipeModeHopDutyApplyBuffer;
        }
    }
    out->duties |= quantapPipeModeHopDutySpawnOnPlan;
}

void quantap_pipe_mode_hop_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapPipeModeHopSession session = {};
    quantap_host_sample(ctx, quantapHostSamplePipeModeHop, &session);
    QuantapPipeModeHopEffect effect = {};
    quantap_pipe_mode_hop_collect_effect(&session, &effect);
    emitHopLog(ctx, effect.transitionLog);
    if ((effect.duties & quantapPipeModeHopDutyClearHold) != 0) {
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    }
    if ((effect.duties & quantapPipeModeHopDutyWriteLocalDACPrefs) != 0) {
        quantap_host_prefs_write_int(ctx, "isUpsamplingEnabled", effect.wantOn);
    }
    if (effect.duties != quantapPipeModeHopDutyNone) {
        if (quantap_pipe_mode_plan_apply_bound_hop(&effect) == 0) {
            quantap_pipe_mode_hop_bind_effect(&effect);
            quantap_host_perform(ctx, quantapPipeModeHopHostApplyEffect);
            quantap_pipe_mode_hop_bind_effect(nullptr);
        }
    }
    emitHopLog(ctx, effect.readyLog);
}
