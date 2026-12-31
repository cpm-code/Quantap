#include "TapGridBins.h"
#include "AudioDeadlinePolicy.h"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"

#include <Accelerate/Accelerate.h>
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

void quantap_grid_probe(
    const float* buffer,
    int stride,
    int count,
    int havePeak,
    float knownPeak,
    int isFloatTap,
    float* scaled,
    float* rounded,
    float* residual,
    int32_t* fixed,
    intptr_t* lsbBins,
    int capacity,
    QuantapGridVerdict* out) {
    if (out == nullptr) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->kind = quantapGridSilence;
    out->tapBitDepth = 24;
    const uint64_t probeStart = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    int n = count < capacity ? count : capacity;
    if (buffer == nullptr || n <= 0 || stride <= 0 || capacity <= 0) {
        out->probeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - probeStart;
        return;
    }
    out->examined = n;
    float peak = 0;
    if (havePeak) {
        peak = knownPeak;
    } else {
        vDSP_maxmgv(buffer, (vDSP_Stride)stride, &peak, (vDSP_Length)n);
    }
    if (peak <= 0) {
        out->probeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - probeStart;
        return;
    }
    const QuantapGridThresholds t = quantap_grid_thresholds();
    if (!(peak > 1.f / t.scale16)) {
        out->kind = quantapGridTooQuiet;
        out->probeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - probeStart;
        return;
    }
    if (scaled == nullptr || rounded == nullptr || residual == nullptr || fixed == nullptr) {
        out->kind = quantapGridEmpty;
        out->probeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - probeStart;
        return;
    }
    const uint64_t residualStart = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const float scale = t.scale24;
    const float lo = -t.scale24;
    const float hi = t.maxInt24;
    const float hitHi = t.maxMeanResidual;
    const float quarterHi = t.residualQuarterHi;
    const float unitDyadic25Hi = t.residualUnitDyadic25Hi;
    const float messyHi = t.minHalfResidual;

    // Keep 1-pass NEON: fuses 7 vDSP calls + histogram loop and accumulates meanBest in float64.
    const float32x4_t vScale = vdupq_n_f32(scale);
    const float32x4_t vLo = vdupq_n_f32(lo);
    const float32x4_t vHi = vdupq_n_f32(hi);
    const float32x4_t vHit = vdupq_n_f32(hitHi);
    const float32x4_t vQ = vdupq_n_f32(quarterHi);
    const float32x4_t vD = vdupq_n_f32(unitDyadic25Hi);
    const float32x4_t vM = vdupq_n_f32(messyHi);

    uint32x4_t accHit = vdupq_n_u32(0);
    uint32x4_t accQ = vdupq_n_u32(0);
    uint32x4_t accD = vdupq_n_u32(0);
    uint32x4_t accM = vdupq_n_u32(0);
    float64x2_t sumLo = vdupq_n_f64(0.0);
    float64x2_t sumHi = vdupq_n_f64(0.0);
    float32x4_t vMax = vdupq_n_f32(0.0f);

    int i = 0;
    const int n4 = n & ~3;
    const float32x4_t vZero = vdupq_n_f32(0.0f);
    auto processVec = [&](float32x4_t x, int idx) {
        const float32x4_t s = vmulq_f32(x, vScale);
        const float32x4_t r = vrndnq_f32(s);
        const float32x4_t res = vabdq_f32(s, r);
        vst1q_f32(residual + idx, res);
        const float32x4_t clamped = vbslq_f32(vceqq_f32(s, s), vminq_f32(vHi, vmaxq_f32(vLo, s)), vZero);
        vst1q_s32(fixed + idx, vcvtnq_s32_f32(clamped));
        sumLo = vaddq_f64(sumLo, vcvt_f64_f32(vget_low_f32(res)));
        sumHi = vaddq_f64(sumHi, vcvt_high_f64_f32(res));
        vMax = vmaxq_f32(vMax, res);
        accHit = vsubq_u32(accHit, vcltq_f32(res, vHit));
        accQ = vsubq_u32(accQ, vcltq_f32(res, vQ));
        accD = vsubq_u32(accD, vcltq_f32(res, vD));
        accM = vsubq_u32(accM, vcltq_f32(res, vM));
    };
    if (stride == 1) {
        for (; i < n4; i += 4) {
            processVec(vld1q_f32(buffer + i), i);
        }
    } else if (stride == 2) {
        for (; i < n4; i += 4) {
            processVec(vld2q_f32(buffer + static_cast<size_t>(i) * 2).val[0], i);
        }
    } else {
        for (; i < n4; i += 4) {
            const float32x4_t x = {
                buffer[static_cast<size_t>(i) * static_cast<size_t>(stride)],
                buffer[static_cast<size_t>(i + 1) * static_cast<size_t>(stride)],
                buffer[static_cast<size_t>(i + 2) * static_cast<size_t>(stride)],
                buffer[static_cast<size_t>(i + 3) * static_cast<size_t>(stride)],
            };
            processVec(x, i);
        }
    }
    const int c0 = static_cast<int>(vaddvq_u32(accHit));
    const int c1 = static_cast<int>(vaddvq_u32(accQ));
    const int c2 = static_cast<int>(vaddvq_u32(accD));
    const int c3 = static_cast<int>(vaddvq_u32(accM));
    QuantapTapGridBins bins = {c0, c1 - c0, c2 - c1, c3 - c2, n4 - c3};
    const float64x2_t sumPair = vaddq_f64(sumLo, sumHi);
    double sum = vgetq_lane_f64(sumPair, 0) + vgetq_lane_f64(sumPair, 1);
    float maxStandard = vmaxvq_f32(vMax);
    for (; i < n; ++i) {
        const float s = buffer[static_cast<size_t>(i) * static_cast<size_t>(stride)] * scale;
        const float res = std::fabs(s - std::nearbyintf(s));
        residual[i] = res;
        const float clamped = std::fmin(std::fmax(s, lo), hi);
        fixed[i] = std::isnan(clamped) ? 0 : static_cast<int32_t>(std::nearbyintf(clamped));
        sum += static_cast<double>(res);
        if (res > maxStandard) maxStandard = res;
        if (res < hitHi) {
            bins.hit++;
        } else if (res < quarterHi) {
            bins.quarter++;
        } else if (res < unitDyadic25Hi) {
            bins.unitDyadic25++;
        } else if (res < messyHi) {
            bins.messy++;
        } else {
            bins.half++;
        }
    }
    const float meanBest = static_cast<float>(sum / static_cast<double>(n));
    out->residualNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - residualStart;
    const float nf = (float)n;
    const float hitRate = (float)bins.hit / nf;
    const float quarterRate = (float)bins.quarter / nf;
    const float unitDyadic25Rate = (float)bins.unitDyadic25 / nf;
    const float messyRate = (float)bins.messy / nf;
    const float halfRate = (float)bins.half / nf;
    int onGrid = quantap_grid_on_window(
        meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate);
    int floatPCMUnitDyadic = 0;
    const int onUnitDyadic = isFloatTap
                                 ? quantap_grid_window_on_unit_dyadic(hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate)
                                 : 0;
    if (!onGrid && onUnitDyadic) {
        if (quantap_grid_float_pcm_unit_dyadic_pass(buffer, stride, residual, n)) {
            onGrid = 1;
            floatPCMUnitDyadic = 1;
        }
    }
    const uint64_t lsbStart = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    int zeros = 0;
    int material = 0;
    int considered = 0;
    if (onGrid && lsbBins != nullptr) {
        quantap_tap_lsb_zero_stats(fixed, residual, n, t.maxMeanResidual, lsbBins, &zeros, &material, &considered);
    }
    out->lsbNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - lsbStart;
    const int lsbOk = onGrid && considered > 16;
    float padRate = 0;
    if (lsbOk) {
        padRate = zeros == considered ? 1.f : (float)zeros / (float)considered;
    }
    out->kind = onGrid ? quantapGridOn : quantapGridOff;
    out->samples = n;
    out->maxStandard = maxStandard;
    out->meanBest = meanBest;
    out->padRate = lsbOk ? padRate : 0;
    out->padZeros = lsbOk ? zeros : 0;
    out->padConsidered = lsbOk ? considered : 0;
    out->padMaterialStrays = lsbOk ? material : 0;
    out->lsbValid = lsbOk ? 1 : 0;
    // A short on-grid window has no pad stats. Depth stays 16 until a material LSByte is counted.
    out->tapBitDepth = (onGrid && out->padMaterialStrays == 0) ? 16 : 24;
    out->hitRate = hitRate;
    out->quarterRate = quarterRate;
    out->unitDyadic25Rate = unitDyadic25Rate;
    out->messyRate = messyRate;
    out->halfRate = halfRate;
    out->floatPCMUnitDyadic = floatPCMUnitDyadic;
    out->probeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - probeStart;
}

void quantap_synthetic_lfsr16(int count, uint16_t seed, int16_t* out) {
    if (out == nullptr || count <= 0) return;
    uint16_t state = seed == 0 ? 1u : seed;
    for (int i = 0; i < count; i++) {
        uint16_t bit = (state ^ (state >> 1) ^ (state >> 3) ^ (state >> 12)) & 1u;
        state = (uint16_t)((state >> 1) | (bit << 15));
        out[i] = (int16_t)state;
    }
}

void quantap_synthetic_lfsr24(int count, uint32_t seed, int32_t* out) {
    if (out == nullptr || count <= 0) return;
    uint32_t state = seed & 0x00FFFFFFu;
    if (state == 0) state = 1u;
    for (int i = 0; i < count; i++) {
        uint32_t bit = (state ^ (state >> 1) ^ (state >> 2) ^ (state >> 7)) & 1u;
        state = ((state >> 1) | (bit << 23)) & 0x00FFFFFFu;
        int32_t v = (int32_t)state;
        if (v & 0x00800000) v |= ~0x00FFFFFF;
        out[i] = v;
    }
}

void quantap_synthetic_lfsr32(int count, uint32_t seed, int32_t* out) {
    if (out == nullptr || count <= 0) return;
    uint32_t state = seed == 0 ? 1u : seed;
    for (int i = 0; i < count; i++) {
        uint32_t bit = (state ^ (state >> 10) ^ (state >> 30) ^ (state >> 31)) & 1u;
        state = (state >> 1) | (bit << 31);
        out[i] = (int32_t)state;
    }
}

int quantap_synthetic_rme_cycle(int depthBits, int altSeed, int32_t* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    int n = 0;
    if (depthBits <= 16) {
        const int32_t hdr[] = {
            quantap::pcm::kInt16Max, quantap::pcm::kInt16Min, 1, -1, 0, 256,
            quantap::pcm::kInt16Max, -quantap::pcm::kInt16Max};
        for (int i = 0; i < 8 && n < cap; i++) out[n++] = hdr[i];
        for (int b = 0; b < 15; b++) {
            if (n < cap) out[n++] = (int32_t)(1 << b);
            if (n < cap) out[n++] = -(int32_t)(1 << b);
        }
        int16_t lfsr[256];
        quantap_synthetic_lfsr16(256, altSeed ? 0xBEEFu : 0xACE1u, lfsr);
        for (int i = 0; i < 256 && n < cap; i++) out[n++] = (int32_t)lfsr[i];
    } else if (depthBits >= 32) {
        const int32_t hdr[] = {
            quantap::pcm::kInt32Max, quantap::pcm::kInt32Min, 1, -1, 0,
            0x00000001, 0x00000080, 0x0000FF00, 0x00FF0000, 0x12345678};
        for (int i = 0; i < 10 && n < cap; i++) out[n++] = hdr[i];
        for (int b = 0; b < 31 && n < cap; b++) out[n++] = (int32_t)(1u << b);
        int rem = cap - n < 512 ? cap - n : 512;
        if (rem > 0) {
            quantap_synthetic_lfsr32(rem, altSeed ? 0xDEADBEEFu : 0xACE1C0DEu, out + n);
            n += rem;
        }
    } else {
        const int32_t hdr[] = {
            quantap::pcm::kInt24Max, quantap::pcm::kInt24Min, 1, -1, 0,
            0x000001, 0x000080, 0x0000FF, 0x000100, 0x008000, 0x123456};
        for (int i = 0; i < 11 && n < cap; i++) out[n++] = hdr[i];
        for (int b = 0; b < 23 && n < cap; b++) out[n++] = (int32_t)(1 << b);
        int rem = cap - n < 512 ? cap - n : 512;
        if (rem > 0) {
            quantap_synthetic_lfsr24(rem, altSeed ? 0xBEEFC3u : 0xACE1C3u, out + n);
            n += rem;
        }
    }
    return n;
}

void quantap_synthetic_store_packed(int32_t code, int depthBits, uint8_t* dest) {
    if (dest == nullptr) return;
    if (depthBits <= 16) {
        int32_t c = code < quantap::pcm::kInt16Min
                        ? quantap::pcm::kInt16Min
                        : (code > quantap::pcm::kInt16Max ? quantap::pcm::kInt16Max : code);
        uint16_t u = (uint16_t)(int16_t)c;
        dest[0] = (uint8_t)u;
        dest[1] = (uint8_t)(u >> 8);
    } else if (depthBits >= 32) {
        uint32_t u = (uint32_t)code;
        dest[0] = (uint8_t)u;
        dest[1] = (uint8_t)(u >> 8);
        dest[2] = (uint8_t)(u >> 16);
        dest[3] = (uint8_t)(u >> 24);
    } else {
        uint32_t u = ((uint32_t)code) & 0x00FFFFFFu;
        dest[0] = (uint8_t)u;
        dest[1] = (uint8_t)(u >> 8);
        dest[2] = (uint8_t)(u >> 16);
    }
}

void quantap_synthetic_fill_packed(
    const int32_t* cycleL,
    int countL,
    const int32_t* cycleR,
    int countR,
    int decorrelated,
    int depthBits,
    int frames,
    int* cursor,
    uint8_t* out) {
    if (!cycleL || countL <= 0 || !cycleR || countR <= 0 || !cursor || !out || frames <= 0) return;
    int bpp = depthBits <= 16 ? 2 : (depthBits >= 32 ? 4 : 3);
    uint32_t curL = (uint32_t)(*cursor % countL);
    if (*cursor < 0 && (*cursor % countL) != 0) curL = (uint32_t)((*cursor % countL) + countL);
    uint32_t curR = (uint32_t)(*cursor % countR);
    if (*cursor < 0 && (*cursor % countR) != 0) curR = (uint32_t)((*cursor % countR) + countR);
    uint8_t* p = out;
    int i = 0;
    for (; i < frames;) {
        int idxL = (int)curL;
        int idxR = decorrelated ? (int)curR : idxL;
        if (i + 4 <= frames && idxL + 4 <= countL && (!decorrelated || idxR + 4 <= countR)) {
            if (depthBits <= 16) {
                int16x4x2_t lr16;
                lr16.val[0] = vqmovn_s32(vld1q_s32(cycleL + idxL));
                lr16.val[1] = decorrelated ? vqmovn_s32(vld1q_s32(cycleR + idxR)) : lr16.val[0];
                int16_t tmp[8];
                vst2_s16(tmp, lr16);
                std::memcpy(p, tmp, sizeof(tmp));
                p += 16;
                curL = (curL + 4u) % (uint32_t)countL;
                curR = (curR + 4u) % (uint32_t)countR;
                i += 4;
                continue;
            } else if (depthBits >= 32) {
                int32x4x2_t lr32;
                lr32.val[0] = vld1q_s32(cycleL + idxL);
                lr32.val[1] = decorrelated ? vld1q_s32(cycleR + idxR) : lr32.val[0];
                int32_t tmp[8];
                vst2q_s32(tmp, lr32);
                std::memcpy(p, tmp, sizeof(tmp));
                p += 32;
                curL = (curL + 4u) % (uint32_t)countL;
                curR = (curR + 4u) % (uint32_t)countR;
                i += 4;
                continue;
            }
        }
        int32_t left = cycleL[idxL];
        int32_t right = decorrelated ? cycleR[idxR] : left;
        curL = (curL + 1u) % (uint32_t)countL;
        curR = (curR + 1u) % (uint32_t)countR;
        i++;
        quantap_synthetic_store_packed(left, depthBits, p);
        p += bpp;
        quantap_synthetic_store_packed(right, depthBits, p);
        p += bpp;
    }
    *cursor = (int)curL;
}

const char* quantap_grid_off_why(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate,
    int isFloatTap,
    int floatPCMUnitDyadic) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float near = hitRate + quarterRate + unitDyadic25Rate;
    const float unitDyadic = near + halfRate;
    const int onUnitDyadic = quantap_grid_window_on_unit_dyadic(
        hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate);
    if (t.useShapeGridVote) {
        if (isFloatTap && !floatPCMUnitDyadic && !onUnitDyadic) {
            return messyRate >= t.maxShapeMessy ? "mess" : "unit-dyadic";
        }
        if (meanBest >= t.maxVolumeMean) return "vol";
        if (messyRate >= t.maxShapeMessy) return "mess";
        if (unitDyadic < t.minShapeUnitDyadicMass) return "unit-dyadic";
        return "shape";
    }
    if (meanBest >= t.maxHotChorusMean) return "vol";
    if (meanBest >= t.maxBimodalMean) {
        if (messyRate >= t.maxHotChorusMessy) return "mess";
        if (unitDyadic < t.minHotChorusMass) return "unit-dyadic";
        if (near < t.minBimodalHitRate) return "near";
        return "hot";
    }
    if (messyRate >= t.maxBimodalMessy) return "mess";
    if (near < t.minBimodalHitRate) return "near";
    if (unitDyadic < t.minBimodalMass) return "unit-dyadic";
    return "mean";
}
