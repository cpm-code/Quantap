#include "HostCopyHelpers.hpp"
#include "HostPipeSamplePublishInternal.hpp"

#include "AudioDeadlinePolicy.h"
#include "MixPlaybackBridge.h"
#include "PipeCommitSession.h"
#include "PipeReadyHandoffSession.h"
#include "QuantapRTLog.h"

namespace {

using quantap::host::copyCapped;
using quantap::host::PublishedMultiplier;
using quantap::host::publishedSampleStore;

int formatMatches(
    double hz,
    int32_t bits,
    int32_t channels,
    int32_t isFloat,
    double wantHz,
    int32_t wantBits,
    int32_t wantChannels,
    int32_t wantIsFloat) {
    return bits == wantBits && channels == wantChannels && isFloat == wantIsFloat &&
                   quantap_hal_rate_matches(hz, wantHz) != 0
               ? 1
               : 0;
}

int outputPipeMatches(
    const QuantapHostPipePipeCommitFacts& facts,
    double hz,
    int32_t bits,
    int32_t channels,
    int32_t isFloat) {
    if (formatMatches(
            facts.formatHz,
            facts.formatBits,
            facts.formatChannels,
            facts.formatIsFloat,
            hz,
            bits,
            channels,
            isFloat) == 0) {
        return 0;
    }
    if (formatMatches(
            facts.httpHz, facts.httpBits, facts.httpChannels, facts.httpIsFloat, hz, bits, channels, isFloat) ==
        0) {
        return 0;
    }
    if (facts.hasDlna != 0 &&
        formatMatches(
            facts.dlnaHz, facts.dlnaBits, facts.dlnaChannels, facts.dlnaIsFloat, hz, bits, channels, isFloat) ==
            0) {
        return 0;
    }
    return 1;
}

} // namespace

int quantap_host_pipe_sample_from_published(void* ctx, int32_t kind, void* facts) {
    if (facts == nullptr) {
        return 0;
    }
    auto& samples = publishedSampleStore();
    switch (kind) {
    case quantapHostSampleDSPTapClockAdopt: {
        QuantapDSPTapClockAdoptSampleLiveIn in{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.tapClockLive == 0) {
                return 0;
            }
            in = samples.tapClock;
        }
        auto* session = static_cast<QuantapDSPTapClockAdoptSession*>(facts);
        in.op = session->op;
        in.inFlight = quantap_dsp_tap_clock_is_in_flight();
        if (in.cancelled == 0 && quantap_host_post_lock_cancel_get() != 0) {
            in.cancelled = 1;
        }
        QuantapDSPTapClockAdoptSampleHostOut scratch{};
        quantap_dsp_tap_clock_adopt_sample_host(&in, session, &scratch);
        return 1;
    }
    case quantapHostSamplePackedRebuild: {
        QuantapPackedPipeRebuildSampleBindIn bindIn{};
        char reason[quantapPackedPipeRebuildReasonCap]{};
        char label[quantapPackedPipeRebuildShortLabelCap]{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.packedLive == 0) {
                return 0;
            }
            bindIn = samples.packed;
            copyCapped(reason, quantapPackedPipeRebuildReasonCap, samples.packedReason);
            copyCapped(label, quantapPackedPipeRebuildShortLabelCap, samples.packedLabel);
        }
        bindIn.reason = reason;
        bindIn.targetShortLabel = label;
        auto* session = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        QuantapPackedPipeRebuildSampleBindOut bind{};
        quantap_packed_pipe_rebuild_sample_bind(&bindIn, session, &bind);
        return 1;
    }
    case quantapHostSamplePackedRebuildMixLive: {
        QuantapPackedPipeRebuildMixLiveSampleIn in{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.mixLive == 0) {
                return 0;
            }
            in = samples.mix;
        }
        auto* session = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        in.afterOffProgram = session->afterOffProgram;
        quantap_packed_pipe_rebuild_mix_live_sample_bind(&in, session);
        return 1;
    }
    case quantapHostSampleDownstreamPipe: {
        quantap::support::UnfairLockGuard lock(samples.mu);
        if (samples.downstreamLive == 0) {
            return 0;
        }
        *static_cast<QuantapDownstreamPipeFacts*>(facts) = samples.downstream;
        return 1;
    }
    case quantapHostSamplePipelineHTTP: {
        quantap::support::UnfairLockGuard lock(samples.mu);
        if (samples.httpLive == 0) {
            return 0;
        }
        *static_cast<QuantapPipelineHTTPFacts*>(facts) = samples.http;
        return 1;
    }
    case quantapHostSampleRestore: {
        quantap::support::UnfairLockGuard lock(samples.mu);
        if (samples.restoreLive == 0) {
            return 0;
        }
        *static_cast<QuantapRestoreFacts*>(facts) = samples.restore;
        return 1;
    }
    case quantapHostSampleDSPMultiplier: {
        PublishedMultiplier published{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.multiplier.live == 0) {
                return 0;
            }
            published = samples.multiplier;
        }
        auto* session = static_cast<QuantapDSPMultiplierSession*>(facts);
        double hz = published.musicHz;
        int bits = published.musicBits;
        int channels = published.musicChannels;
        int reconfigure = published.reconfigure;
        if (quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure) != 0) {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.multiplier.live != 0) {
                samples.multiplier.musicHz = hz;
                samples.multiplier.musicBits = bits;
                samples.multiplier.musicChannels = channels;
                samples.multiplier.reconfigure = reconfigure;
                samples.multiplier.apply.musicHz = hz;
            }
        }
        quantap_dsp_multiplier_sample_preamble(reconfigure, session);
        if (session->op == 0) {
            return 1;
        }
        QuantapDSPMultiplierApplySampleIn apply = published.apply;
        apply.musicHz = hz;
        apply.rates = published.rates;
        apply.modeRates = published.modeRates;
        apply.modeDepths = published.modeDepths;
        apply.bitDepths = published.bitDepths;
        apply.allowed = published.allowed;
        if (session->op == quantapDSPMultiplierHostSampleApply) {
            QuantapDSPMultiplierSampleEnableIn enable{};
            quantap_dsp_multiplier_sample_policy_fill(session->op, &enable, &apply, session);
            return 1;
        }
        quantap_dsp_multiplier_sample_policy_fill(session->op, &published.enable, nullptr, session);
        return 1;
    }
    case quantapHostSampleEgress: {
        auto* session = static_cast<QuantapEgressSession*>(facts);
        quantap::support::UnfairLockGuard lock(samples.mu);
        if (session->phase == 0 && session->wantHz == 0) {
            if (samples.egressLive == 0) {
                return 0;
            }
            *session = samples.egress;
        }
        samples.pipeCommitEgressPlayHz = session->playHz;
        return 1;
    }
    case quantapHostSamplePrepareMay: {
        QuantapHostPipePrepareMayFacts published{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.prepareMayLive == 0) {
                return 0;
            }
            published = samples.prepareMay;
        }
        auto* session = static_cast<QuantapDSPPrepareCommitSession*>(facts);
        QuantapDSPPrepareCommitSampleMayIn in{};
        in.kind = session->kind;
        in.jobGeneration = session->jobGeneration;
        in.currentGeneration = published.currentGeneration;
        in.sessionDSPOn = published.sessionDSPOn;
        in.mixHz = session->mixHz;
        in.offEpoch = session->offEpoch;
        quantap_dsp_prepare_commit_sample_may_fill(&in, session);
        return 1;
    }
    case quantapHostSamplePrepareAfter: {
        QuantapHostPipePrepareAfterFacts published{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.prepareAfterLive == 0) {
                return 0;
            }
            published = samples.prepareAfter;
        }
        auto* session = static_cast<QuantapDSPPrepareCommitSession*>(facts);
        session->sessionOn = published.sessionOn;
        const int on = session->kind == quantapDSPPrepareCommitKindOn ? 1 : 0;
        QuantapDSPPrepareCommitSampleAfterIn in{};
        in.kind = session->kind;
        in.sessionOn = published.sessionOn;
        in.isStreaming = published.isStreaming;
        in.gridPhase = published.gridPhase;
        in.targetHz = on != 0 ? published.onTargetHz : published.offTargetHz;
        in.minRate = published.minRate;
        in.pipeMatches = on != 0 ? published.onPipeMatches : 0;
        QuantapDSPPrepareCommitSampleAfterOut out{};
        quantap_dsp_prepare_commit_sample_after_bind(&in, session, &out);
        if (out.shouldLogHold != 0) {
            quantap_rt_log_notef_at(
                quantapLogAmountGeneral, quantapLogComponentHunt, "%s", out.holdLog);
        }
        return 1;
    }
    case quantapHostSampleMuteSwitch: {
        QuantapPipeMuteSwitchSession published{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.muteSwitchLive == 0) {
                return 0;
            }
            published = samples.muteSwitch;
        }
        auto* session = static_cast<QuantapPipeMuteSwitchSession*>(facts);
        session->dacEngaged = published.dacEngaged;
        session->isStreaming = published.isStreaming;
        session->digitallySilent = published.digitallySilent;
        session->fadeThenWipe = published.fadeThenWipe;
        session->fanout = published.fanout;
        session->packRing = published.packRing;
        session->httpRing = published.httpRing;
        session->rendererRing = published.rendererRing;
        return 1;
    }
    case quantapHostSamplePipeReadyHandoff: {
        QuantapHostPipeReadyFormatFacts published{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.readyFormatLive == 0) {
                return 0;
            }
            published = samples.readyFormat;
        }
        auto* session = static_cast<QuantapPipeReadyHandoffSession*>(facts);
        const int32_t firstFill = (session->phase == 0 && session->op == 0) ? 1 : 0;
        quantap_pipe_ready_handoff_sample_fill(ctx, session, firstFill);
        if (firstFill != 0) {
            session->targetHz = published.targetHz;
            session->targetBits = published.targetBits;
            session->targetChannels = published.targetChannels;
        }
        return 1;
    }
    case quantapHostSamplePrepareTail:
        return 1;
    case quantapHostSamplePipeCommit: {
        QuantapHostPipePipeCommitFacts published{};
        double egressPlayHz = 0;
        double stampedHz = 0;
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.pipeCommitLive == 0) {
                return 0;
            }
            published = samples.pipeCommit;
            egressPlayHz = samples.pipeCommitEgressPlayHz;
            stampedHz = samples.pipeCommitStampedHz;
        }
        auto* session = static_cast<QuantapPipeCommitSession*>(facts);
        if (session->phase == 0 && session->op == 0) {
            if (session->initialMixHz == 0) {
                session->initialMixHz = session->mixHz;
            }
            stampedHz = 0;
        }
        double pipeHz = published.onHz;
        int32_t pipeBits = published.onBits;
        int32_t pipeChannels = published.onChannels;
        int32_t pipeIsFloat = published.onIsFloat;
        if (session->kind != quantapPipeCommitKindOn) {
            const double mix = session->initialMixHz >= published.minRate
                                   ? quantap_sanitized_rate(session->initialMixHz, published.minRate)
                                   : published.mixHzForDSPOff;
            const QuantapDSPOffPipe off = quantap_dsp_off_mix_pipe(
                mix, published.formatBits, published.formatChannels, published.minRate, published.formatHz);
            pipeHz = off.sampleRate;
            pipeBits = off.bitDepth;
            pipeChannels = off.channels;
            pipeIsFloat = 0;
        }
        session->mixHz = pipeHz;
        session->pipeBits = pipeBits;
        session->pipeChannels = pipeChannels;
        session->nativeHz = published.nativeHz;
        session->nativeBits = published.nativeBits;
        session->nativeChannels = published.nativeChannels;
        if (session->op == quantapPipeCommitHostRequestEgress && egressPlayHz >= published.minRate) {
            stampedHz = egressPlayHz;
        }
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            samples.pipeCommitStampedHz = stampedHz;
        }
        QuantapPipeCommitSwiftSampleIn in{};
        in.isStreaming = published.isStreaming;
        in.sessionDSPOn = published.sessionDSPOn;
        in.upsampling = published.upsampling;
        in.deferColdStartUSB =
            session->op == quantapPipeCommitHostSample ? published.deferColdStartUSB : 0;
        in.pipeMatchesOutput = outputPipeMatches(published, pipeHz, pipeBits, pipeChannels, pipeIsFloat);
        in.dacLive = published.dacLive;
        in.dacExclusive = published.dacExclusive;
        in.monitorLive = published.monitorLive;
        in.clockMatchesPlayRate = quantap_hal_rate_matches(published.physicalHz, pipeHz);
        in.clientMatchesPlayRate = quantap_hal_rate_matches(published.clientHz, pipeHz);
        in.currentGeneration = published.currentGeneration;
        in.packHz = published.packHz;
        in.stampedLogHz = stampedHz;
        in.intendedFinalEgressHz = published.intendedFinalEgressHz;
        in.pipeHz = pipeHz;
        in.upsampleMultiplier = published.upsampleMultiplier;
        in.resolvedLiveL = published.resolvedLiveL;
        in.designMultiplier = published.designMultiplier;
        quantap_pipe_commit_sample_host_fill(session, &in);
        return 1;
    }
    case quantapHostSamplePipeModeHop: {
        QuantapPipeModeHopLiveSampleIn in{};
        char reason[96]{};
        {
            quantap::support::UnfairLockGuard lock(samples.mu);
            if (samples.hopLive == 0) {
                return 0;
            }
            in = samples.hop;
            copyCapped(reason, static_cast<int>(sizeof reason), samples.hopReason);
        }
        auto* session = static_cast<QuantapPipeModeHopSession*>(facts);
        quantap_pipe_mode_hop_live_sample_fill(&in, session);
        quantap_pipe_mode_hop_bind_reason(session, reason);
        return 1;
    }
    default:
        return 0;
    }
}
