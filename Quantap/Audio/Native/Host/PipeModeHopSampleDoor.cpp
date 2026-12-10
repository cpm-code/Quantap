#include "PipeModeHopSession.h"
#include "FixedText.hpp"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeDSPChromeDoor.h"
#include "HostPipeSamplePolicyDoor.h"
#include "HostSessionFlow.hpp"
#include "PipeModeDoor.h"
#include <array>
#include <atomic>
#include <cstring>
#include "HostPostLockInternal.hpp"
#include "DACAUHALDoor.h"
#include "MixPlaybackDoor.h"
#include "MusicPostLockDoor.h"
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

struct HopDutyRow {
    int32_t op;
    uint32_t duty;
};

constexpr auto kHopDutyRows = std::to_array<HopDutyRow>({
    {quantapPipeModeHopHostClearAutoOff, quantapPipeModeHopDutyClearAutoOff},
    {quantapPipeModeHopHostClearHold, quantapPipeModeHopDutyClearHold},
    {quantapPipeModeHopHostSetSessionEnabled, quantapPipeModeHopDutySetSessionEnabled},
    {quantapPipeModeHopHostBumpOnGen, quantapPipeModeHopDutyBumpOnGen},
    {quantapPipeModeHopHostClearUserChoseOff, quantapPipeModeHopDutyClearUserChoseOff},
    {quantapPipeModeHopHostAllowOversampled, quantapPipeModeHopDutyAllowOversampled},
    {quantapPipeModeHopHostSetUserChoseOff, quantapPipeModeHopDutySetUserChoseOff},
    {quantapPipeModeHopHostClearDSPAB, quantapPipeModeHopDutyClearDSPAB},
    {quantapPipeModeHopHostSetMultiplierOne, quantapPipeModeHopDutySetMultiplierOne},
    {quantapPipeModeHopHostBumpOffGen, quantapPipeModeHopDutyBumpOffGen},
    {quantapPipeModeHopHostArmOffGate, quantapPipeModeHopDutyArmOffGate},
    {quantapPipeModeHopHostWritePrefs, quantapPipeModeHopDutyWriteLocalDACPrefs},
    {quantapPipeModeHopHostComputeMultiplier, quantapPipeModeHopDutyComputeMultiplier},
    {quantapPipeModeHopHostRefreshTapEgressLead, quantapPipeModeHopDutyRefreshTapEgressLead},
    {quantapPipeModeHopHostAdoptLastStage, quantapPipeModeHopDutyAdoptLastStage},
    {quantapPipeModeHopHostPushSettings, quantapPipeModeHopDutyPushSettings},
    {quantapPipeModeHopHostApplyChain, quantapPipeModeHopDutyApplyChain},
    {quantapPipeModeHopHostApplyVolume, quantapPipeModeHopDutyApplyVolume},
    {quantapPipeModeHopHostApplyBuffer, quantapPipeModeHopDutyApplyBuffer},
});

std::atomic<const QuantapPipeModeHopEffect*> gBoundHopEffect{nullptr};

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
    if (session->phase == 0) {
        (void)quantap_pipe_mode_hop_session_step(session);
    }
    out->wantOn = session->wantOn;
    for (int guard = 0; guard < 48; ++guard) {
        const int32_t op = quantap_pipe_mode_hop_session_step(session);
        if (op == quantapPipeModeHopHostDone) {
            break;
        }
        bool matchedDuty = false;
        for (const HopDutyRow& row : kHopDutyRows) {
            if (row.op == op) {
                out->duties |= row.duty;
                matchedDuty = true;
                break;
            }
        }
        if (matchedDuty) {
            continue;
        }
        switch (op) {
        case quantapPipeModeHopHostSetPipeMode:
            out->pipeMode = session->pipeMode;
            out->duties |= quantapPipeModeHopDutySetPipeMode;
            break;
        case quantapPipeModeHopHostLogTransition:
            (void)quantap_pipe_mode_hop_log_transition_format(
                pipeModeName(session->pipeMode),
                wantRaw(session->wantOn),
                session->reason,
                out->transitionLog,
                static_cast<int32_t>(sizeof(out->transitionLog)));
            break;
        case quantapPipeModeHopHostUpdateProfile:
            out->profileOn = session->profileOn;
            out->duties |= quantapPipeModeHopDutyUpdateProfile;
            break;
        case quantapPipeModeHopHostLogBlock: {
            const char* line = quantap_dsp_enable_block_reason_line(session->blockCode);
            if (line != nullptr && line[0] != '\0') {
                copyCStr(out->blockLog, line);
                out->duties |= quantapPipeModeHopDutyLogBlock;
            }
            break;
        }
        case quantapPipeModeHopHostLogEnabled: {
            const char* line = quantap_pipe_mode_hop_log_enabled_line(session->wantOn);
            if (line != nullptr && line[0] != '\0') {
                copyCStr(out->enabledLog, line);
                out->duties |= quantapPipeModeHopDutyLogEnabled;
            }
            break;
        }
        case quantapPipeModeHopHostPublishDelayVisual:
            out->deferClient = session->deferClient;
            out->deferShrink = session->deferShrink;
            out->willRebuild = session->rebuild;
            out->duties |= quantapPipeModeHopDutyPublishDelayVisual;
            break;
        case quantapPipeModeHopHostLogReady:
            (void)quantap_pipe_mode_hop_log_ready_format(
                session->reason,
                out->readyLog,
                static_cast<int32_t>(sizeof(out->readyLog)));
            break;
        case quantapPipeModeHopHostSpawnOnPlan:
            out->deferShrink = session->deferShrink;
            out->willRebuild = session->rebuild;
            out->duties |= quantapPipeModeHopDutySpawnOnPlan;
            break;
        case quantapPipeModeHopHostSpawnOffPlan:
            out->deferShrink = session->deferShrink;
            out->willRebuild = session->rebuild;
            out->duties |= quantapPipeModeHopDutySpawnOffPlan;
            break;
        default:
            break;
        }
    }
}

namespace {

enum {
    kEntry = 0,
    kAfterSample = 1,
    kAfterBlockedProfile = 2,
    kAfterLogBlock = 3,
    kAfterAlreadyOff = 4,
    kAfterClearAutoOff = 5,
    kAfterSetTransition = 6,
    kAfterLogTransition = 7,
    kAfterClearHold = 8,
    kAfterSetEnabled = 9,
    kAfterBumpOn = 10,
    kAfterClearUserChoseOff = 11,
    kAfterAllowOversampled = 12,
    kAfterOffChose = 13,
    kAfterClearAB = 14,
    kAfterSetMultiplierOne = 15,
    kAfterBumpOff = 16,
    kAfterArmOffGate = 17,
    kAfterWritePrefs = 18,
    kAfterProfile = 19,
    kAfterComputeMultiplier = 20,
    kAfterRefresh = 21,
    kAfterAdopt = 22,
    kAfterLogEnabled = 23,
    kAfterVisual = 24,
    kAfterPreviewPush = 25,
    kAfterPreviewChain = 26,
    kAfterPreviewVolume = 27,
    kAfterPreviewBuffer = 28,
    kAfterSetReady = 29,
    kAfterLogReady = 30,
    kAfterMonitorPush = 31,
    kAfterMonitorChain = 32,
    kAfterMonitorVolume = 33,
    kAfterMonitorBuffer = 34,
    kAfterOffPush = 35,
    kAfterSpawn = 36,
    kDone = 37
};

using quantap::hostSession::emit;

constexpr auto kEmitRows = std::to_array<quantap::hostSession::EmitRow>({
    {kEntry, quantapPipeModeHopHostSample, kAfterSample},
    {kAfterBlockedProfile, quantapPipeModeHopHostLogBlock, kAfterLogBlock},
    {kAfterSetTransition, quantapPipeModeHopHostLogTransition, kAfterLogTransition},
    {kAfterBumpOn, quantapPipeModeHopHostClearUserChoseOff, kAfterClearUserChoseOff},
    {kAfterOffChose, quantapPipeModeHopHostClearDSPAB, kAfterClearAB},
    {kAfterClearAB, quantapPipeModeHopHostSetMultiplierOne, kAfterSetMultiplierOne},
    {kAfterSetMultiplierOne, quantapPipeModeHopHostBumpOffGen, kAfterBumpOff},
    {kAfterBumpOff, quantapPipeModeHopHostArmOffGate, kAfterArmOffGate},
    {kAfterWritePrefs, quantapPipeModeHopHostUpdateProfile, kAfterProfile},
    {kAfterComputeMultiplier, quantapPipeModeHopHostRefreshTapEgressLead, kAfterRefresh},
    {kAfterPreviewPush, quantapPipeModeHopHostApplyChain, kAfterPreviewChain},
    {kAfterPreviewChain, quantapPipeModeHopHostApplyVolume, kAfterPreviewVolume},
    {kAfterSetReady, quantapPipeModeHopHostLogReady, kAfterLogReady},
    {kAfterMonitorPush, quantapPipeModeHopHostApplyChain, kAfterMonitorChain},
    {kAfterMonitorChain, quantapPipeModeHopHostApplyVolume, kAfterMonitorVolume},
    {kAfterMonitorBuffer, quantapPipeModeHopHostSpawnOnPlan, kAfterSpawn},
    {kAfterOffPush, quantapPipeModeHopHostSpawnOffPlan, kAfterSpawn},
});

int32_t finish(QuantapPipeModeHopSession* session) {
    return quantap::hostSession::finish(session, quantapPipeModeHopHostDone, kDone);
}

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

int32_t afterSample(QuantapPipeModeHopSession* session) {
    if (session->diagnosticPersist != 0) {
        return finish(session);
    }
    if (session->wantOn != 0 && session->blocked != 0) {
        session->profileOn = 1;
        return emit(
            session, quantapPipeModeHopHostUpdateProfile, kAfterBlockedProfile);
    }
    const int outOfStep = engineOutOfStep(session);
    if (outOfStep == 0 &&
        session->sessionOn == session->wantOn && session->pipeMode == readyState(session)) {
        if (session->persist != 0 && session->wantOn == 0) {
            return emit(
                session, quantapPipeModeHopHostSetUserChoseOff, kAfterAlreadyOff);
        }
        return finish(session);
    }
    const int turningOffWhileEngineOn = session->wantOn == 0 && session->engineOn != 0;
    if (turningOffWhileEngineOn == 0 &&
        quantap_pipe_mode_ignores_duplicate_click(
            session->wantOn, session->pipeMode) != 0 &&
        (session->wantOn != 0 || session->sessionOn == 0)) {
        return finish(session);
    }
    session->cancelPending = (session->wantOn == 0 && session->sessionOn == 0 && session->pipeMode == quantapPipeModeTransitioningOn)
                                 ? 1
                                 : 0;
    return emit(session, quantapPipeModeHopHostClearAutoOff, kAfterClearAutoOff);
}

int32_t afterOnFlags(QuantapPipeModeHopSession* session) {
    session->profileOn = session->wantOn;
    if (session->persist != 0 && session->isPreview == 0) {
        return emit(session, quantapPipeModeHopHostWritePrefs, kAfterWritePrefs);
    }
    return emit(session, quantapPipeModeHopHostUpdateProfile, kAfterProfile);
}

int32_t afterEnabled(QuantapPipeModeHopSession* session) {
    if (session->wantOn != 0) {
        return emit(session, quantapPipeModeHopHostBumpOnGen, kAfterBumpOn);
    }
    if (session->persist != 0) {
        return emit(
            session, quantapPipeModeHopHostSetUserChoseOff, kAfterOffChose);
    }
    return emit(session, quantapPipeModeHopHostClearDSPAB, kAfterClearAB);
}

int32_t afterHold(QuantapPipeModeHopSession* session) {
    session->armSessionNow = quantap_pipe_mode_arms_session_before_source_confirm(
        session->wantOn, session->streaming, session->isPreview);
    if (session->armSessionNow != 0) {
        return emit(
            session, quantapPipeModeHopHostSetSessionEnabled, kAfterSetEnabled);
    }
    return afterEnabled(session);
}

int32_t afterLogTransition(QuantapPipeModeHopSession* session) {
    if (session->sessionOn == session->wantOn && session->cancelPending == 0 &&
        engineOutOfStep(session) == 0) {
        return finish(session);
    }
    if (session->holdsReadyUSB == 0 && session->holdIsHolding != 0) {
        return emit(session, quantapPipeModeHopHostClearHold, kAfterClearHold);
    }
    return afterHold(session);
}

int32_t afterOnPrep(QuantapPipeModeHopSession* session) {
    if (session->armSessionNow != 0) {
        return emit(
            session, quantapPipeModeHopHostAllowOversampled, kAfterAllowOversampled);
    }
    return afterOnFlags(session);
}

int32_t afterArmConfigure(QuantapPipeModeHopSession* session) {
    return emit(session, quantapPipeModeHopHostLogEnabled, kAfterLogEnabled);
}

int32_t afterProfile(QuantapPipeModeHopSession* session) {
    // Streaming On still waits to arm USB; a flag that is already on with the engine off never took that arm, so the multiplier yield mirrors the flag into the loop.
    const int engineMissing = session->wantOn != 0 && session->sessionOn != 0 && session->engineOn == 0;
    if (session->armSessionNow != 0 || engineMissing != 0) {
        return emit(
            session, quantapPipeModeHopHostComputeMultiplier, kAfterComputeMultiplier);
    }
    return afterArmConfigure(session);
}

int32_t afterRefresh(QuantapPipeModeHopSession* session) {
    if (session->wantOn != 0) {
        return emit(
            session, quantapPipeModeHopHostAdoptLastStage, kAfterAdopt);
    }
    return afterArmConfigure(session);
}

int32_t afterVisual(QuantapPipeModeHopSession* session) {
    if (session->wantOn == 0) {
        return emit(session, quantapPipeModeHopHostPushSettings, kAfterOffPush);
    }
    if (session->rebuild == 0) {
        return emit(session, quantapPipeModeHopHostPushSettings, kAfterPreviewPush);
    }
    if (session->streaming == 0) {
        return emit(session, quantapPipeModeHopHostPushSettings, kAfterMonitorPush);
    }
    return emit(session, quantapPipeModeHopHostSpawnOnPlan, kAfterSpawn);
}

int32_t afterPreviewVolume(QuantapPipeModeHopSession* session) {
    if (session->deferShrink == 0) {
        return emit(
            session, quantapPipeModeHopHostApplyBuffer, kAfterPreviewBuffer);
    }
    session->pipeMode = quantapPipeModeMixTimesLReady;
    return emit(session, quantapPipeModeHopHostSetPipeMode, kAfterSetReady);
}

int32_t afterMonitorVolume(QuantapPipeModeHopSession* session) {
    if (session->deferShrink == 0) {
        return emit(
            session, quantapPipeModeHopHostApplyBuffer, kAfterMonitorBuffer);
    }
    return emit(session, quantapPipeModeHopHostSpawnOnPlan, kAfterSpawn);
}

int32_t fillDeferFacts(QuantapPipeModeHopSession* session) {
    session->rebuild = session->isPreview == 0 ? 1 : 0;
    session->deferShrink = quantap_dsp_toggle_live_buffer_should_defer_shrink(
        session->streaming,
        session->wantOn == 0 ? 1 : 0,
        session->rebuild);
    const int rebuildsStreaming = (session->rebuild != 0 && session->streaming != 0) ? 1 : 0;
    session->deferClient = (session->wantOn == 0 || session->rebuild != 0 || quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(rebuildsStreaming) != 0)
                               ? 1
                               : 0;
    return emit(
        session, quantapPipeModeHopHostPublishDelayVisual, kAfterVisual);
}

} // namespace

int32_t quantap_pipe_mode_hop_session_step(QuantapPipeModeHopSession* session) {
    if (session == nullptr) {
        return quantapPipeModeHopHostDone;
    }
    if (const int32_t rowOp = quantap::hostSession::tryEmitRow(session, kEmitRows, -1);
        rowOp != -1) {
        return rowOp;
    }
    switch (session->phase) {
    case kAfterSample:
        return afterSample(session);
    case kAfterLogBlock:
    case kAfterAlreadyOff:
        return finish(session);
    case kAfterClearAutoOff:
        session->pipeMode = session->wantOn != 0 ? quantapPipeModeTransitioningOn
                                                 : quantapPipeModeTransitioningOff;
        return emit(session, quantapPipeModeHopHostSetPipeMode, kAfterSetTransition);
    case kAfterLogTransition:
        return afterLogTransition(session);
    case kAfterClearHold:
        return afterHold(session);
    case kAfterSetEnabled:
        return afterEnabled(session);
    case kAfterClearUserChoseOff:
        return afterOnPrep(session);
    case kAfterAllowOversampled:
        return afterOnFlags(session);
    case kAfterArmOffGate:
        return afterOnFlags(session);
    case kAfterProfile:
        return afterProfile(session);
    case kAfterRefresh:
        return afterRefresh(session);
    case kAfterAdopt:
        return afterArmConfigure(session);
    case kAfterLogEnabled:
        return fillDeferFacts(session);
    case kAfterVisual:
        return afterVisual(session);
    case kAfterPreviewVolume:
        return afterPreviewVolume(session);
    case kAfterPreviewBuffer:
        session->pipeMode = quantapPipeModeMixTimesLReady;
        return emit(session, quantapPipeModeHopHostSetPipeMode, kAfterSetReady);
    case kAfterLogReady:
        return finish(session);
    case kAfterMonitorVolume:
        return afterMonitorVolume(session);
    case kAfterSpawn:
        return finish(session);
    default:
        return finish(session);
    }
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
