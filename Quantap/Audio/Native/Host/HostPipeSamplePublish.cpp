#include "HostCopyHelpers.hpp"
#include "HostPipeCommitCallbacks.h"

#include "AudioDeadlinePolicy.h"
#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateBridge.h"
#include "MixPlaybackBridge.h"
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "PipeModeHopSession.h"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "QuantapRTLog.h"
#include "ReadyOutputSession.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationBridge.h"
#include "UnfairLock.hpp"

#include <pthread.h>
#include <cstring>
#include <vector>

namespace {

constexpr int kCap = 32;

struct PublishedMultiplier {
    int live = 0;
    int32_t reconfigure = 0;
    double musicHz = 0;
    int32_t musicBits = 0;
    int32_t musicChannels = 0;
    QuantapDSPMultiplierSampleEnableIn enable{};
    QuantapDSPMultiplierApplySampleIn apply{};
    double rates[kCap]{};
    double modeRates[kCap]{};
    int modeDepths[kCap]{};
    int bitDepths[kCap]{};
    int allowed[kCap]{};
};

struct PendingPerform {
    void* ctx = nullptr;
    int32_t action = 0;
    QuantapHostEffect effect{};
    int hasEffect = 0;
};

struct PublishedSampleStore {
    quantap::support::UnfairLock mu;
    int tapClockLive = 0;
    QuantapDSPTapClockAdoptSampleLiveIn tapClock{};
    int packedLive = 0;
    QuantapPackedPipeRebuildSampleBindIn packed{};
    char packedReason[quantapPackedPipeRebuildReasonCap]{};
    char packedLabel[quantapPackedPipeRebuildShortLabelCap]{};
    int mixLive = 0;
    QuantapPackedPipeRebuildMixLiveSampleIn mix{};
    int downstreamLive = 0;
    QuantapDownstreamPipeFacts downstream{};
    int httpLive = 0;
    QuantapPipelineHTTPFacts http{};
    int restoreLive = 0;
    QuantapRestoreFacts restore{};
    PublishedMultiplier multiplier{};
    int egressLive = 0;
    QuantapEgressSession egress{};
    int prepareMayLive = 0;
    QuantapHostPipePrepareMayFacts prepareMay{};
    int prepareAfterLive = 0;
    QuantapHostPipePrepareAfterFacts prepareAfter{};
    int muteSwitchLive = 0;
    QuantapPipeMuteSwitchSession muteSwitch{};
    int readyFormatLive = 0;
    QuantapHostPipeReadyFormatFacts readyFormat{};
    int pipeCommitLive = 0;
    QuantapHostPipePipeCommitFacts pipeCommit{};
    double pipeCommitEgressPlayHz = 0;
    double pipeCommitStampedHz = 0;
    int hopLive = 0;
    QuantapPipeModeHopLiveSampleIn hop{};
    char hopReason[96]{};
};

PublishedSampleStore gSamples;
quantap::support::UnfairLock gPendingMu;
std::vector<PendingPerform> gPending;

using quantap::host::copyCapped;

int copyInts(int* dst, const int* src, int32_t count) {
    return quantap::host::copyInts(dst, kCap, src, count);
}

int copyDoubles(double* dst, const double* src, int32_t count) {
    return quantap::host::copyDoubles(dst, kCap, src, count);
}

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

void quantap_host_pipe_publish_tap_clock(const QuantapDSPTapClockAdoptSampleLiveIn* in) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (in == nullptr) {
        gSamples.tapClockLive = 0;
        gSamples.tapClock = {};
        return;
    }
    gSamples.tapClock = *in;
    gSamples.tapClockLive = 1;
}

void quantap_host_pipe_publish_packed_rebuild(const QuantapPackedPipeRebuildSampleBindIn* in) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (in == nullptr) {
        gSamples.packedLive = 0;
        gSamples.packed = {};
        gSamples.packedReason[0] = '\0';
        gSamples.packedLabel[0] = '\0';
        return;
    }
    gSamples.packed = *in;
    copyCapped(gSamples.packedReason, quantapPackedPipeRebuildReasonCap, in->reason);
    copyCapped(gSamples.packedLabel, quantapPackedPipeRebuildShortLabelCap, in->targetShortLabel);
    gSamples.packed.reason = gSamples.packedReason;
    gSamples.packed.targetShortLabel = gSamples.packedLabel;
    gSamples.packedLive = 1;
}

void quantap_host_pipe_publish_rebuild_reason(const char* reason) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (gSamples.packedLive == 0) {
        return;
    }
    copyCapped(gSamples.packedReason, quantapPackedPipeRebuildReasonCap, reason);
    gSamples.packed.reason = gSamples.packedReason;
}

void quantap_host_pipe_publish_packed_mix_live(const QuantapPackedPipeRebuildMixLiveSampleIn* in) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (in == nullptr) {
        gSamples.mixLive = 0;
        gSamples.mix = {};
        return;
    }
    gSamples.mix = *in;
    gSamples.mixLive = 1;
}

void quantap_host_pipe_publish_downstream(const QuantapDownstreamPipeFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.downstreamLive = 0;
        gSamples.downstream = {};
        return;
    }
    gSamples.downstream = *facts;
    gSamples.downstreamLive = 1;
}

void quantap_host_pipe_publish_pipeline_http(const QuantapPipelineHTTPFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.httpLive = 0;
        gSamples.http = {};
        return;
    }
    gSamples.http = *facts;
    gSamples.httpLive = 1;
}

void quantap_host_pipe_publish_restore(const QuantapRestoreFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.restoreLive = 0;
        gSamples.restore = {};
        return;
    }
    gSamples.restore = *facts;
    gSamples.restoreLive = 1;
}

void quantap_host_pipe_publish_multiplier(
    int32_t reconfigure,
    double musicHz,
    int32_t musicBits,
    int32_t musicChannels,
    const QuantapDSPMultiplierSampleEnableIn* enableIn,
    const QuantapDSPMultiplierApplySampleIn* applyIn) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    gSamples.multiplier = {};
    if (enableIn == nullptr || applyIn == nullptr) {
        return;
    }
    gSamples.multiplier.live = 1;
    gSamples.multiplier.reconfigure = reconfigure;
    gSamples.multiplier.musicHz = musicHz;
    gSamples.multiplier.musicBits = musicBits;
    gSamples.multiplier.musicChannels = musicChannels;
    gSamples.multiplier.enable = *enableIn;
    gSamples.multiplier.apply = *applyIn;
    gSamples.multiplier.apply.rateCount = copyDoubles(gSamples.multiplier.rates, applyIn->rates, applyIn->rateCount);
    gSamples.multiplier.apply.rates = gSamples.multiplier.rates;
    gSamples.multiplier.apply.modeCount = copyDoubles(gSamples.multiplier.modeRates, applyIn->modeRates, applyIn->modeCount);
    gSamples.multiplier.apply.modeRates = gSamples.multiplier.modeRates;
    copyInts(gSamples.multiplier.modeDepths, applyIn->modeDepths, applyIn->modeCount);
    gSamples.multiplier.apply.modeDepths = gSamples.multiplier.modeDepths;
    gSamples.multiplier.apply.depthCount = copyInts(gSamples.multiplier.bitDepths, applyIn->bitDepths, applyIn->depthCount);
    gSamples.multiplier.apply.bitDepths = gSamples.multiplier.bitDepths;
    gSamples.multiplier.apply.allowedCount = copyInts(gSamples.multiplier.allowed, applyIn->allowed, applyIn->allowedCount);
    gSamples.multiplier.apply.allowed = gSamples.multiplier.allowed;
}

int quantap_host_pipe_copy_multiplier_music(
    double* hz,
    int32_t* bits,
    int32_t* channels,
    int32_t* reconfigure) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (gSamples.multiplier.live == 0) {
        return 0;
    }
    if (hz != nullptr) {
        *hz = gSamples.multiplier.musicHz;
    }
    if (bits != nullptr) {
        *bits = gSamples.multiplier.musicBits;
    }
    if (channels != nullptr) {
        *channels = gSamples.multiplier.musicChannels;
    }
    if (reconfigure != nullptr) {
        *reconfigure = gSamples.multiplier.reconfigure;
    }
    return 1;
}

void quantap_host_pipe_publish_egress(const QuantapEgressSession* session) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (session == nullptr) {
        gSamples.egressLive = 0;
        gSamples.egress = {};
        return;
    }
    gSamples.egress = *session;
    gSamples.egressLive = 1;
}

void quantap_host_pipe_publish_prepare_may(const QuantapHostPipePrepareMayFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.prepareMayLive = 0;
        gSamples.prepareMay = {};
        return;
    }
    gSamples.prepareMay = *facts;
    gSamples.prepareMayLive = 1;
}

void quantap_host_pipe_publish_prepare_after(const QuantapHostPipePrepareAfterFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.prepareAfterLive = 0;
        gSamples.prepareAfter = {};
        return;
    }
    gSamples.prepareAfter = *facts;
    gSamples.prepareAfterLive = 1;
}

void quantap_host_pipe_publish_mute_switch(const QuantapPipeMuteSwitchSession* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.muteSwitchLive = 0;
        gSamples.muteSwitch = {};
        return;
    }
    gSamples.muteSwitch = *facts;
    gSamples.muteSwitchLive = 1;
}

void quantap_host_pipe_publish_ready_format(const QuantapHostPipeReadyFormatFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.readyFormatLive = 0;
        gSamples.readyFormat = {};
        return;
    }
    gSamples.readyFormat = *facts;
    gSamples.readyFormatLive = 1;
}

void quantap_host_pipe_publish_pipe_commit(const QuantapHostPipePipeCommitFacts* facts) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (facts == nullptr) {
        gSamples.pipeCommitLive = 0;
        gSamples.pipeCommit = {};
        gSamples.pipeCommitEgressPlayHz = 0;
        gSamples.pipeCommitStampedHz = 0;
        return;
    }
    gSamples.pipeCommit = *facts;
    if (facts->egressPlayHz > 0.0) {
        gSamples.pipeCommitEgressPlayHz = facts->egressPlayHz;
    }
    gSamples.pipeCommitLive = 1;
}

void quantap_host_pipe_publish_pipe_mode_hop(
    const QuantapPipeModeHopLiveSampleIn* in,
    const char* reason) {
    quantap::support::UnfairLockGuard lock(gSamples.mu);
    if (in == nullptr) {
        gSamples.hopLive = 0;
        gSamples.hop = {};
        gSamples.hopReason[0] = '\0';
        return;
    }
    gSamples.hop = *in;
    copyCapped(gSamples.hopReason, static_cast<int>(sizeof gSamples.hopReason), reason);
    gSamples.hopLive = 1;
}

int quantap_host_pipe_sample_from_published(void* ctx, int32_t kind, void* facts) {
    if (facts == nullptr) {
        return 0;
    }
    switch (kind) {
    case quantapHostSampleDSPTapClockAdopt: {
        QuantapDSPTapClockAdoptSampleLiveIn in{};
        {
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.tapClockLive == 0) {
                return 0;
            }
            in = gSamples.tapClock;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.packedLive == 0) {
                return 0;
            }
            bindIn = gSamples.packed;
            copyCapped(reason, quantapPackedPipeRebuildReasonCap, gSamples.packedReason);
            copyCapped(label, quantapPackedPipeRebuildShortLabelCap, gSamples.packedLabel);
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.mixLive == 0) {
                return 0;
            }
            in = gSamples.mix;
        }
        auto* session = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        in.afterOffProgram = session->afterOffProgram;
        quantap_packed_pipe_rebuild_mix_live_sample_bind(&in, session);
        return 1;
    }
    case quantapHostSampleDownstreamPipe: {
        quantap::support::UnfairLockGuard lock(gSamples.mu);
        if (gSamples.downstreamLive == 0) {
            return 0;
        }
        *static_cast<QuantapDownstreamPipeFacts*>(facts) = gSamples.downstream;
        return 1;
    }
    case quantapHostSamplePipelineHTTP: {
        quantap::support::UnfairLockGuard lock(gSamples.mu);
        if (gSamples.httpLive == 0) {
            return 0;
        }
        *static_cast<QuantapPipelineHTTPFacts*>(facts) = gSamples.http;
        return 1;
    }
    case quantapHostSampleRestore: {
        quantap::support::UnfairLockGuard lock(gSamples.mu);
        if (gSamples.restoreLive == 0) {
            return 0;
        }
        *static_cast<QuantapRestoreFacts*>(facts) = gSamples.restore;
        return 1;
    }
    case quantapHostSampleDSPMultiplier: {
        PublishedMultiplier published{};
        {
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.multiplier.live == 0) {
                return 0;
            }
            published = gSamples.multiplier;
        }
        auto* session = static_cast<QuantapDSPMultiplierSession*>(facts);
        double hz = published.musicHz;
        int bits = published.musicBits;
        int channels = published.musicChannels;
        int reconfigure = published.reconfigure;
        if (quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure) != 0) {
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.multiplier.live != 0) {
                gSamples.multiplier.musicHz = hz;
                gSamples.multiplier.musicBits = bits;
                gSamples.multiplier.musicChannels = channels;
                gSamples.multiplier.reconfigure = reconfigure;
                gSamples.multiplier.apply.musicHz = hz;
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
        quantap::support::UnfairLockGuard lock(gSamples.mu);
        if (session->phase == 0 && session->wantHz == 0) {
            if (gSamples.egressLive == 0) {
                return 0;
            }
            *session = gSamples.egress;
        }
        gSamples.pipeCommitEgressPlayHz = session->playHz;
        return 1;
    }
    case quantapHostSamplePrepareMay: {
        QuantapHostPipePrepareMayFacts published{};
        {
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.prepareMayLive == 0) {
                return 0;
            }
            published = gSamples.prepareMay;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.prepareAfterLive == 0) {
                return 0;
            }
            published = gSamples.prepareAfter;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.muteSwitchLive == 0) {
                return 0;
            }
            published = gSamples.muteSwitch;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.readyFormatLive == 0) {
                return 0;
            }
            published = gSamples.readyFormat;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.pipeCommitLive == 0) {
                return 0;
            }
            published = gSamples.pipeCommit;
            egressPlayHz = gSamples.pipeCommitEgressPlayHz;
            stampedHz = gSamples.pipeCommitStampedHz;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            gSamples.pipeCommitStampedHz = stampedHz;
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
            quantap::support::UnfairLockGuard lock(gSamples.mu);
            if (gSamples.hopLive == 0) {
                return 0;
            }
            in = gSamples.hop;
            copyCapped(reason, static_cast<int>(sizeof reason), gSamples.hopReason);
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

int quantap_host_pipe_enqueue_perform_if_off_main(void* ctx, int32_t action);

int quantap_host_pipe_enqueue_perform_if_off_main(void* ctx, int32_t action) {
    if (pthread_main_np() != 0) {
        return 0;
    }
    PendingPerform item{};
    item.ctx = ctx;
    item.action = action;
    if (const QuantapHostEffect* bound = quantap_host_pipe_bound_effect(); bound != nullptr) {
        item.effect = *bound;
        item.hasEffect = 1;
    }
    {
        quantap::support::UnfairLockGuard lock(gPendingMu);
        gPending.push_back(item);
    }
    quantap_play_path_nudge_main();
    return 1;
}

namespace {

void applyPendingPerforms(std::vector<PendingPerform>& pending) {
    for (PendingPerform& item : pending) {
        if (item.hasEffect != 0) {
            quantap_host_perform_effect(item.ctx, item.action, &item.effect);
        } else {
            quantap_host_perform(item.ctx, item.action);
        }
    }
}

} // namespace

void quantap_host_pipe_drain_pending_performs(void) {
    if (pthread_main_np() == 0) {
        return;
    }
    std::vector<PendingPerform> pending;
    {
        quantap::support::UnfairLockGuard lock(gPendingMu);
        pending.swap(gPending);
    }
    if (pending.empty()) {
        return;
    }
    applyPendingPerforms(pending);
}
