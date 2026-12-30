#include "AudioDeadlinePolicy.h"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"
#include "TapGridBins.h"

#include <Accelerate/Accelerate.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

int quantap_tap_read_quantum(double liveHz) {
    double hz = liveHz;
    const double floorHz = quantap_pcm_min_rate();
    if (!isfinite(hz) || hz < floorHz) hz = floorHz;
    int raw = (int)llround(hz * 0.010);
    int frames = 512;
    while (frames < raw && frames < 4096) frames *= 2;
    return frames;
}

int quantap_grid_depth_window_frames(double liveHz) {
    return (int)quantapDepthWindowIOProcs * quantap_tap_read_quantum(liveHz);
}

int quantap_grid_depth_window_reached(int frames, double liveHz) {
    const int q = quantap_tap_read_quantum(liveHz);
    if (q < 1 || frames <= 0) return 0;
    const int aligned = (frames / q) * q;
    return aligned >= quantap_grid_depth_window_frames(liveHz);
}

static int quantap_tap_rate_key(double liveHz) {
    if (!isfinite(liveHz) || liveHz < quantap_pcm_min_rate()) return 0;
    const long long key = llround(liveHz);
    if (key < 1 || key > 2000000000LL) return 0;
    return (int)key;
}

int quantap_grid_note_rate_hop(int* rateKey, double liveHz) {
    if (rateKey == nullptr) return 0;
    const int key = quantap_tap_rate_key(liveHz);
    if (key == 0) return 0;
    const int prev = *rateKey;
    *rateKey = key;
    return prev != 0 && prev != key;
}

QuantapGridThresholds quantap_grid_thresholds(void) {
    QuantapGridThresholds t;
    t.maxMeanResidual = 0.12f;
    t.minShapeUnitDyadicMass = 0.90f;
    t.maxShapeMessy = 0.08f;
    t.maxVolumeMean = 0.24f;
    t.maxBimodalMean = 0.20f;
    t.maxHotChorusMean = 0.23f;
    t.minHotChorusMass = 0.95f;
    t.maxHotChorusMessy = 0.08f;
    t.minBimodalHitRate = 0.50f;
    t.minBimodalMass = 0.80f;
    t.maxBimodalMessy = 0.20f;
    t.residualQuarterHi = 0.1875f;
    t.residualUnitDyadic25Hi = 0.3125f;
    t.minHalfResidual = 0.45f;
    t.minPadRateForScaled16 = 0.95f;
    t.scale24 = quantap::pcm::kInt24FullScaleF;
    t.maxInt24 = quantap::pcm::kInt24MaxF;
    t.scale16 = quantap::pcm::kInt16FullScaleF;
    t.maxInt16 = quantap::pcm::kInt16MaxF;
    t.windowFrames = quantapDepthWindowFrames;
    t.confirmWindows = 2;
    t.confirmMinConsidered = quantapDepthWindowFrames / 2;
    t.useShapeGridVote = 1;
    return t;
}

static int gridBinsOnUnitDyadic(const QuantapTapGridBins* bins, int count) {
    if (bins == nullptr || count <= 0) {
        return 0;
    }
    if (bins->messy > 0) {
        return 0;
    }
    const int unitDyadic = bins->hit + bins->quarter + bins->unitDyadic25 + bins->half;
    return unitDyadic == count;
}

int quantap_grid_window_on_unit_dyadic(
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate) {
    if (messyRate > 0.f) {
        return 0;
    }
    const float unitDyadic = hitRate + quarterRate + unitDyadic25Rate + halfRate;
    return unitDyadic >= 1.f;
}

int quantap_grid_float_pcm_unit_dyadic_pass(
    const float* buffer,
    int stride,
    const float* residual,
    int count) {
    if (residual == nullptr || count <= 16) {
        return 0;
    }
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const QuantapTapGridBins bins = quantap_tap_grid_bins_count(
        residual,
        count,
        t.maxMeanResidual,
        t.residualQuarterHi,
        t.residualUnitDyadic25Hi,
        t.minHalfResidual);
    if (!gridBinsOnUnitDyadic(&bins, count)) {
        return 0;
    }
    if (buffer != nullptr && stride > 0) {
        const float first = buffer[0];
        int constant = 1;
        for (int i = 1; i < count; i++) {
            if (buffer[i * stride] != first) {
                constant = 0;
                break;
            }
        }
        if (constant) {
            float meanBest = 0;
            vDSP_meanv(residual, 1, &meanBest, (vDSP_Length)count);
            if (meanBest >= t.maxVolumeMean) {
                return 0;
            }
        }
    }
    return 1;
}

int quantap_grid_bimodal(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    if (!(meanBest >= t.maxMeanResidual)) {
        return 0;
    }
    const float near = hitRate + quarterRate + unitDyadic25Rate;
    const float unitDyadic = near + halfRate;
    if (meanBest < t.maxBimodalMean) {
        return near >= t.minBimodalHitRate && unitDyadic >= t.minBimodalMass && messyRate < t.maxBimodalMessy;
    }
    return meanBest < t.maxHotChorusMean && near >= t.minBimodalHitRate && unitDyadic >= t.minHotChorusMass && messyRate < t.maxHotChorusMessy;
}

int quantap_grid_on_window(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    // Sliding-grid veto: one residual in [unitDyadic25Hi, minHalf) is Off.
    // A window mean under 0.12, or a messy fraction under 8%, must not hide it.
    if (messyRate > 0.f) {
        return 0;
    }
    if (meanBest < t.maxMeanResidual) {
        return 1;
    }
    if (t.useShapeGridVote) {
        if (meanBest >= t.maxVolumeMean) {
            return 0;
        }
        const float unitDyadic = hitRate + quarterRate + unitDyadic25Rate + halfRate;
        return unitDyadic >= t.minShapeUnitDyadicMass;
    }
    return quantap_grid_bimodal(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate);
}

static int gridKindSilenceLike(int kind) {
    return kind == quantapGridEmpty || kind == quantapGridSilence;
}

void quantap_grid_merge(QuantapGridVerdict* dst, const QuantapGridVerdict* other) {
    if (dst == nullptr || other == nullptr) {
        return;
    }
    if (gridKindSilenceLike(dst->kind)) {
        *dst = *other;
        return;
    }
    if (gridKindSilenceLike(other->kind)) {
        return;
    }
    if (dst->kind == quantapGridTooQuiet) {
        *dst = *other;
        return;
    }
    if (other->kind == quantapGridTooQuiet) {
        return;
    }
    const int off = dst->kind == quantapGridOff || other->kind == quantapGridOff;
    const int zeros = dst->padZeros + other->padZeros;
    const int considered = dst->padConsidered + other->padConsidered;
    const int material = dst->padMaterialStrays + other->padMaterialStrays;
    float pad = 0;
    if (off || considered <= 16) {
        pad = 0;
    } else if (zeros == considered) {
        pad = 1;
    } else {
        pad = (float)zeros / (float)considered;
    }
    const int nSelf = dst->samples > 1 ? dst->samples : 1;
    const int nOther = other->samples > 1 ? other->samples : 1;
    const float nAll = (float)(nSelf + nOther);
    const float wSelf = (float)nSelf;
    const float wOther = (float)nOther;
    const float blendedHit = (dst->hitRate * wSelf + other->hitRate * wOther) / nAll;
    const float blendedQuarter = (dst->quarterRate * wSelf + other->quarterRate * wOther) / nAll;
    const float blended25 = (dst->unitDyadic25Rate * wSelf + other->unitDyadic25Rate * wOther) / nAll;
    const float blendedMessy = (dst->messyRate * wSelf + other->messyRate * wOther) / nAll;
    const float blendedHalf = (dst->halfRate * wSelf + other->halfRate * wOther) / nAll;
    dst->kind = off ? quantapGridOff : quantapGridOn;
    if (other->samples > dst->samples) {
        dst->samples = other->samples;
    }
    if (other->maxStandard > dst->maxStandard) {
        dst->maxStandard = other->maxStandard;
    }
    if (other->meanBest > dst->meanBest) {
        dst->meanBest = other->meanBest;
    }
    dst->padRate = pad;
    dst->padZeros = zeros;
    dst->padConsidered = considered;
    dst->padMaterialStrays = material;
    dst->lsbValid = 0;
    dst->tapBitDepth = off ? 24 : (material == 0 ? 16 : 24);
    dst->hitRate = blendedHit;
    dst->quarterRate = blendedQuarter;
    dst->unitDyadic25Rate = blended25;
    dst->messyRate = blendedMessy;
    dst->halfRate = blendedHalf;
    if (off) {
        dst->floatPCMUnitDyadic = 0;
    } else {
        dst->floatPCMUnitDyadic = dst->floatPCMUnitDyadic && other->floatPCMUnitDyadic;
    }
}

void quantap_grid_accumulate(QuantapGridVerdict* dst, const QuantapGridVerdict* other) {
    if (dst == nullptr || other == nullptr) {
        return;
    }
    if (dst->samples == 0) {
        *dst = *other;
        return;
    }
    if (other->samples == 0) {
        return;
    }
    const int total = dst->samples + other->samples;
    const float wSelf = (float)dst->samples / (float)total;
    const float wOther = (float)other->samples / (float)total;
    const int zeros = dst->padZeros + other->padZeros;
    const int considered = dst->padConsidered + other->padConsidered;
    const int material = dst->padMaterialStrays + other->padMaterialStrays;
    dst->samples = total;
    dst->examined = total;
    if (other->maxStandard > dst->maxStandard) {
        dst->maxStandard = other->maxStandard;
    }
    dst->meanBest = dst->meanBest * wSelf + other->meanBest * wOther;
    dst->hitRate = dst->hitRate * wSelf + other->hitRate * wOther;
    dst->quarterRate = dst->quarterRate * wSelf + other->quarterRate * wOther;
    dst->unitDyadic25Rate =
        dst->unitDyadic25Rate * wSelf + other->unitDyadic25Rate * wOther;
    dst->messyRate = dst->messyRate * wSelf + other->messyRate * wOther;
    dst->halfRate = dst->halfRate * wSelf + other->halfRate * wOther;
    dst->floatPCMUnitDyadic =
        (dst->floatPCMUnitDyadic != 0 || other->floatPCMUnitDyadic != 0) ? 1 : 0;
    // Vote on the blended window, not an OR of per-callback kinds, because the merge differs.
    int on = 0;
    if (dst->floatPCMUnitDyadic != 0) {
        on = 1;
    } else {
        on = quantap_grid_on_window(
            dst->meanBest,
            dst->hitRate,
            dst->quarterRate,
            dst->unitDyadic25Rate,
            dst->messyRate,
            dst->halfRate);
    }
    const int off = !on;
    float pad = 0.f;
    if (off || considered <= 16) {
        pad = 0.f;
    } else if (zeros == considered) {
        pad = 1.f;
    } else {
        pad = (float)zeros / (float)considered;
    }
    dst->kind = off ? quantapGridOff : quantapGridOn;
    dst->padRate = pad;
    dst->padZeros = zeros;
    dst->padConsidered = considered;
    dst->padMaterialStrays = material;
    dst->lsbValid = 0;
    dst->tapBitDepth = off ? 24 : (material == 0 ? 16 : 24);
}

int quantap_silence_fold(int* acc, int isSilence, int samples, int windowFrames) {
    if (acc == nullptr) {
        return 0;
    }
    if (!isSilence) {
        *acc = 0;
        return 0;
    }
    if (samples > 0) {
        *acc += samples;
    }
    if (windowFrames > 0 && *acc >= windowFrames) {
        *acc = 0;
        return 1;
    }
    return 0;
}
