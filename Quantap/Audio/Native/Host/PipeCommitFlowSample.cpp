#include "PipeCommitSession.h"
#include "AudioDeadlinePolicy.h"
#include "HostPipeSamplePolicyBridge.h"
#include "DACClockIntent.h"
#include "GridSessionBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "EgressRateBridge.h"
#include "MixPlaybackBridge.h"
#include "PackedPipeRebuildSession.h"
#include "PCMRingBridge.h"
#include "PipeModeBridge.h"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "SourceToSink.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeDSPChromeBridge.h"
#include "HostPostLockInternal.hpp"
#include "MusicPostLockBridge.h"
#include "UnfairLock.hpp"
#include <cassert>

extern "C" {

void quantap_pipe_commit_sample_host_fill(
    QuantapPipeCommitSession* session,
    const QuantapPipeCommitSwiftSampleIn* in) {
    if (session == nullptr || in == nullptr) {
        return;
    }
    session->packHz = in->packHz;
    session->stampedLogHz = in->stampedLogHz;
    session->intendedFinalEgressHz = in->intendedFinalEgressHz;
    session->sampleIsStreaming = in->isStreaming;
    session->sampleSessionDSPOn = in->sessionDSPOn;
    session->sampleUpsampling = in->upsampling;
    session->sampleDeferColdStartUSB = in->deferColdStartUSB;
    session->samplePipeMatchesOutput = in->pipeMatchesOutput;
    session->sampleDACEngaged = quantap_host_pipe_dac_engaged_from_flags(
        in->dacLive, in->dacExclusive, in->monitorLive);
    session->sampleClockMatchesPlayRate = in->clockMatchesPlayRate;
    session->sampleClientMatchesPlayRate = in->clientMatchesPlayRate;
    session->sampleCurrentGeneration = in->currentGeneration;
    session->sampleUpsampleMultiplier = in->upsampleMultiplier;
    session->sampleResolvedLiveL = in->resolvedLiveL;
    session->sampleDesignMultiplier = in->designMultiplier;
    session->deferSupplementalHz = quantap_pipe_commit_defer_supplemental_final_hz(
        in->pipeHz,
        in->intendedFinalEgressHz,
        in->upsampleMultiplier,
        in->resolvedLiveL,
        in->designMultiplier);
}

void quantap_pipe_commit_sample_host_apply(
    QuantapPipeCommitSession* session,
    const QuantapPipeCommitSampleHostIn* in) {
    if (session == nullptr || in == nullptr) {
        return;
    }
    QuantapPipeCommitSamplePolicyIn policyIn{};
    policyIn.isStreaming = in->isStreaming;
    policyIn.sessionDSPOn = in->sessionDSPOn;
    policyIn.upsampling = in->upsampling;
    policyIn.deferColdStartUSB = in->deferColdStartUSB;
    policyIn.pipeHz = session->mixHz;
    policyIn.minRate = quantap_pcm_min_rate();
    policyIn.pipeMatchesOutput = in->pipeMatchesOutput;
    policyIn.dacEngaged = in->dacEngaged;
    policyIn.clockMatchesPlayRate = in->clockMatchesPlayRate;
    policyIn.clientMatchesPlayRate = in->clientMatchesPlayRate;
    QuantapPipeCommitSamplePolicyOut policyOut{};
    quantap_pipe_commit_sample_policy_fill(&policyIn, &policyOut);
    session->sessionDSPOn = in->sessionDSPOn;
    session->upsampling = in->upsampling;
    session->currentGeneration = in->currentGeneration;
    session->deferUSB = in->deferColdStartUSB;
    session->streaming = in->isStreaming;
    session->pipeHzOk = policyOut.pipeHzOk;
    session->needsRebuild = policyOut.needsRebuild;
}

void quantap_pipe_commit_resolve_apply(QuantapPipeCommitSession* session) {
    if (session == nullptr) {
        return;
    }
    session->pipeHzOk = session->mixHz >= quantap_pcm_min_rate() ? 1 : 0;
}

double quantap_pipe_commit_defer_supplemental_final_hz(
    double pipeHz,
    double notedFinalHz,
    int32_t upsampleMultiplier,
    int32_t resolvedLiveL,
    int32_t designMultiplier) {
    const double minRate = quantap_pcm_min_rate();
    if (notedFinalHz >= minRate || pipeHz < minRate) {
        return 0;
    }
    if (resolvedLiveL == 1) {
        return quantap_sanitized_rate(pipeHz, minRate);
    }
    int L = upsampleMultiplier > 1 ? upsampleMultiplier : 1;
    if (L < 2) {
        if (resolvedLiveL >= 2) {
            L = resolvedLiveL;
        } else {
            L = designMultiplier > 1 ? designMultiplier : 1;
        }
    }
    if (L <= 1) {
        return 0;
    }
    return quantap_sanitized_rate(pipeHz * static_cast<double>(L), minRate);
}

} // extern "C"

namespace {

struct PipeCommitArmPending {
    quantap::support::UnfairLock mu;
    int32_t kind = 0;
    double mixHz = 0.0;
    uint64_t jobGeneration = 0;
    int32_t armed = 0;
};

PipeCommitArmPending gPipeCommitArm;

void takePipeCommitArm(QuantapPipeCommitSession* session) {
    quantap::support::UnfairLockGuard lock(gPipeCommitArm.mu);
    if (gPipeCommitArm.armed == 0) return;
    gPipeCommitArm.armed = 0;
    session->kind = gPipeCommitArm.kind;
    session->mixHz = gPipeCommitArm.mixHz;
    session->initialMixHz = gPipeCommitArm.mixHz;
    session->jobGeneration = gPipeCommitArm.jobGeneration;
}

void noteFinalEgressHz(void* hostSession, double hz) {
    double next = 0.0;
    if (hostSession != nullptr && quantap_dac_clock_intent_note(hostSession, hz, &next) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "DACIOPhase finalEgress=%.0f", next);
    }
}

void debugAssertReadyQuad() {
#ifndef NDEBUG
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0 || path.packRing == nullptr) return;
    if (quantap_grid_session_holds_pipe_ready_usb(path.sessionHuntPhase, path.isStreaming) != 0 ||
        quantap_local_dac_hold_is_holding(quantap_session_orch_hold_cause()) != 0) {
        return;
    }
    QuantapSourceToSinkDACChrome chrome{};
    if (quantap_source_to_sink_copy_dac_chrome(&chrome) == 0 ||
        chrome.live == 0 ||
        quantap_pipe_mode_should_assert_ready_quad(chrome.physicalHz, chrome.clientHz) == 0) {
        return;
    }
    const double pack = quantap_pcm_ring_load_format(path.packRing).sampleRate;
    if (quantap_pipe_mode_all_match(pack, pack, chrome.physicalHz, chrome.clientHz) == 0 &&
        quantap_pipe_mode_is_dsp_rate_hop(pack, pack, chrome.physicalHz, chrome.clientHz) == 0) {
        assert(false && "PipeModeEgress.allMatch ready-quad mismatch");
    }
#endif
}

} // namespace

static int applyPackedPipe(const QuantapPipeCommitSession& session) {
    if (session.pipeBits != 16 && session.pipeBits != 24 && session.pipeBits != 32) {
        return 1;
    }
    const int channels = session.pipeChannels > 0 ? session.pipeChannels : 2;
    const int width = session.pipeBits / 8;
    return quantap_packed_pipe_apply(
        session.mixHz, session.pipeBits, channels, width * channels, session.pipeBits);
}

void quantap_pipe_commit_arm(int32_t kind, double mixHz, uint64_t jobGeneration) {
    quantap::support::UnfairLockGuard lock(gPipeCommitArm.mu);
    gPipeCommitArm.kind = kind;
    gPipeCommitArm.mixHz = mixHz;
    gPipeCommitArm.jobGeneration = jobGeneration;
    gPipeCommitArm.armed = 1;
}

namespace {

int mayCommitOn(const QuantapPipeCommitSession& session) {
    return quantap_dsp_pipe_may_commit_on(
        session.jobGeneration, session.currentGeneration, session.sessionDSPOn);
}

void samplePipeCommit(void* ctx, QuantapPipeCommitSession* session) {
    session->phase = 1;
    session->op = quantapPipeCommitHostSample;
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostSample, session);
}

void requestPipeCommitEgress(void* ctx, QuantapPipeCommitSession* session) {
    session->phase = 1;
    session->op = quantapPipeCommitHostRequestEgress;
    quantap_host_sample(ctx, quantapHostSamplePipeCommit, session);
    QuantapSessionExecutionPlayBindings path{};
    const int have = quantap_play_path_copy(&path);
    double hz = session->mixHz;
    int bits = session->pipeBits;
    int channels = session->pipeChannels > 0 ? session->pipeChannels : 2;
    if (have != 0 && path.packRing != nullptr) {
        const QuantapPCMRingFormat pack = quantap_pcm_ring_load_format(path.packRing);
        if (pack.sampleRate >= quantap_pcm_min_rate()) {
            hz = pack.sampleRate;
            bits = pack.bitDepth;
            channels = pack.channels;
        }
    }
    const int reason = session->kind == quantapPipeCommitKindOn
                           ? quantapEgressReasonPipeReadyOn
                           : quantapEgressReasonPipeReadyOff;
    quantap_egress_run(ctx, reason, hz, bits, channels, 0);
    quantap_host_sample(ctx, quantapHostSamplePipeCommit, session);
}

void assertAndLogPipeCommit(void* ctx, QuantapPipeCommitSession* session, int32_t logKind) {
    session->phase = 1;
    session->logKind = logKind;
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostAssert, session);
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostLog, session);
}

void finishPipeCommit(void* ctx, QuantapPipeCommitSession* session) {
    session->phase = 1;
    session->op = quantapPipeCommitHostDone;
    quantap_host_sample(ctx, quantapHostSamplePipeCommit, session);
}

bool applyPackedPipeOrAbort(const QuantapPipeCommitSession& session) {
    if (applyPackedPipe(session) == 0) {
        QuantapSessionExecutionPlayBindings path{};
        if (quantap_play_path_copy(&path) != 0) {
            return false;
        }
    }
    return true;
}

void runPipeCommitOff(void* ctx, QuantapPipeCommitSession* session) {
    if (quantap_host_session_bound(ctx) != 0 && session->mixHz >= quantap_pcm_min_rate()) {
        if (!applyPackedPipeOrAbort(*session)) {
            return;
        }
    } else {
        quantap_host_perform(ctx, quantapPipeCommitHostCommitPacked);
    }
    samplePipeCommit(ctx, session);
    if (session->upsampling != 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostAdoptMix, session);
    samplePipeCommit(ctx, session);
    if (session->upsampling != 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    samplePipeCommit(ctx, session);
    if (session->deferUSB != 0) {
        session->logKind = quantapPipeCommitLogDefer;
        quantap_pipe_commit_perform(ctx, quantapPipeCommitHostNoteDefer, session);
        finishPipeCommit(ctx, session);
        return;
    }
    session->reenterKind = quantapPipeCommitReenterOff;
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostReenter, session);
    if (session->gateOpen == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    requestPipeCommitEgress(ctx, session);
    samplePipeCommit(ctx, session);
    if (session->upsampling != 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    assertAndLogPipeCommit(ctx, session, quantapPipeCommitLogOff);
    finishPipeCommit(ctx, session);
}

void runPipeCommitOn(void* ctx, QuantapPipeCommitSession* session) {
    samplePipeCommit(ctx, session);
    if (mayCommitOn(*session) == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    quantap_host_reconfigure_or_perform(ctx, quantapPipeCommitHostReconfigure);
    samplePipeCommit(ctx, session);
    if (mayCommitOn(*session) == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostResolve, session);
    if (session->pipeHzOk == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostPublish, session);
    if (quantap_host_session_bound(ctx) != 0 && session->mixHz >= quantap_pcm_min_rate()) {
        if (!applyPackedPipeOrAbort(*session)) {
            return;
        }
    }
    samplePipeCommit(ctx, session);
    if (mayCommitOn(*session) == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    session->reenterKind = quantapPipeCommitReenterOn;
    quantap_pipe_commit_perform(ctx, quantapPipeCommitHostReenter, session);
    if (session->gateOpen == 0) {
        finishPipeCommit(ctx, session);
        return;
    }
    samplePipeCommit(ctx, session);
    if (session->streaming != 0 && session->needsRebuild != 0) {
        quantap_run_rebuild_downstream(ctx);
        samplePipeCommit(ctx, session);
        if (mayCommitOn(*session) == 0) {
            finishPipeCommit(ctx, session);
            return;
        }
        requestPipeCommitEgress(ctx, session);
        assertAndLogPipeCommit(ctx, session, quantapPipeCommitLogOnRebuild);
        finishPipeCommit(ctx, session);
        return;
    }
    requestPipeCommitEgress(ctx, session);
    assertAndLogPipeCommit(ctx, session, quantapPipeCommitLogOnEgress);
    finishPipeCommit(ctx, session);
}

} // namespace

void quantap_pipe_commit_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapPipeCommitSession session = {};
    takePipeCommitArm(&session);
    quantap_host_sample(ctx, quantapHostSamplePipeCommit, &session);
    if (session.kind == quantapPipeCommitKindOn) {
        runPipeCommitOn(ctx, &session);
    } else {
        runPipeCommitOff(ctx, &session);
    }
}

namespace {

void logMixLine(void* ctx, const char* line) {
    if (line == nullptr || line[0] == '\0') {
        return;
    }
    hostPostLockLog(ctx, line);
}

void performLog(void* ctx, const QuantapPipeCommitSession* session) {
    if (session == nullptr) return;
    const double stampedHz =
        session->logKind == quantapPipeCommitLogOnRebuild ? session->mixHz : session->stampedLogHz;
    char buf[160];
    if (quantap_pipe_commit_log_format(
            session->logKind, stampedHz, session->packHz, session->jobGeneration, buf, 160) == 0) {
        return;
    }
    logMixLine(ctx, buf);
}

void performDeferLog(void* ctx, const QuantapPipeCommitSession* session) {
    if (session == nullptr) return;
    char buf[192];
    if (quantap_pipe_commit_defer_usb_log_format(
            quantap_pipe_commit_defer_usb_log_line(),
            static_cast<int32_t>(session->mixHz),
            session->jobGeneration,
            buf,
            192) == 0) {
        return;
    }
    logMixLine(ctx, buf);
}

QuantapPipeCommitSampleHostIn sampleInFromSession(const QuantapPipeCommitSession* session) {
    QuantapPipeCommitSampleHostIn in{};
    if (session == nullptr) {
        return in;
    }
    in.isStreaming = session->sampleIsStreaming;
    in.sessionDSPOn = session->sampleSessionDSPOn;
    in.upsampling = session->sampleUpsampling;
    in.deferColdStartUSB = session->sampleDeferColdStartUSB;
    in.pipeMatchesOutput = session->samplePipeMatchesOutput;
    in.dacEngaged = session->sampleDACEngaged;
    in.clockMatchesPlayRate = session->sampleClockMatchesPlayRate;
    in.clientMatchesPlayRate = session->sampleClientMatchesPlayRate;
    in.currentGeneration = session->sampleCurrentGeneration;
    in.packHz = session->packHz;
    in.stampedLogHz = session->stampedLogHz;
    in.intendedFinalEgressHz = session->intendedFinalEgressHz;
    in.upsampleMultiplier = session->sampleUpsampleMultiplier;
    in.resolvedLiveL = session->sampleResolvedLiveL;
    in.designMultiplier = session->sampleDesignMultiplier;
    return in;
}

} // namespace

extern "C" void quantap_pipe_commit_perform(
    void* ctx, int32_t op, QuantapPipeCommitSession* session) {
    const int32_t family = quantap_host_pipe_perform_family(op);
    if (family != kHostPipePerformFamilyPipeCommit) {
        quantap_host_perform(ctx, op);
        return;
    }
    switch (op) {
    case quantapPipeCommitHostSample:
        if (session != nullptr) {
            if (ctx != nullptr) {
                quantap_host_sample(ctx, quantapHostSamplePipeCommit, session);
            }
            const QuantapPipeCommitSampleHostIn in = sampleInFromSession(session);
            quantap_pipe_commit_sample_host_apply(session, &in);
        }
        break;
    case quantapPipeCommitHostResolve:
        if (session != nullptr) {
            quantap_pipe_commit_resolve_apply(session);
        }
        break;
    case quantapPipeCommitHostLog:
        performLog(ctx, session);
        break;
    case quantapPipeCommitHostNoteDefer:
        performDeferLog(ctx, session);
        if (quantap_host_session_bound(ctx) != 0 && session != nullptr) {
            QuantapSessionExecutionPlayBindings path{};
            void* hostSession = quantap_play_path_copy(&path) != 0 ? path.hostSession : nullptr;
            noteFinalEgressHz(hostSession, session->intendedFinalEgressHz);
            if (session->deferSupplementalHz >= quantap_pcm_min_rate()) {
                noteFinalEgressHz(hostSession, session->deferSupplementalHz);
            }
            break;
        }
        quantap_host_perform(ctx, op);
        break;
    case quantapPipeCommitHostReenter:
        if (quantap_host_session_bound(ctx) != 0 && session != nullptr) {
            QuantapSessionExecutionPlayBindings path{};
            const int32_t huntPhase =
                quantap_play_path_copy(&path) != 0 ? path.sessionHuntPhase : 0;
            const char* label = quantap_pipe_commit_reenter_gate_label(session->reenterKind);
            session->gateOpen = quantap_grid_session_may_program_pipe_ready_usb_now();
            if (session->gateOpen == 0 && label[0] != '\0') {
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                        "%s held after await — rate unproven phase=%d streaming=%d",
                                        label, huntPhase, session->streaming);
            }
            break;
        }
        quantap_host_perform(ctx, op);
        break;
    case quantapPipeCommitHostAssert:
        if (quantap_host_session_bound(ctx) != 0) {
            debugAssertReadyQuad();
            break;
        }
        quantap_host_perform(ctx, op);
        break;
    case quantapPipeCommitHostAdoptMix:
    case quantapPipeCommitHostPublish:
        if (quantap_host_session_bound(ctx) != 0 && session != nullptr) {
            QuantapHostEffect effect{};
            effect.duties = op == quantapPipeCommitHostAdoptMix
                                ? quantapPipeCommitDutyAdoptMix
                                : quantapPipeCommitDutyPublishFormat;
            effect.mixHz =
                session->initialMixHz != 0.0 ? session->initialMixHz : session->mixHz;
            quantap_host_perform_effect(ctx, quantapPipeCommitHostApplyEffect, &effect);
            break;
        }
        quantap_host_perform(ctx, op);
        break;
    default:
        if (quantap_host_pipe_perform_action_is_swift_no_op(op) != 0) {
            return;
        }
        quantap_host_perform(ctx, op);
        break;
    }
}
