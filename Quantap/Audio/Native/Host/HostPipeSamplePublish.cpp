#include "HostPipeCommitCallbacks.h"

#include "AudioDeadlinePolicy.h"
#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateDoor.h"
#include "MixPlaybackDoor.h"
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "QuantapRTLog.h"
#include "ReadyOutputSession.h"
#include "SessionOrchestrationDoor.h"
#include "UnfairLock.hpp"

#include <dispatch/dispatch.h>
#include <pthread.h>
#include <cstring>
#include <vector>

extern "C" void quantap_host_pipe_apply_pending_performs(void* raw);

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

quantap::support::UnfairLock gMu;
int gTapClockLive = 0;
QuantapDSPTapClockAdoptSampleLiveIn gTapClock{};
int gPackedLive = 0;
QuantapPackedPipeRebuildSampleBindIn gPacked{};
char gPackedReason[quantapPackedPipeRebuildReasonCap]{};
char gPackedLabel[quantapPackedPipeRebuildShortLabelCap]{};
int gMixLive = 0;
QuantapPackedPipeRebuildMixLiveSampleIn gMix{};
int gDownstreamLive = 0;
QuantapDownstreamPipeFacts gDownstream{};
int gHTTPLive = 0;
QuantapPipelineHTTPFacts gHTTP{};
int gRestoreLive = 0;
QuantapRestoreFacts gRestore{};
PublishedMultiplier gMultiplier{};
int gEgressLive = 0;
QuantapEgressSession gEgress{};
int gPrepareMayLive = 0;
QuantapHostPipePrepareMayFacts gPrepareMay{};
int gPrepareAfterLive = 0;
QuantapHostPipePrepareAfterFacts gPrepareAfter{};
int gMuteSwitchLive = 0;
QuantapPipeMuteSwitchSession gMuteSwitch{};
int gReadyFormatLive = 0;
QuantapHostPipeReadyFormatFacts gReadyFormat{};
int gPipeCommitLive = 0;
QuantapHostPipePipeCommitFacts gPipeCommit{};
double gPipeCommitStampedHz = 0;
thread_local int gFlowDepth = 0;
thread_local std::vector<PendingPerform> gPending;

void copyCapped(char* dst, int cap, const char* src) {
    if (dst == nullptr || cap <= 0) {
        return;
    }
    dst[0] = '\0';
    if (src == nullptr) {
        return;
    }
    std::strncpy(dst, src, static_cast<size_t>(cap - 1));
    dst[cap - 1] = '\0';
}

int copyInts(int* dst, const int* src, int32_t count) {
    if (count <= 0 || src == nullptr) {
        return 0;
    }
    const int n = count > kCap ? kCap : count;
    std::memcpy(dst, src, static_cast<size_t>(n) * sizeof(int));
    return n;
}

int copyDoubles(double* dst, const double* src, int32_t count) {
    if (count <= 0 || src == nullptr) {
        return 0;
    }
    const int n = count > kCap ? kCap : count;
    std::memcpy(dst, src, static_cast<size_t>(n) * sizeof(double));
    return n;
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
    quantap::support::UnfairLockGuard lock(gMu);
    if (in == nullptr) {
        gTapClockLive = 0;
        gTapClock = {};
        return;
    }
    gTapClock = *in;
    gTapClockLive = 1;
}

void quantap_host_pipe_publish_packed_rebuild(const QuantapPackedPipeRebuildSampleBindIn* in) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (in == nullptr) {
        gPackedLive = 0;
        gPacked = {};
        gPackedReason[0] = '\0';
        gPackedLabel[0] = '\0';
        return;
    }
    gPacked = *in;
    copyCapped(gPackedReason, quantapPackedPipeRebuildReasonCap, in->reason);
    copyCapped(gPackedLabel, quantapPackedPipeRebuildShortLabelCap, in->targetShortLabel);
    gPacked.reason = gPackedReason;
    gPacked.targetShortLabel = gPackedLabel;
    gPackedLive = 1;
}

void quantap_host_pipe_publish_packed_mix_live(const QuantapPackedPipeRebuildMixLiveSampleIn* in) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (in == nullptr) {
        gMixLive = 0;
        gMix = {};
        return;
    }
    gMix = *in;
    gMixLive = 1;
}

void quantap_host_pipe_publish_downstream(const QuantapDownstreamPipeFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gDownstreamLive = 0;
        gDownstream = {};
        return;
    }
    gDownstream = *facts;
    gDownstreamLive = 1;
}

void quantap_host_pipe_publish_pipeline_http(const QuantapPipelineHTTPFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gHTTPLive = 0;
        gHTTP = {};
        return;
    }
    gHTTP = *facts;
    gHTTPLive = 1;
}

void quantap_host_pipe_publish_restore(const QuantapRestoreFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gRestoreLive = 0;
        gRestore = {};
        return;
    }
    gRestore = *facts;
    gRestoreLive = 1;
}

void quantap_host_pipe_publish_multiplier(
    int32_t reconfigure,
    double musicHz,
    int32_t musicBits,
    int32_t musicChannels,
    const QuantapDSPMultiplierSampleEnableIn* enableIn,
    const QuantapDSPMultiplierApplySampleIn* applyIn) {
    quantap::support::UnfairLockGuard lock(gMu);
    gMultiplier = {};
    if (enableIn == nullptr || applyIn == nullptr) {
        return;
    }
    gMultiplier.live = 1;
    gMultiplier.reconfigure = reconfigure;
    gMultiplier.musicHz = musicHz;
    gMultiplier.musicBits = musicBits;
    gMultiplier.musicChannels = musicChannels;
    gMultiplier.enable = *enableIn;
    gMultiplier.apply = *applyIn;
    gMultiplier.apply.rateCount = copyDoubles(gMultiplier.rates, applyIn->rates, applyIn->rateCount);
    gMultiplier.apply.rates = gMultiplier.rates;
    gMultiplier.apply.modeCount = copyDoubles(gMultiplier.modeRates, applyIn->modeRates, applyIn->modeCount);
    gMultiplier.apply.modeRates = gMultiplier.modeRates;
    copyInts(gMultiplier.modeDepths, applyIn->modeDepths, applyIn->modeCount);
    gMultiplier.apply.modeDepths = gMultiplier.modeDepths;
    gMultiplier.apply.depthCount = copyInts(gMultiplier.bitDepths, applyIn->bitDepths, applyIn->depthCount);
    gMultiplier.apply.bitDepths = gMultiplier.bitDepths;
    gMultiplier.apply.allowedCount = copyInts(gMultiplier.allowed, applyIn->allowed, applyIn->allowedCount);
    gMultiplier.apply.allowed = gMultiplier.allowed;
}

int quantap_host_pipe_copy_multiplier_music(
    double* hz,
    int32_t* bits,
    int32_t* channels,
    int32_t* reconfigure) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gMultiplier.live == 0) {
        return 0;
    }
    if (hz != nullptr) {
        *hz = gMultiplier.musicHz;
    }
    if (bits != nullptr) {
        *bits = gMultiplier.musicBits;
    }
    if (channels != nullptr) {
        *channels = gMultiplier.musicChannels;
    }
    if (reconfigure != nullptr) {
        *reconfigure = gMultiplier.reconfigure;
    }
    return 1;
}

void quantap_host_pipe_publish_egress(const QuantapEgressSession* session) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (session == nullptr) {
        gEgressLive = 0;
        gEgress = {};
        return;
    }
    gEgress = *session;
    gEgressLive = 1;
}

void quantap_host_pipe_publish_prepare_may(const QuantapHostPipePrepareMayFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gPrepareMayLive = 0;
        gPrepareMay = {};
        return;
    }
    gPrepareMay = *facts;
    gPrepareMayLive = 1;
}

void quantap_host_pipe_publish_prepare_after(const QuantapHostPipePrepareAfterFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gPrepareAfterLive = 0;
        gPrepareAfter = {};
        return;
    }
    gPrepareAfter = *facts;
    gPrepareAfterLive = 1;
}

void quantap_host_pipe_publish_mute_switch(const QuantapPipeMuteSwitchSession* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gMuteSwitchLive = 0;
        gMuteSwitch = {};
        return;
    }
    gMuteSwitch = *facts;
    gMuteSwitchLive = 1;
}

void quantap_host_pipe_publish_ready_format(const QuantapHostPipeReadyFormatFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gReadyFormatLive = 0;
        gReadyFormat = {};
        return;
    }
    gReadyFormat = *facts;
    gReadyFormatLive = 1;
}

void quantap_host_pipe_publish_pipe_commit(const QuantapHostPipePipeCommitFacts* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gPipeCommitLive = 0;
        gPipeCommit = {};
        gPipeCommitStampedHz = 0;
        return;
    }
    gPipeCommit = *facts;
    gPipeCommitLive = 1;
}

int quantap_host_pipe_sample_from_published(void* ctx, int32_t kind, void* facts) {
    if (facts == nullptr) {
        return 0;
    }
    switch (kind) {
    case quantapHostSampleDSPTapClockAdopt: {
        QuantapDSPTapClockAdoptSampleLiveIn in{};
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gTapClockLive == 0) {
                return 0;
            }
            in = gTapClock;
        }
        auto* session = static_cast<QuantapDSPTapClockAdoptSession*>(facts);
        in.op = session->op;
        in.inFlight = quantap_dsp_tap_clock_is_in_flight();
        QuantapDSPTapClockAdoptSampleHostOut scratch{};
        quantap_dsp_tap_clock_adopt_sample_host(&in, session, &scratch);
        return 1;
    }
    case quantapHostSamplePackedRebuild: {
        QuantapPackedPipeRebuildSampleBindIn bindIn{};
        char reason[quantapPackedPipeRebuildReasonCap]{};
        char label[quantapPackedPipeRebuildShortLabelCap]{};
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gPackedLive == 0) {
                return 0;
            }
            bindIn = gPacked;
            copyCapped(reason, quantapPackedPipeRebuildReasonCap, gPackedReason);
            copyCapped(label, quantapPackedPipeRebuildShortLabelCap, gPackedLabel);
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
            quantap::support::UnfairLockGuard lock(gMu);
            if (gMixLive == 0) {
                return 0;
            }
            in = gMix;
        }
        auto* session = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        in.afterOffProgram = session->afterOffProgram;
        quantap_packed_pipe_rebuild_mix_live_sample_bind(&in, session);
        return 1;
    }
    case quantapHostSampleDownstreamPipe: {
        quantap::support::UnfairLockGuard lock(gMu);
        if (gDownstreamLive == 0) {
            return 0;
        }
        *static_cast<QuantapDownstreamPipeFacts*>(facts) = gDownstream;
        return 1;
    }
    case quantapHostSamplePipelineHTTP: {
        quantap::support::UnfairLockGuard lock(gMu);
        if (gHTTPLive == 0) {
            return 0;
        }
        *static_cast<QuantapPipelineHTTPFacts*>(facts) = gHTTP;
        return 1;
    }
    case quantapHostSampleRestore: {
        quantap::support::UnfairLockGuard lock(gMu);
        if (gRestoreLive == 0) {
            return 0;
        }
        *static_cast<QuantapRestoreFacts*>(facts) = gRestore;
        return 1;
    }
    case quantapHostSampleDSPMultiplier: {
        PublishedMultiplier published{};
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gMultiplier.live == 0) {
                return 0;
            }
            published = gMultiplier;
        }
        auto* session = static_cast<QuantapDSPMultiplierSession*>(facts);
        double hz = published.musicHz;
        int bits = published.musicBits;
        int channels = published.musicChannels;
        int reconfigure = published.reconfigure;
        if (quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure) != 0) {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gMultiplier.live != 0) {
                gMultiplier.musicHz = hz;
                gMultiplier.musicBits = bits;
                gMultiplier.musicChannels = channels;
                gMultiplier.reconfigure = reconfigure;
                gMultiplier.apply.musicHz = hz;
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
        QuantapEgressSession published{};
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gEgressLive == 0) {
                return 0;
            }
            published = gEgress;
        }
        auto* session = static_cast<QuantapEgressSession*>(facts);
        if (session->phase == 0 && session->wantHz == 0) {
            *session = published;
        }
        return 1;
    }
    case quantapHostSamplePrepareMay: {
        QuantapHostPipePrepareMayFacts published{};
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gPrepareMayLive == 0) {
                return 0;
            }
            published = gPrepareMay;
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
            quantap::support::UnfairLockGuard lock(gMu);
            if (gPrepareAfterLive == 0) {
                return 0;
            }
            published = gPrepareAfter;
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
            quantap::support::UnfairLockGuard lock(gMu);
            if (gMuteSwitchLive == 0) {
                return 0;
            }
            published = gMuteSwitch;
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
            quantap::support::UnfairLockGuard lock(gMu);
            if (gReadyFormatLive == 0) {
                return 0;
            }
            published = gReadyFormat;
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
        double stampedHz = 0;
        {
            quantap::support::UnfairLockGuard lock(gMu);
            if (gPipeCommitLive == 0) {
                return 0;
            }
            published = gPipeCommit;
            stampedHz = gPipeCommitStampedHz;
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
        if (session->op == quantapPipeCommitHostRequestEgress && published.egressPlayHz >= published.minRate) {
            stampedHz = published.egressPlayHz;
        }
        {
            quantap::support::UnfairLockGuard lock(gMu);
            gPipeCommitStampedHz = stampedHz;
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
    default:
        return 0;
    }
}

int quantap_host_pipe_enqueue_perform_if_off_main(void* ctx, int32_t action);

void quantap_host_pipe_note_flow_push(void) {
    gFlowDepth += 1;
}

void quantap_host_pipe_note_flow_pop(void) {
    if (gFlowDepth > 0) {
        gFlowDepth -= 1;
    }
}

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
    gPending.push_back(item);
    if (gFlowDepth == 0) {
        quantap_host_pipe_drain_pending_performs();
    }
    return 1;
}

void quantap_host_pipe_drain_pending_performs(void) {
    if (gPending.empty()) {
        return;
    }
    std::vector<PendingPerform> pending;
    pending.swap(gPending);
    if (pthread_main_np() != 0) {
        quantap_host_pipe_apply_pending_performs(&pending);
        return;
    }
    dispatch_sync_f(dispatch_get_main_queue(), &pending, quantap_host_pipe_apply_pending_performs);
}

extern "C" void quantap_host_pipe_apply_pending_performs(void* raw) {
    auto* pending = static_cast<std::vector<PendingPerform>*>(raw);
    if (pending == nullptr) {
        return;
    }
    for (PendingPerform& item : *pending) {
        if (item.hasEffect != 0) {
            quantap_host_perform_effect(item.ctx, item.action, &item.effect);
        } else {
            quantap_host_perform(item.ctx, item.action);
        }
    }
}
