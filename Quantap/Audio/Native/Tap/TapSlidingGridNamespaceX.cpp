#include "TapSlidingGridInternal.hpp"

/// One 4-wide load: residual, clipped 24-bit word, and the unit-dyadic mask
/// stay in registers. The lane loop only reads those results.
static void classifyNeon4(
    const float* samples,
    const QuantapGridThresholds& t,
    int cadenceGood,
    IOProcLaneClass* lanesOut,
    IOProcBlockVerdict* verdict) {
    const float32x4_t vSamples = vld1q_f32(samples);
    const float32x4_t scaled = vmulq_n_f32(vSamples, t.scale24);
    const float32x4_t rounded = vrndnq_f32(scaled);
    const float32x4_t vResidual = vabdq_f32(scaled, rounded);
    const float32x4_t clipped = vminq_f32(
        vmaxq_f32(scaled, vdupq_n_f32(-t.scale24)),
        vdupq_n_f32(t.maxInt24));
    const int32x4_t vWords = vcvtq_s32_f32(vrndnq_f32(clipped));
    const uint32x4_t residualGood = residualRateGoodMask(vResidual, t);
    const float32x4_t absv = vabsq_f32(vSamples);
    const uint32x4_t nonFinite = vmvnq_u32(vceqq_f32(vSamples, vSamples));
    const uint32x4_t over = vcgtq_f32(absv, vdupq_n_f32(1.f));
    const uint32x4_t zero = vceqq_f32(vSamples, vdupq_n_f32(0.f));
    const uint32x4_t tiny = vcleq_f32(absv, vdupq_n_f32(1.f / t.scale16));
    const uint32x4_t hard = vorrq_u32(nonFinite, over);

    // Fast paths avoid spilling 6 NEON vectors on clean audio and silence.
    if (vminvq_u32(zero) != 0) {
        for (int k = 0; k < 4; k++) {
            if (lanesOut != nullptr) {
                lanesOut[k] = {kRateUnknown, 0.f, 0.f, 0};
            }
            if (verdict != nullptr) {
                accumulateRateVerdict(verdict, kRateUnknown);
                accumulateDepthVerdict(verdict, kRateUnknown, 0.f, 0, t);
            }
        }
        return;
    }
    if (cadenceGood != 0 && vminvq_u32(residualGood) != 0 && vmaxvq_u32(zero) == 0 &&
        vmaxvq_u32(hard) == 0 && vmaxvq_u32(tiny) == 0) {
        alignas(16) float residuals[4];
        alignas(16) int32_t words[4];
        vst1q_f32(residuals, vResidual);
        vst1q_s32(words, vWords);
        for (int k = 0; k < 4; k++) {
            if (lanesOut != nullptr) {
                lanesOut[k] = {kRateGood, samples[k], residuals[k], words[k]};
            }
            if (verdict != nullptr) {
                accumulateRateVerdict(verdict, kRateGood);
                accumulateDepthVerdict(verdict, kRateGood, residuals[k], words[k], t);
            }
        }
        return;
    }

    alignas(16) float residuals[4];
    alignas(16) int32_t words[4];
    alignas(16) uint32_t goodLanes[4];
    alignas(16) uint32_t hardLanes[4];
    alignas(16) uint32_t zeroLanes[4];
    alignas(16) uint32_t tinyLanes[4];
    vst1q_f32(residuals, vResidual);
    vst1q_s32(words, vWords);
    vst1q_u32(goodLanes, residualGood);
    vst1q_u32(hardLanes, hard);
    vst1q_u32(zeroLanes, zero);
    vst1q_u32(tinyLanes, tiny);

    for (int k = 0; k < 4; k++) {
        const float sample = samples[k];
        RateKind kind;
        if (!cadenceGood && sample != 0.f) {
            kind = kRateBadHard;
        } else if (zeroLanes[k] != 0) {
            kind = kRateUnknown;
        } else if (hardLanes[k] != 0) {
            kind = kRateBadHard;
        } else if (tinyLanes[k] != 0) {
            kind = kRateUnknown;
        } else if (goodLanes[k] != 0) {
            kind = kRateGood;
        } else {
            kind = kRateBadShape;
        }
        IOProcLaneClass lane{};
        lane.kind = kind;
        lane.sample = sample;
        lane.residual = residuals[k];
        lane.word = ((kind == kRateGood || kind == kRateUnknown) && hardLanes[k] == 0)
                        ? words[k]
                        : 0;
        if (lanesOut != nullptr) {
            lanesOut[k] = lane;
        }
        if (verdict != nullptr) {
            accumulateRateVerdict(verdict, lane.kind);
            accumulateDepthVerdict(verdict, lane.kind, lane.residual, lane.word, t);
        }
    }
}

static IOProcBlockVerdict classifyIOProcBlockNeon(
    const float* samples,
    int count,
    int cadenceGood,
    IOProcLaneClass* lanesOut,
    const QuantapGridThresholds& t) {
    IOProcBlockVerdict verdict{};
    if (samples == nullptr || count <= 0) return verdict;
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        classifyNeon4(samples + i, t, cadenceGood, lanesOut != nullptr ? lanesOut + i : nullptr, &verdict);
    }
    for (; i < count; i++) {
        IOProcLaneClass lane{};
        const float sample = samples[i];
        const float residual = sampleResidualOnly(sample);
        classifyIOProcLaneScalar(sample, residual, cadenceGood, t, &lane);
        if (lanesOut != nullptr) {
            lanesOut[i] = lane;
        }
        accumulateRateVerdict(&verdict, lane.kind);
        accumulateDepthVerdict(&verdict, lane.kind, residual, lane.word, t);
    }
    return verdict;
}

IOProcBlockVerdict classifyIOProcBlockScalar(
    const float* samples,
    int count,
    int cadenceGood,
    IOProcLaneClass* lanesOut) {
    IOProcBlockVerdict verdict{};
    if (samples == nullptr || count <= 0) return verdict;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    for (int i = 0; i < count; i++) {
        const float sample = samples[i];
        const float residual = sampleResidualOnly(sample);
        IOProcLaneClass lane{};
        classifyIOProcLaneScalar(sample, residual, cadenceGood, t, &lane);
        if (lanesOut != nullptr) {
            lanesOut[i] = lane;
        }
        accumulateRateVerdict(&verdict, lane.kind);
        accumulateDepthVerdict(&verdict, lane.kind, residual, lane.word, t);
    }
    return verdict;
}

void feedIOProcBlock(
    QuantapSlidingGrid* grid,
    const float* samples,
    int count,
    int cadenceGood,
    IOProcBlockVerdict* verdictOut,
    int useNeonClassify) {
    if (grid == nullptr || samples == nullptr || count <= 0) return;
    IOProcBlockVerdict totalVerdict{};
    IOProcLaneClass lanes[8];
    const QuantapGridThresholds t = useNeonClassify ? quantap_grid_thresholds() : QuantapGridThresholds{};
    int offset = 0;
    while (offset < count) {
        const int chunk = count - offset >= 8 ? 8 : count - offset;
        IOProcBlockVerdict chunkVerdict{};
        if (useNeonClassify) {
            chunkVerdict = classifyIOProcBlockNeon(
                samples + offset,
                chunk,
                cadenceGood,
                lanes,
                t);
        } else {
            chunkVerdict = classifyIOProcBlockScalar(
                samples + offset,
                chunk,
                cadenceGood,
                lanes);
        }
        applyBlockVerdict(grid, lanes, chunk, offset);
        totalVerdict.dyOff += chunkVerdict.dyOff;
        totalVerdict.dyGood += chunkVerdict.dyGood;
        totalVerdict.depthConsidered += chunkVerdict.depthConsidered;
        totalVerdict.padZeros += chunkVerdict.padZeros;
        totalVerdict.materialStrays += chunkVerdict.materialStrays;
        offset += chunk;
    }
    if (verdictOut != nullptr) {
        *verdictOut = totalVerdict;
    }
}

void feedChannelFloatContiguous(
    QuantapSlidingGrid* grid,
    const float* src,
    int frames,
    int cadenceGood) {
    if (grid == nullptr || src == nullptr || frames <= 0) return;
    feedIOProcBlock(grid, src, frames, cadenceGood, nullptr, 1);
}

void feedStereoFloatPlanarContiguous(
    QuantapSlidingGrid* grid,
    const float* left,
    const float* right,
    int frames,
    int cadenceGood) {
    if (grid == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    feedIOProcBlock(grid, left, frames, cadenceGood, nullptr, 1);
    feedIOProcBlock(grid, right, frames, cadenceGood, nullptr, 1);
}

/// Interleaved stereo LRLR…: same L-then-R order as planar contiguous.
/// `vld2` deinterleaves into classifyNeon4; scalar golden stays stride-2 feed.
void feedStereoFloatInterleavedContiguous(
    QuantapSlidingGrid* grid,
    const float* interleaved,
    int frames,
    int cadenceGood) {
    if (grid == nullptr || interleaved == nullptr || frames <= 0) return;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    IOProcLaneClass lanes[4];
    for (int chan = 0; chan < 2; chan++) {
        int i = 0;
        const int n4 = frames & ~3;
        for (; i < n4; i += 4) {
            const float32x4x2_t z = vld2q_f32(interleaved + i * 2);
            alignas(16) float samples[4];
            vst1q_f32(samples, z.val[chan]);
            IOProcBlockVerdict verdict{};
            classifyNeon4(samples, t, cadenceGood, lanes, &verdict);
            applyBlockVerdict(grid, lanes, 4, i);
        }
        for (; i < frames; i++) {
            grid->feedFrame = i;
            const float sample = interleaved[i * 2 + chan];
            const float residual = sampleResidualOnly(sample);
            feedOneFloatFused(grid, sample, residual, cadenceGood, &t);
        }
    }
}

void feedChannel(
    QuantapSlidingGrid* grid,
    const float* src,
    int stride,
    int frames,
    int cadenceGood,
    int isInteger) {
    if (grid == nullptr || src == nullptr || frames <= 0 || stride <= 0) return;
    if (!isInteger && stride == 1) {
        feedChannelFloatContiguous(grid, src, frames, cadenceGood);
        return;
    }
    if (isInteger && stride == 1) {
        const QuantapGridThresholds t = quantap_grid_thresholds();
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            const float32x4_t v = vld1q_f32(src + i);
            const float32x4_t s24 = vmulq_n_f32(v, t.scale24);
            const float32x4_t r24 = vrndnq_f32(s24);
            const float32x4_t vRes = vabdq_f32(s24, r24);
            const float32x4_t clipped =
                vminq_f32(vmaxq_f32(s24, vdupq_n_f32(-t.scale24)), vdupq_n_f32(t.maxInt24));
            const int32x4_t vWords = vcvtq_s32_f32(vrndnq_f32(clipped));
            const uint32x4_t nonFinite = vmvnq_u32(vceqq_f32(v, v));
            const uint32x4_t over = vcgtq_f32(vabsq_f32(v), vdupq_n_f32(1.f));
            const uint32x4_t hard = vorrq_u32(nonFinite, over);
            const uint32x4_t zero = vceqq_f32(v, vdupq_n_f32(0.f));
            const uint32x4_t exact = vceqq_f32(s24, r24);
            alignas(16) float residuals[4];
            alignas(16) int32_t words[4];
            alignas(16) uint32_t hardL[4];
            alignas(16) uint32_t zeroL[4];
            alignas(16) uint32_t exactL[4];
            vst1q_f32(residuals, vRes);
            vst1q_s32(words, vWords);
            vst1q_u32(hardL, hard);
            vst1q_u32(zeroL, zero);
            vst1q_u32(exactL, exact);
            for (int k = 0; k < 4; ++k) {
                grid->feedFrame = i + k;
                const float sample = src[i + k];
                RateKind kind;
                if (!cadenceGood && zeroL[k] == 0) {
                    kind = kRateBadHard;
                } else if (zeroL[k] != 0) {
                    kind = kRateUnknown;
                } else if (hardL[k] != 0) {
                    kind = kRateBadHard;
                } else if (exactL[k] != 0) {
                    kind = kRateGood;
                } else {
                    kind = kRateBadHard;
                }
                const int32_t w = ((kind == kRateGood || kind == kRateUnknown) && hardL[k] == 0) ? words[k] : 0;
                noteRateKindFused(grid, kind, sample, residuals[k], w);
            }
        }
        for (; i < frames; ++i) {
            grid->feedFrame = i;
            const float sample = src[i];
            RateKind kind = kRateUnknown;
            if (!cadenceGood && sample != 0.f) {
                kind = kRateBadHard;
            } else {
                const int rk = quantap_grid_sample_rate_kind_integer(sample);
                kind = rk == quantapGridSampleGood
                           ? kRateGood
                           : (rk == quantapGridSampleBad ? kRateBadHard : kRateUnknown);
            }
            noteRateKind(grid, kind, sample);
        }
        return;
    }
    for (int i = 0; i < frames; i++) {
        grid->feedFrame = i;
        const float sample = src[(ptrdiff_t)i * (ptrdiff_t)stride];
        RateKind kind = kRateUnknown;
        if (!cadenceGood && sample != 0.f) {
            kind = kRateBadHard;
        } else if (isInteger) {
            const int rk = quantap_grid_sample_rate_kind_integer(sample);
            kind = rk == quantapGridSampleGood ? kRateGood
                                               : (rk == quantapGridSampleBad ? kRateBadHard : kRateUnknown);
        } else {
            kind = classifyFloatRate(sample);
        }
        noteRateKind(grid, kind, sample);
    }
}

void classifyFloatKinds(
    const float* samples,
    int count,
    int* kindsOut) {
    if (samples == nullptr || kindsOut == nullptr || count <= 0) return;
    int i = 0;
    const int n8 = count & ~7;
    float residuals[8];
    for (; i < n8; i += 8) {
        residualsFloat8(samples + i, residuals);
        for (int k = 0; k < 8; k++) {
            const RateKind kind = classifyFloatRateWithResidual(
                samples[i + k],
                residuals[k]);
            kindsOut[i + k] = rateKindToGridSample(kind);
        }
    }
    for (; i < count; i++) {
        kindsOut[i] = rateKindToGridSample(
            classifyFloatRate(samples[i]));
    }
}
