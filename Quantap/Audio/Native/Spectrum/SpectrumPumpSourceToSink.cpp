#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "TapDepthBridge.h"
#include "SourceToSink.h"
#include "RendererCapabilitiesBridge.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpExecuteBridgeInternal.hpp"
#include "TapGridBins.h"
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include "SpectrumPumpPublishBridge.h"
#include "SpectrumPumpPublishBridgeInternal.hpp"
#include "SpectrumSharedBufferBridgeInternal.hpp"
#include "SpectrumSharedBufferBridge.h"
#include <cstring>
#include "SpectrumTraceBuildInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "SpectrumFFTRing.h"
#include "SpectrumPolicyBridge.h"
#include <cmath>

namespace {

constexpr int32_t kMaxSourceDrainFrames = 32768;
constexpr int kMaxSourceDrainPasses = 8;

void drainSourceToSinkFeeds(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpSourceToSinkTickIn* tickIn) noexcept {
    int32_t lanes = -1;
    (void)quantap_spectrum_ring_fill_source_to_sink_dsp(
        tickIn->ringDSP,
        tickIn->ringDSPB,
        tickIn->ringHold,
        tickIn->ringTone,
        tickIn->ringShaped,
        &lanes);

    if (tickIn->ringTap == nullptr) {
        return;
    }
    SpectrumPumpGatherState* gather = SpectrumPumpExecute::gatherAt(ctx);
    if (gather == nullptr) {
        return;
    }
    uint32_t* armed = quantap_spectrum_ring_armed_word(tickIn->ringTap);
    auto& scratchVec = gather->scratch[quantapSpectrumGatherScratchTapNow];
    float* scratch = scratchVec.data();
    const int32_t maxFrames = std::min(
        static_cast<int32_t>(scratchVec.size() / 2),
        kMaxSourceDrainFrames);
    if (armed == nullptr || scratch == nullptr || maxFrames <= 0) {
        return;
    }
    for (int pass = 0; pass < kMaxSourceDrainPasses; ++pass) {
        double rate = 0.0;
        const int32_t frames = quantap_source_to_sink_read_spectrum(armed, scratch, maxFrames, &rate);
        if (frames <= 0) {
            break;
        }
        quantap_spectrum_ring_write_interleaved(tickIn->ringTap, scratch, frames, rate, 0, 0);
    }
}

int resolveSourceOutBits(const QuantapSourceToSinkSourceChrome& source) noexcept {
    int payloadKind = quantapTapPayloadUnknown;
    if (source.payloadKind == 16) {
        payloadKind = quantapTapPayloadInt16;
    } else if (source.payloadKind == 24) {
        payloadKind = quantapTapPayloadInt24;
    }
    const int confirmed =
        source.confirmWindows >= quantap_grid_thresholds().confirmWindows ? 1 : 0;
    const int nativeBits = quantap_packed_hop_native_bits(
        payloadKind,
        confirmed,
        source.modified24 != 0 ? 1 : 0,
        source.bits);
    return quantap_spectrum_source_out_clamped_bits(nativeBits);
}

} // namespace

extern "C" {

int quantap_spectrum_pump_context_tick_source_to_sink(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumStore* store,
    const QuantapSpectrumPumpSourceToSinkTickIn* tickIn) {
    if (ctx == nullptr || store == nullptr || tickIn == nullptr) {
        return 0;
    }
    drainSourceToSinkFeeds(ctx, tickIn);

    QuantapSourceToSinkDSPChrome dsp{};
    const bool dspLive = quantap_source_to_sink_copy_dsp_chrome(&dsp) != 0;
    QuantapSourceToSinkSourceChrome source{};
    (void)quantap_source_to_sink_copy_source_chrome(&source);

    const int dspOn = (dspLive && (dsp.dspOn != 0 || dsp.dspLive != 0)) ? 1 : 0;
    const int multiplier = std::max(static_cast<int>(dsp.multiplier), 1);
    const uint64_t holdPeek =
        dspOn != 0 && tickIn->ringHold != nullptr
            ? quantap_spectrum_ring_published_count(tickIn->ringHold)
            : 0;

    QuantapSpectrumPumpUtilityTickIn utilIn{};
    utilIn.runsFFT = tickIn->runsFFT != 0 ? 1 : 0;
    utilIn.sourceOutBits = resolveSourceOutBits(source);
    utilIn.dspOn = dspOn;
    utilIn.toneWanted = 0;
    utilIn.sessionMultiplier = multiplier;
    utilIn.peakIndex = dsp.peakIndex;
    utilIn.limiterTapFrames = dsp.limiterTapFrames;
    utilIn.pipeCompare = (dsp.laneCompare != 0 || dsp.compareReady != 0) ? 1 : 0;
    utilIn.compareReady = dsp.compareReady != 0 ? 1 : 0;
    // Zero extra FIR lag only when Source actually reads the chrome Hold feed.
    utilIn.holdOutputAligned = (dspOn != 0 && holdPeek > 0) ? 1 : 0;
    utilIn.ringTap = tickIn->ringTap;
    utilIn.ringHold = tickIn->ringHold;
    utilIn.ringDSP = tickIn->ringDSP;
    utilIn.ringDSPB = tickIn->ringDSPB;
    utilIn.ringTone = tickIn->ringTone;
    utilIn.ringShaped = tickIn->ringShaped;

    QuantapSpectrumPumpUtilityTickOut tickOut{};
    quantap_spectrum_pump_context_utility_tick(ctx, &utilIn, &tickOut);
    if (tickOut.idle != 0) {
        return 0;
    }

    QuantapSpectrumPumpExecuteIn execIn{};
    execIn.now = tickIn->now > 0.0 ? tickIn->now : CFAbsoluteTimeGetCurrent();
    execIn.dspOn = dspOn;
    execIn.holdLive = dsp.laneHold != 0 ? 1 : 0;
    execIn.sessionMultiplier = multiplier;
    execIn.ringTap = tickIn->ringTap;
    quantap_spectrum_pump_context_execute_and_publish(ctx, store, &execIn, &tickOut);
    return tickOut.hopCount;
}

} // extern "C"

using quantapSharedBuffer::fillLaneIn;
using SpectrumPumpPublish::clearLane;
using SpectrumPumpPublish::combDetectTapLinear;
using SpectrumPumpPublish::genericDeltaLane;
using SpectrumPumpPublish::hzAlignLane;
using SpectrumPumpPublish::ratesMatch;
using SpectrumPumpPublish::resolveDeltaKind;
using SpectrumPumpPublish::snapshotLane;
using SpectrumPumpPublish::snapshotLaneIf;

namespace {

int buildDeltaAndShapedLanes(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumPumpPublishIn* inOut,
    const SpectrumPumpLaneScratch& tap,
    const SpectrumPumpLaneScratch& dsp,
    const SpectrumPumpLaneScratch& bypassHold,
    SpectrumPumpLaneScratch& shaped,
    SpectrumPumpLaneScratch& delta) {
    const int deltaKind = resolveDeltaKind(inOut->dspLive, inOut->deltaA, inOut->deltaB);
    const bool needDSPForDelta =
        deltaKind != 0 &&
        (inOut->deltaA == quantapSpectrumDeltaEndDSP || inOut->deltaB == quantapSpectrumDeltaEndDSP);
    SpectrumPumpLaneScratch& dspForDelta = ctx->dspForDelta;
    if (needDSPForDelta && !dsp.db.empty()) {
        hzAlignLane(&dsp, &tap, &dspForDelta);
    } else {
        clearLane(&dspForDelta);
    }

    SpectrumPumpLaneScratch& shapedRaw = ctx->shapedRaw;
    if (!shapedRaw.db.empty()) {
        if (ratesMatch(shapedRaw.sampleRate, tap.sampleRate) && shapedRaw.fftSize == tap.fftSize) {
            shaped.db.swap(shapedRaw.db);
            shaped.dbSecondary.swap(shapedRaw.dbSecondary);
            shaped.sampleRate = shapedRaw.sampleRate;
            shaped.fftSize = shapedRaw.fftSize;
        } else {
            hzAlignLane(&shapedRaw, &tap, &shaped);
        }
    } else {
        clearLane(&shaped);
    }

    SpectrumPumpLaneScratch& compare = ctx->compare;
    snapshotLaneIf(inOut->abLive, &inOut->dspB, 0, &compare);

    if (deltaKind != 0) {
        genericDeltaLane(
            inOut->deltaA, inOut->deltaB, inOut->dspLive,
            &tap, &dspForDelta, &compare, &bypassHold, &shaped, &delta);
    } else {
        clearLane(&delta);
    }
    return deltaKind;
}

QuantapSpectrumPublishScalarsIn fillProductionPublishScalars(
    const QuantapSpectrumPumpPublishIn* inOut,
    int deltaKind,
    int combKind) {
    QuantapSpectrumPublishScalarsIn scalarsIn{};
    scalarsIn.hold = inOut->holdMode;
    scalarsIn.dspLive = inOut->dspLive;
    scalarsIn.dspPipeSampleRate = inOut->dspPipeSampleRate;
    scalarsIn.abLive = inOut->abLive;
    scalarsIn.holdLive = inOut->holdLive;
    scalarsIn.deltaKind = deltaKind;
    std::memcpy(scalarsIn.deltaTitle, inOut->deltaTitle, sizeof(scalarsIn.deltaTitle));
    scalarsIn.combKind = combKind;
    scalarsIn.lastStage = inOut->lastStage;
    scalarsIn.hopSeq = inOut->hopSeq;
    scalarsIn.sourceOutBits = inOut->sourceOutBits;
    scalarsIn.recordingFloorDb = inOut->recordingFloorDb;
    scalarsIn.meters = inOut->meters;
    return scalarsIn;
}

} // namespace

void spectrumPumpPublishProduction(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumStore* store,
    QuantapSpectrumPumpPublishIn* inOut,
    double contentSeconds) {
    if (ctx == nullptr || store == nullptr || inOut == nullptr) {
        return;
    }
    if (inOut->didFFT) {
        inOut->hopSeq += 1;
    }

    SpectrumPumpLaneScratch& tap = ctx->lanes[quantapSpectrumLaneTap];
    SpectrumPumpLaneScratch& dsp = ctx->lanes[quantapSpectrumLaneDSP];
    SpectrumPumpLaneScratch& underlay = ctx->lanes[quantapSpectrumLaneUnderlay];
    SpectrumPumpLaneScratch& delta = ctx->lanes[quantapSpectrumLaneDelta];
    SpectrumPumpLaneScratch& bypassHold = ctx->lanes[quantapSpectrumLaneBypassHold];
    SpectrumPumpLaneScratch& tone = ctx->lanes[quantapSpectrumLaneTone];
    SpectrumPumpLaneScratch& solo = ctx->lanes[quantapSpectrumLaneSoloDelta];
    SpectrumPumpLaneScratch& shaped = ctx->lanes[quantapSpectrumLaneShaped];
    SpectrumPumpLaneScratch& shapedPipe = ctx->lanes[quantapSpectrumLaneShapedPipe];

    snapshotLane(&inOut->tap, 0, &tap);
    snapshotLaneIf(inOut->dspLive, &inOut->dsp, 0, &dsp);
    snapshotLaneIf(inOut->holdTraceLive, &inOut->hold, 0, &bypassHold);
    snapshotLaneIf(inOut->toneLive, &inOut->tone, 0, &tone);
    snapshotLaneIf(inOut->soloLive, &inOut->solo, 0, &solo);
    snapshotLaneIf(inOut->shapedLive, &inOut->shaped, 0, &ctx->shapedRaw);
    snapshotLaneIf(inOut->shapedLive, &inOut->shapedPipe, 0, &shapedPipe);

    const int deltaKind = buildDeltaAndShapedLanes(
        ctx, inOut, tap, dsp, bypassHold, shaped, delta);

    clearLane(&underlay);
    if (inOut->underlayOther != 0) {
        snapshotLane(&inOut->tap, 1, &underlay);
    }

    const int combKind = combDetectTapLinear(&inOut->tap, tap.sampleRate, tap.fftSize);
    const SpectrumPumpLaneScratch* shapedPipeLane = shapedPipe.db.empty() ? &shaped : &shapedPipe;

    QuantapSpectrumLaneIn laneIns[quantapSpectrumLaneCount]{};
    fillLaneIn(tap, &laneIns[quantapSpectrumLaneTap]);
    fillLaneIn(dsp, &laneIns[quantapSpectrumLaneDSP]);
    fillLaneIn(underlay, &laneIns[quantapSpectrumLaneUnderlay]);
    fillLaneIn(delta, &laneIns[quantapSpectrumLaneDelta]);
    fillLaneIn(bypassHold, &laneIns[quantapSpectrumLaneBypassHold]);
    fillLaneIn(tone, &laneIns[quantapSpectrumLaneTone]);
    fillLaneIn(solo, &laneIns[quantapSpectrumLaneSoloDelta]);
    fillLaneIn(shaped, &laneIns[quantapSpectrumLaneShaped]);
    fillLaneIn(*shapedPipeLane, &laneIns[quantapSpectrumLaneShapedPipe]);

    const QuantapSpectrumPublishScalarsIn scalarsIn =
        fillProductionPublishScalars(inOut, deltaKind, combKind);
    quantapSharedBuffer::publishStamped(
        store, laneIns, &scalarsIn, contentSeconds, quantapSharedBuffer::hostSeconds());
}

QuantapSpectrumPumpContext::QuantapSpectrumPumpContext() {
    SpectrumPumpExecute::initContext(this);
}

QuantapSpectrumPumpContext::~QuantapSpectrumPumpContext() noexcept {
    SpectrumPumpExecute::destroyTrios(this);
}

extern "C" {

QuantapSpectrumPumpContext* quantap_spectrum_pump_context_create(void) {
    return std::make_unique<QuantapSpectrumPumpContext>().release();
}

void quantap_spectrum_pump_context_destroy(QuantapSpectrumPumpContext* ctx) {
    auto owned = std::unique_ptr<QuantapSpectrumPumpContext>(ctx);
}

void quantap_spectrum_pump_context_production_publish(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumStore* store,
    QuantapSpectrumPumpPublishIn* inOut) {
    spectrumPumpPublishProduction(ctx, store, inOut);
}

} // extern "C"

#pragma clang fp contract(off)

// Display lanes for pipe-rate traces: Hz alignment onto a reference lane, the anti-aliased mix
// passband under the mix Nyquist, and the per-zoom choice between them (`SpectrumDisplayBinning`).

namespace quantapSpectrumTrace {

namespace {

constexpr double kMinDisplayHz = 20.0;

double mixBinHz(double sampleRate, int fftSize) {
    if (!(fftSize > 0) || !std::isfinite(sampleRate) || !(sampleRate > 0)) return INFINITY;
    return sampleRate / static_cast<double>(fftSize);
}

double hzPerPixel(double fMin, double fMax, int pixels) {
    const int n = pixels >= 1 ? pixels : 1;
    const double lo = std::isfinite(fMin) && fMin > 0 ? fMin : kMinDisplayHz;
    const double hi = std::isfinite(fMax) && fMax > lo ? fMax : lo * 2;
    const double dt = 1.0 / static_cast<double>(n);
    const double a = quantap_spectrum_axis_hz(maxOf(0, 1.0 - dt), lo, hi);
    const double b = quantap_spectrum_axis_hz(1.0, lo, hi);
    return maxOf(b - a, 0);
}

double nyquist(const LaneView& lane) {
    const bool live = std::isfinite(lane.sampleRate) && lane.sampleRate >= quantap_pcm_min_rate();
    return live ? lane.sampleRate / 2 : 0;
}

} // namespace

void laneMasks(const QuantapSpectrumTraceSettings& s, uint32_t& laneMask, uint32_t& secMask) {
    laneMask = 0;
    secMask = 0;
    if (s.deltaPlot != 0) {
        laneMask = 1u << quantapSpectrumLaneDelta;
        return;
    }
    const auto showsBit = [&](uint32_t bit) { return (s.showBits & bit) != 0; };
    if (showsBit(quantapSpectrumTraceShowTap) || showsBit(quantapSpectrumTraceShowPeak) ||
        showsBit(quantapSpectrumTraceShowDSP) || showsBit(quantapSpectrumTraceShowShaped)) {
        laneMask |= 1u << quantapSpectrumLaneTap;
    }
    if (showsBit(quantapSpectrumTraceShowPeak)) secMask |= 1u << quantapSpectrumLaneTap;
    if (showsBit(quantapSpectrumTraceShowDSP)) laneMask |= 1u << quantapSpectrumLaneDSP;
    if (showsBit(quantapSpectrumTraceShowBypassHold)) laneMask |= 1u << quantapSpectrumLaneBypassHold;
    if (showsBit(quantapSpectrumTraceShowTone)) laneMask |= 1u << quantapSpectrumLaneTone;
    if (showsBit(quantapSpectrumTraceShowSoloDelta)) laneMask |= 1u << quantapSpectrumLaneSoloDelta;
    if (showsBit(quantapSpectrumTraceShowUnderlay) && s.underlaySeparateLane != 0) {
        laneMask |= 1u << quantapSpectrumLaneUnderlay;
    }
    if (showsBit(quantapSpectrumTraceShowShaped)) {
        laneMask |= (1u << quantapSpectrumLaneShaped) | (1u << quantapSpectrumLaneShapedPipe);
    }
}

LaneView hzAligned(const LaneView& lane, const LaneView& reference, LanePlane& out) {
    if (lane.sampleRate == reference.sampleRate && lane.fftSize == reference.fftSize &&
        lane.dbCount == reference.dbCount) {
        return lane;
    }
    const int half = reference.fftSize / 2 + 1;
    const int n = half > 0 ? half : 0;
    out.db.assign(static_cast<size_t>(n), -INFINITY);
    if (lane.sec != nullptr && lane.secCount > 0) {
        out.sec.assign(static_cast<size_t>(n), -INFINITY);
    }
    int outCount = 0;
    int outSecCount = 0;
    const int code = quantap_spectrum_hz_align(
        lane.db, lane.dbCount, lane.sec, lane.secCount, lane.sampleRate, lane.fftSize,
        reference.dbCount, reference.sampleRate, reference.fftSize,
        out.db.data(), n, lane.secCount > 0 ? out.sec.data() : nullptr,
        lane.secCount > 0 ? n : 0, &outCount, &outSecCount);
    if (code == 1) {
        LaneView same = lane;
        same.sampleRate = reference.sampleRate;
        same.fftSize = reference.fftSize;
        return same;
    }
    if (code == 2) {
        LaneView aligned;
        aligned.db = out.db.data();
        aligned.dbCount = outCount;
        aligned.sec = outSecCount > 0 ? out.sec.data() : nullptr;
        aligned.secCount = outSecCount > 0 ? outSecCount : 0;
        aligned.sampleRate = reference.sampleRate;
        aligned.fftSize = reference.fftSize;
        return aligned;
    }
    return lane;
}

LaneView passbandMixShared(const LaneView& lane, const LaneView& mix, LanePlane& out) {
    out.db.assign(lane.db, lane.db + (lane.dbCount > 0 ? lane.dbCount : 0));
    out.sec.assign(lane.sec, lane.sec + (lane.sec != nullptr && lane.secCount > 0 ? lane.secCount : 0));
    const int wrote = quantap_spectrum_passband_mix_shared(
        out.db.data(), static_cast<int>(out.db.size()), out.sec.data(), static_cast<int>(out.sec.size()),
        lane.sampleRate, lane.fftSize,
        mix.db, mix.dbCount, mix.sec, mix.secCount, mix.sampleRate, mix.fftSize);
    if (wrote == 0) return lane;
    LaneView mixed = lane;
    mixed.db = out.db.data();
    mixed.sec = out.sec.empty() ? nullptr : out.sec.data();
    return mixed;
}

LaneView displayLane(
    const LaneView& pipe, const LaneView& mix, double fMin, double fMax, int pixels, LanePlane& out) {
    if (pipe.empty()) return pipe;
    const double mixHz = mixBinHz(mix.sampleRate, mix.fftSize);
    const double hpp = hzPerPixel(fMin, fMax, pixels);
    const double mixN = nyquist(mix);
    if (quantap_spectrum_display_should_collapse_to_mix(hpp, mixHz, mixN, fMax) != 0) {
        return hzAligned(pipe, mix, out);
    }
    if (quantap_spectrum_display_should_share_mix_passband(hpp, mixHz, mixN, fMin, fMax) != 0) {
        return passbandMixShared(pipe, mix, out);
    }
    return pipe;
}

LaneView pipeDisplayLane(
    const LaneView& pipe,
    const LaneView& tap,
    double fMin,
    double fMax,
    int pixels,
    LanePlane& mixRefOut,
    LanePlane& out) {
    if (pipe.empty()) return pipe;
    const double tapHz = mixBinHz(tap.sampleRate, tap.fftSize);
    const double hpp = hzPerPixel(fMin, fMax, pixels);
    const double tapN = nyquist(tap);
    if (quantap_spectrum_display_should_collapse_to_mix(hpp, tapHz, tapN, fMax) != 0) {
        return hzAligned(pipe, tap, out);
    }
    if (quantap_spectrum_display_should_share_mix_passband(hpp, tapHz, tapN, fMin, fMax) != 0) {
        const LaneView mixRef = hzAligned(pipe, tap, mixRefOut);
        return passbandMixShared(pipe, mixRef, out);
    }
    return pipe;
}

} // namespace quantapSpectrumTrace
