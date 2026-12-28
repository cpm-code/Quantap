#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "MixPlaybackBridge.h"

namespace SpectrumPumpGather {

namespace {

int holdTapFramesForFFT(int fftSize, int multiplier) {
    const int n = fftSize > 0 ? fftSize : 0;
    if (n == 0) {
        return 0;
    }
    const int copies = multiplier > 0 ? multiplier : 1;
    const int div = n / copies;
    return div > 0 ? div : 1;
}

double gatherMixRateForStride(const HopGates& gates, double sourceSampleRate, int stride) noexcept {
    const int L = stride > 0 ? stride : 1;
    const double holdRate = ringPublishedRate(gates.holdFeed);
    const double tapRate = ringPublishedRate(gates.tapFeed);
    if (ringPublishedCount(gates.holdFeed) > 0 && liveRate(holdRate)) {
        return holdRate;
    }
    if (ringPublishedCount(gates.tapFeed) > 0 && liveRate(tapRate)) {
        return tapRate;
    }
    if (liveRate(sourceSampleRate)) {
        return sourceSampleRate / static_cast<double>(L);
    }
    if (liveRate(gates.decide.tapPlan.sampleRate)) {
        return gates.decide.tapPlan.sampleRate;
    }
    return 0;
}

} // namespace

void appendShapedHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr || gates.dspOn == 0 || gates.decide.shapedReady == 0 ||
        gates.decide.hasShapedCursor == 0) {
        return;
    }
    float* shapedScratch = state->scratch[quantapSpectrumGatherScratchShaped].data();
    const int fft = gates.decide.shapedPlan.fftSize;
    CopyLatest shaped =
        copyLatestRing(shapedScratch, fft, gates.shapedFeed, gates.decide.shapedCursor);
    if (noteOverrun(state, build, gates.decide.shapedCursor, shaped.seq)) {
        return;
    }
    if (shaped.frames <= 0) {
        return;
    }
    state->lastShapedSeq = shaped.seq != 0 ? shaped.seq : gates.decide.shapedCursor;
    build->shapedPipeFrames = shaped.frames;
    build->shownPipeEnd = shaped.seq;
    build->shownPipeClamped =
        (shaped.seq != 0 && gates.decide.shapedCursor != 0 && shaped.seq < gates.decide.shapedCursor)
            ? 1
            : 0;
    QuantapSpectrumGatherHop hop =
        makeFFTOnlyHop(quantapSpectrumGatherJobShaped, shaped.frames, shaped.sampleRate, fft,
                       quantapSpectrumGatherScratchShaped);
    const int L = quantap_spectrum_lrebin_stride(gates.decide.multiplier);
    if (L > 1) {
        const double mixRate = gatherMixRateForStride(gates, shaped.sampleRate, L);
        if (liveRate(mixRate)) {
            QuantapSpectrumUsagePlan mixPlan = gates.decide.tapPlan;
            if (gates.decide.tapPlan.live == 0 ||
                quantap_hal_rate_matches(gates.decide.tapPlan.sampleRate, mixRate) == 0) {
                mixPlan = quantap_spectrum_usage_matching_dsp(
                    quantap_spectrum_usage_resolve(mixRate),
                    gates.decide.shapedPlan);
            }
            const int wantFFT =
                mixPlan.live != 0 ? mixPlan.fftSize : gates.decide.shapedPlan.fftSize;
            const int got = std::min(std::max(wantFFT, 0), std::max(shaped.frames, 0) / std::max(L, 1));
            if (got > 0) {
                hop.passbandRate = mixRate;
                hop.passbandFFT = wantFFT;
                hop.passbandStride = L;
                build->samePCMMixFrames = got;
                build->samePCMMixRate = mixRate;
                build->samePCMMixFFT = wantFFT;
            }
        }
    }
    pushHop(build, hop);
}

void applyPassbandRebin(
    const HopGates& gates, const HopBuild* build, double pipeRate, QuantapSpectrumGatherHop* hop) {
    const int L = quantap_spectrum_lrebin_stride(gates.decide.multiplier);
    const QuantapSpectrumUsagePlan nativeTap =
        quantap_spectrum_usage_resolve(gates.decide.tapPlan.sampleRate);
    const int samePCMMixHop =
        gates.decide.tapPlan.live != 0 && nativeTap.live != 0 ? 1 : 0;
    if (samePCMMixHop == 0 || L <= 1) {
        return;
    }
    double mixRate = gates.decide.tapPlan.sampleRate;
    int wantFFT = gates.decide.tapPlan.fftSize;
    if (build->samePCMMixFrames > 0 && liveRate(build->samePCMMixRate)) {
        mixRate = build->samePCMMixRate;
        wantFFT = build->samePCMMixFFT;
    } else {
        const double candMix = gatherMixRateForStride(gates, pipeRate, L);
        if (liveRate(candMix)) {
            mixRate = candMix;
            if (quantap_hal_rate_matches(gates.decide.tapPlan.sampleRate, mixRate) == 0) {
                const QuantapSpectrumUsagePlan mp = quantap_spectrum_usage_matching_dsp(
                    quantap_spectrum_usage_resolve(mixRate),
                    gates.decide.dspPlan);
                if (mp.live != 0) wantFFT = mp.fftSize;
            }
        }
    }
    if (liveRate(mixRate) && wantFFT > 0) {
        hop->passbandRate = mixRate;
        hop->passbandFFT = wantFFT;
        hop->passbandStride = L;
    }
}

void appendDSPHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr) {
        return;
    }
    build->dspLive = state->lastDSPSeq != 0 ? 1 : 0;
    if (gates.dspOn == 0) {
        if (state->lastDSPSeq != 0 || state->lastShapedSeq != 0) {
            state->lastDSPSeq = 0;
            state->lastShapedSeq = 0;
            state->lastDSPNativeFrames = 0;
            state->lastDSPNativeRate = 0;
            build->dspLive = 0;
        }
        return;
    }
    const double pipe = ringPublishedRate(gates.dspFeed);
    if (liveRate(pipe)) {
        build->dspPipeRate = pipe;
    }
    if (gates.decide.dspReady == 0 || gates.decide.hasDSPCursor == 0) {
        build->dspLive = state->lastDSPSeq != 0 ? 1 : 0;
        return;
    }
    const uint64_t end = (build->shownPipeClamped != 0 && build->shownPipeEnd != 0)
                             ? build->shownPipeEnd
                             : gates.decide.dspCursor;
    float* dspScratch = state->scratch[quantapSpectrumGatherScratchDSP].data();
    float* nativeScratch = state->scratch[quantapSpectrumGatherScratchDSPNative].data();
    QuantapSpectrumUsagePlan pipePlan =
        quantap_spectrum_usage_shorter(gates.decide.dspPlan, gates.decide.shapedPlan);
    int fft = pipePlan.live != 0 ? pipePlan.fftSize : gates.decide.dspPlan.fftSize;
    int pipeWant = fft;
    if (build->shapedPipeFrames > 0 && build->shapedPipeFrames < pipeWant) {
        pipeWant = build->shapedPipeFrames;
    }
    const int pipeCap = pipeWant < quantapSpectrumGatherMaxScratchFloats / 2
                            ? pipeWant
                            : quantapSpectrumGatherMaxScratchFloats / 2;
    CopyLatest dsp = copyLatestRing(dspScratch, pipeCap, gates.dspFeed, end);
    if (noteOverrun(state, build, end, dsp.seq)) {
        return;
    }
    if (build->shapedPipeFrames > 0 && dsp.frames < build->shapedPipeFrames) {
        dsp = CopyLatest{};
        state->lastDSPNativeFrames = 0;
        state->lastDSPNativeRate = 0;
    } else if (dsp.frames > 0) {
        std::memcpy(nativeScratch, dspScratch, static_cast<size_t>(dsp.frames) * 2 * sizeof(float));
        state->lastDSPNativeFrames = dsp.frames;
        state->lastDSPNativeRate = dsp.sampleRate;
    } else {
        state->lastDSPNativeFrames = 0;
        state->lastDSPNativeRate = 0;
    }
    if (dsp.frames > 0) {
        const int meterFrames =
            quantap_spectrum_meter_span_frames(state->lastDSPSeq, end, dsp.frames);
        state->lastDSPSeq = end;
        if (build->contentStamp == 0 && quantap_spectrum_lrebin_stride(gates.decide.multiplier) > 0) {
            build->contentStamp = ringStampAt(gates.dspFeed, end);
            build->contentRate = dsp.sampleRate / quantap_spectrum_lrebin_stride(gates.decide.multiplier);
        }
        build->dspCopyFrames = dsp.frames;
        build->dspCopyRate = dsp.sampleRate;
        QuantapSpectrumGatherHop hop{};
        hop.job = quantapSpectrumGatherJobDSP;
        hop.frames = dsp.frames;
        hop.sampleRate = dsp.sampleRate;
        hop.fftSize = fft;
        hop.work = pushWork(quantapSpectrumGatherJobDSP);
        hop.meterFrames = meterFrames;
        hop.scratchID = quantapSpectrumGatherScratchDSP;
        applyPassbandRebin(gates, build, dsp.sampleRate, &hop);
        pushHop(build, hop);
    }
    build->dspLive = state->lastDSPSeq != 0 ? 1 : 0;
}

void appendCompareHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr) {
        return;
    }
    build->abLive = state->lastDSPBSeq != 0 ? 1 : 0;
    if (gates.dspOn == 0 || gates.pipeCompare == 0 || gates.compareReady == 0) {
        if (state->lastDSPBSeq != 0) {
            state->lastDSPBSeq = 0;
            build->abLive = 0;
        }
        return;
    }
    const PipeCursor pipe = sharedPipeCursor(gates, build);
    if (gates.decide.bReady != 0 && pipe.end != 0) {
        // B ends on the frame whose source stamp equals A's at the shared cursor.
        const FeedEnd bEnd = endOnPipeStamp(
            gates.compareFeed, pipe.feed, pipe.end, quantap_spectrum_lrebin_stride(gates.decide.multiplier));
        if (bEnd.skip != 0) {
            build->abLive = state->lastDSPBSeq != 0 ? 1 : 0;
            return;
        }
        float* scratch = state->scratch[quantapSpectrumGatherScratchDSPB].data();
        const CopyLatest got = copyLatestRing(
            scratch, gates.decide.comparePlan.fftSize, gates.compareFeed, bEnd.end);
        if (noteOverrun(state, build, bEnd.end, got.seq)) {
            return;
        }
        if (got.frames > 0) {
            state->lastDSPBSeq = bEnd.end;
            QuantapSpectrumGatherHop hop = makeFFTOnlyHop(
                quantapSpectrumGatherJobCompare,
                got.frames,
                got.sampleRate,
                gates.decide.comparePlan.fftSize,
                quantapSpectrumGatherScratchDSPB);
            applyPassbandRebin(gates, build, got.sampleRate, &hop);
            pushHop(build, hop);
        }
    }
    build->abLive = state->lastDSPBSeq != 0 ? 1 : 0;
}

namespace {

/// Hold is the pre-PEQ TAP. While PEQ shapes, expand the post-PEQ window with
/// the same stamp, frames and FIR phase as Hold, for Solo Δ's reference.
int toneZOHForSolo(
    const HopGates& gates, SpectrumPumpGatherState* state, const CopyLatest& hold, int phase, int holdFFT, int zohFrames) {
    if (gates.toneFeed == nullptr || hold.frames <= 0) {
        return 0;
    }
    const FeedEnd end = endOnPipeStamp(gates.toneFeed, gates.holdFeed, hold.seq, 1);
    if (end.skip != 0) {
        return 0;
    }
    float* toneScratch = state->scratch[quantapSpectrumGatherScratchTone].data();
    float* ref = state->scratch[quantapSpectrumGatherScratchToneZOH].data();
    const CopyLatest tone = copyLatestRing(toneScratch, hold.frames, gates.toneFeed, end.end);
    if (tone.frames != hold.frames || tone.seq != end.end) {
        return 0;
    }
    quantap_spectrum_grid_quantize_interleaved(toneScratch, tone.frames, gates.sourceOutBits);
    const int L = quantap_spectrum_lrebin_stride(gates.decide.multiplier);
    int n = quantap_spectrum_hold_expand(
        toneScratch, tone.frames, gates.decide.multiplier, ref, phase > 0 ? holdFFT + L : holdFFT);
    if (phase > 0) {
        n = holdWindowForPhase(ref, n, phase, holdFFT);
    }
    return n == zohFrames ? 1 : 0;
}

} // namespace

void appendHoldHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr || gates.dspOn == 0) {
        if (state != nullptr && (state->lastHoldSeq != 0 || state->lastZOHFrames != 0)) {
            state->lastHoldSeq = 0;
            state->lastZOHFrames = 0;
            state->lastZOHRate = 0;
        }
        return;
    }
    if (gates.decide.holdReady == 0) {
        return;
    }
    float* holdScratch = state->scratch[quantapSpectrumGatherScratchHold].data();
    float* zohScratch = state->scratch[quantapSpectrumGatherScratchHoldZOH].data();
    const int holdFFT = gates.decide.holdPlan.fftSize;
    const int L = quantap_spectrum_lrebin_stride(gates.decide.multiplier);
    const int maxTap = holdTapFramesForFFT(holdFFT, gates.decide.multiplier);
    // The FIR peak sits `peak % L` output samples after the whole-frame Hold
    // delay; take one extra source frame so the ZOH window can end that much earlier.
    const int phase = gates.decide.tapPhase > 0 && gates.decide.tapPhase < L ? gates.decide.tapPhase : 0;
    const int copyTap = phase > 0 ? maxTap + 1 : maxTap;
    const FeedEnd holdEnd = feedCopyEnd(gates, gates.holdFeed, false, build);
    if (holdEnd.skip != 0) {
        return;
    }
    CopyLatest hold = copyLatestRing(holdScratch, copyTap, gates.holdFeed, holdEnd.end);
    if (noteOverrun(state, build, holdEnd.end, hold.seq)) {
        return;
    }
    if (hold.frames > 0) {
        quantap_spectrum_grid_quantize_interleaved(holdScratch, hold.frames, gates.sourceOutBits);
    }
    if (hold.frames <= 0) {
        return;
    }
    const double dspRate = quantap_spectrum_hold_zoh_rate(hold.sampleRate, gates.decide.multiplier);
    int zohFrames = quantap_spectrum_hold_expand(
        holdScratch,
        hold.frames,
        gates.decide.multiplier,
        zohScratch,
        phase > 0 ? holdFFT + L : holdFFT);
    if (phase > 0) {
        zohFrames = holdWindowForPhase(zohScratch, zohFrames, phase, holdFFT);
    }
    if (zohFrames > 0 && dspRate >= kPCMMinRate) {
        state->lastHoldSeq = hold.seq;
        state->lastZOHFrames = zohFrames;
        state->lastZOHRate = dspRate;
        QuantapSpectrumGatherHop hop =
            makeFFTOnlyHop(quantapSpectrumGatherJobHold, zohFrames, dspRate, holdFFT,
                           quantapSpectrumGatherScratchHoldZOH);
        hop.gridBits = gates.sourceOutBits;
        pushHop(build, hop);
        build->holdFresh = 1;
        build->soloRefTone = toneZOHForSolo(gates, state, hold, phase, holdFFT, zohFrames);
    }
}

void appendSoloHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr) {
        return;
    }
    const int useNative =
        state->lastDSPNativeFrames > 0 &&
                quantap_hal_rate_matches(state->lastDSPNativeRate, state->lastZOHRate) != 0
            ? 1
            : 0;
    const int firFrames = useNative != 0 ? state->lastDSPNativeFrames : build->dspCopyFrames;
    const double firRate = useNative != 0 ? state->lastDSPNativeRate : build->dspCopyRate;
    int firFFT = gates.decide.dspPlan.fftSize;
    if (useNative != 0) {
        firFFT = gates.decide.holdPlan.live != 0 ? gates.decide.holdPlan.fftSize : gates.decide.dspPlan.fftSize;
    }
    const int need = firFFT;
    if (build->holdFresh != 0 &&
        quantap_spectrum_solo_may_append(
            gates.dspOn,
            firFrames,
            state->lastZOHFrames,
            firRate,
            state->lastZOHRate,
            state->lastDSPSeq,
            state->lastSoloSeq,
            need) != 0) {
        float* firScratch = useNative != 0
                                ? state->scratch[quantapSpectrumGatherScratchDSPNative].data()
                                : state->scratch[quantapSpectrumGatherScratchDSP].data();
        float* holdScratch = build->soloRefTone != 0
                                 ? state->scratch[quantapSpectrumGatherScratchToneZOH].data()
                                 : state->scratch[quantapSpectrumGatherScratchHoldZOH].data();
        float* soloScratch = state->scratch[quantapSpectrumGatherScratchSolo].data();
        const int firOff = firFrames > need ? firFrames - need : 0;
        const int zohOff = state->lastZOHFrames > need ? state->lastZOHFrames - need : 0;
        quantap_spectrum_solo_subtract_interleaved(
            holdScratch + zohOff * 2,
            firScratch + firOff * 2,
            soloScratch,
            need * 2);
        state->lastSoloSeq = state->lastDSPSeq;
        pushHop(build, makeFFTOnlyHop(quantapSpectrumGatherJobSolo, need, firRate, firFFT,
                                      quantapSpectrumGatherScratchSolo));
    } else if (quantap_spectrum_solo_should_clear(gates.dspOn, state->lastSoloSeq) != 0) {
        state->lastSoloSeq = 0;
    }
}

} // namespace SpectrumPumpGather
