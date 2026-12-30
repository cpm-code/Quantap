#include "TapGridBins.h"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"

#include <arm_neon.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

typedef float TapF8 __attribute__((vector_size(32)));
typedef int TapI8 __attribute__((vector_size(32)));

static TapF8 tapSplat8(float x) {
    const TapF8 v = {x, x, x, x, x, x, x, x};
    return v;
}

float quantap_tap_float_residual(float f, float scale) {
    if (!isfinite(f)) {
        return INFINITY;
    }
    const float x = f * scale;
    const float r = x - nearbyintf(x);
    return fabsf(r);
}

int32_t quantap_tap_recovered_int24(float f) {
    if (isnan(f)) {
        return 0;
    }
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float scaled = f * t.scale24;
    if (scaled <= -t.scale24) {
        return (int32_t)(-t.scale24);
    }
    if (scaled >= t.maxInt24) {
        return (int32_t)t.maxInt24;
    }
    return (int32_t)nearbyintf(scaled);
}

static int tapSum8(TapI8 ones) {
    return ones[0] + ones[1] + ones[2] + ones[3] + ones[4] + ones[5] + ones[6] + ones[7];
}

QuantapTapGridBins quantap_tap_grid_bins_count(
    const float* residual,
    int count,
    float hitHi,
    float quarterHi,
    float unitDyadic25Hi,
    float messyHi) {
    QuantapTapGridBins bins = {0, 0, 0, 0, 0};
    if (residual == nullptr || count <= 0) {
        return bins;
    }
    const TapF8 tHit = tapSplat8(hitHi);
    const TapF8 tQ = tapSplat8(quarterHi);
    const TapF8 tD = tapSplat8(unitDyadic25Hi);
    const TapF8 tM = tapSplat8(messyHi);
    TapI8 acc0 = {0, 0, 0, 0, 0, 0, 0, 0};
    TapI8 acc1 = {0, 0, 0, 0, 0, 0, 0, 0};
    TapI8 acc2 = {0, 0, 0, 0, 0, 0, 0, 0};
    TapI8 acc3 = {0, 0, 0, 0, 0, 0, 0, 0};
    int i = 0;
    const int n8 = count & ~7;
    for (; i < n8; i += 8) {
        TapF8 v;
        memcpy(&v, residual + i, sizeof(v));
        acc0 -= (TapI8)(v < tHit);
        acc1 -= (TapI8)(v < tQ);
        acc2 -= (TapI8)(v < tD);
        acc3 -= (TapI8)(v < tM);
    }
    const int c0 = tapSum8(acc0);
    const int c1 = tapSum8(acc1);
    const int c2 = tapSum8(acc2);
    const int c3 = tapSum8(acc3);
    bins.hit += c0;
    bins.quarter += c1 - c0;
    bins.unitDyadic25 += c2 - c1;
    bins.messy += c3 - c2;
    bins.half += n8 - c3;
    for (; i < count; i++) {
        const float r = residual[i];
        if (r < hitHi) {
            bins.hit++;
        } else if (r < quarterHi) {
            bins.quarter++;
        } else if (r < unitDyadic25Hi) {
            bins.unitDyadic25++;
        } else if (r < messyHi) {
            bins.messy++;
        } else {
            bins.half++;
        }
    }
    return bins;
}

void quantap_tap_lsb_zero_stats(
    const int32_t* fixed,
    const float* residual,
    int count,
    float maxMeanResidual,
    intptr_t* bins256,
    int* zeros,
    int* material,
    int* considered) {
    int z = 0;
    int mat = 0;
    int n = 0;
    if (fixed == nullptr || residual == nullptr || bins256 == nullptr || count <= 0) {
        if (zeros) {
            *zeros = 0;
        }
        if (material) {
            *material = 0;
        }
        if (considered) {
            *considered = 0;
        }
        return;
    }
    memset(bins256, 0, 256 * sizeof(*bins256));
    for (int i = 0; i < count; i++) {
        const int32_t i24 = fixed[i];
        const int c = quantap_lsb_class(i24, residual[i], maxMeanResidual);
        n++;
        if (c == quantapLSBZero) {
            z++;
        } else if (c == quantapLSBMaterial) {
            mat++;
            bins256[i24 & 0xFF]++;
        }
    }
    if (zeros) *zeros = z;
    if (material) *material = mat;
    if (considered) *considered = n;
}

static float tapWeakestMiss(const double* bestE, int slots) {
    float weakest = (float)bestE[0];
    for (int s = 1; s < slots; s++) {
        const float e = (float)bestE[s];
        if (e < weakest) {
            weakest = e;
        }
    }
    return weakest;
}

void quantap_tap_collect_worst_misses(
    const float* residual,
    const int32_t* fixed,
    const float* floats,
    int stride,
    int count,
    int planar,
    int channel,
    int channels,
    float* bestF,
    int32_t* bestW,
    double* bestE,
    intptr_t* bestFr,
    intptr_t* bestCh,
    int slots) {
    if (residual == nullptr || fixed == nullptr || floats == nullptr || bestF == nullptr || bestW == nullptr || bestE == nullptr || bestFr == nullptr || bestCh == nullptr || count <= 0 || stride <= 0 || slots <= 0) {
        return;
    }
    float weakest = tapWeakestMiss(bestE, slots);
    const int chCount = channels > 1 ? channels : 1;
    for (int i = 0; i < count; i++) {
        const float r = residual[i];
        if (!(r > 0) || !(r > weakest)) {
            continue;
        }
        int slot = 0;
        double w = bestE[0];
        for (int s = 1; s < slots; s++) {
            if (bestE[s] < w) {
                w = bestE[s];
                slot = s;
            }
        }
        bestF[slot] = floats[i * stride];
        bestW[slot] = fixed[i];
        bestE[slot] = (double)r;
        if (planar) {
            bestFr[slot] = i;
            bestCh[slot] = channel;
        } else {
            bestFr[slot] = i / chCount;
            bestCh[slot] = i % chCount;
        }
        weakest = tapWeakestMiss(bestE, slots);
    }
}

static double tapAbsFloatResidual(float f) {
    return (double)quantap_tap_float_residual(f, quantap::pcm::kInt24FullScaleF);
}

void quantap_tap_collect_worst_material_lsb(
    const int32_t* fixed,
    const float* floats,
    int stride,
    int count,
    int planar,
    int channel,
    int channels,
    float* bestF,
    int32_t* bestW,
    double* bestE,
    intptr_t* bestFr,
    intptr_t* bestCh,
    intptr_t* bestLSB,
    int slots) {
    if (fixed == nullptr || floats == nullptr || bestF == nullptr || bestW == nullptr || bestE == nullptr || bestFr == nullptr || bestCh == nullptr || bestLSB == nullptr || count <= 0 || stride <= 0 || slots <= 0) {
        return;
    }
    intptr_t weakest = bestLSB[0];
    for (int s = 1; s < slots; s++) {
        if (bestLSB[s] < weakest) {
            weakest = bestLSB[s];
        }
    }
    const int chCount = channels > 1 ? channels : 1;
    const float maxResidual = quantap_grid_thresholds().maxMeanResidual;
    for (int i = 0; i < count; i++) {
        const int32_t i24 = fixed[i];
        const int lsb = (int)(i24 & 0xFF);
        if (lsb <= weakest) {
            continue;
        }
        const float r = (float)tapAbsFloatResidual(floats[i * stride]);
        if (quantap_lsb_class(i24, r, maxResidual) != quantapLSBMaterial) {
            continue;
        }
        int slot = 0;
        intptr_t w = bestLSB[0];
        for (int s = 1; s < slots; s++) {
            if (bestLSB[s] < w) {
                w = bestLSB[s];
                slot = s;
            }
        }
        const float f = floats[i * stride];
        bestF[slot] = f;
        bestW[slot] = i24;
        bestE[slot] = tapAbsFloatResidual(f);
        bestFr[slot] = planar ? i : i / chCount;
        bestCh[slot] = planar ? channel : i % chCount;
        bestLSB[slot] = lsb;
        weakest = bestLSB[0];
        for (int s = 1; s < slots; s++) {
            if (bestLSB[s] < weakest) {
                weakest = bestLSB[s];
            }
        }
    }
}
