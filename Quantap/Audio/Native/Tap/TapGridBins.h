#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

float quantap_tap_float_residual(float f, float scale);

int32_t quantap_tap_recovered_int24(float f);

typedef struct {
    int hit;
    int quarter;
    int unitDyadic25;
    int messy;
    int half;
} QuantapTapGridBins;

QuantapTapGridBins quantap_tap_grid_bins_count(
    const float* _Nonnull residual,
    int count,
    float hitHi,
    float quarterHi,
    float unitDyadic25Hi,
    float messyHi);

enum {
    quantapLSBZero = 0,
    quantapLSBUlp = 1,
    quantapLSBMaterial = 2
};

/// Depth LSB class: 00 = pad zero, 01/02/FE/FF = ULP, else (and off-grid/NaN) = material.
static inline int quantap_lsb_class(int32_t i24, float residual, float maxResidual) {
    if (!(residual < maxResidual)) {
        return quantapLSBMaterial;
    }
    const int lsb = (int)(i24 & 0xFF);
    if (lsb == 0) {
        return quantapLSBZero;
    }
    return (lsb <= 2 || lsb >= 0xFE) ? quantapLSBUlp : quantapLSBMaterial;
}

void quantap_tap_lsb_zero_stats(
    const int32_t* _Nonnull fixed,
    const float* _Nonnull residual,
    int count,
    float maxMeanResidual,
    intptr_t* _Nonnull bins256,
    int* _Nonnull zeros,
    int* _Nonnull material,
    int* _Nonnull considered);

void quantap_tap_collect_worst_misses(
    const float* _Nonnull residual,
    const int32_t* _Nonnull fixed,
    const float* _Nonnull floats,
    int stride,
    int count,
    int planar,
    int channel,
    int channels,
    float* _Nonnull bestF,
    int32_t* _Nonnull bestW,
    double* _Nonnull bestE,
    intptr_t* _Nonnull bestFr,
    intptr_t* _Nonnull bestCh,
    int slots);

void quantap_tap_collect_worst_material_lsb(
    const int32_t* _Nonnull fixed,
    const float* _Nonnull floats,
    int stride,
    int count,
    int planar,
    int channel,
    int channels,
    float* _Nonnull bestF,
    int32_t* _Nonnull bestW,
    double* _Nonnull bestE,
    intptr_t* _Nonnull bestFr,
    intptr_t* _Nonnull bestCh,
    intptr_t* _Nonnull bestLSB,
    int slots);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

typedef struct QuantapGridVerdict {
    int kind;
    int samples;
    int examined;
    float maxStandard;
    float meanBest;
    float padRate;
    int padZeros;
    int padConsidered;
    int padMaterialStrays;
    int tapBitDepth;
    int lsbValid;
    float hitRate;
    float quarterRate;
    float unitDyadic25Rate;
    float messyRate;
    float halfRate;
    float peakL;
    float peakR;
    int containerBits;
    int silentWindow;
    int frames;
    uint64_t residualNs;
    uint64_t lsbNs;
    uint64_t probeNs;
    int floatPCMUnitDyadic;
} QuantapGridVerdict;

enum {
    quantapGridEmpty = 0,
    quantapGridSilence = 1,
    quantapGridTooQuiet = 2,
    quantapGridOn = 3,
    quantapGridOff = 4,
    quantapGridInteger = 5
};

typedef struct QuantapGridThresholds {
    float maxMeanResidual;
    float minShapeUnitDyadicMass;
    float maxShapeMessy;
    float maxVolumeMean;
    float maxBimodalMean;
    float maxHotChorusMean;
    float minHotChorusMass;
    float maxHotChorusMessy;
    float minBimodalHitRate;
    float minBimodalMass;
    float maxBimodalMessy;
    float residualQuarterHi;
    float residualUnitDyadic25Hi;
    float minHalfResidual;
    float minPadRateForScaled16;
    float scale24;
    float maxInt24;
    float scale16;
    float maxInt16;
    int windowFrames;
    int confirmWindows;
    int confirmMinConsidered;
    int useShapeGridVote;
} QuantapGridThresholds;

enum {
    quantapTapIOProcFrames = 2048,
    quantapDepthWindowIOProcs = 8,
    quantapDepthWindowFrames = quantapTapIOProcFrames * quantapDepthWindowIOProcs
};

/// ~10 ms music-grid read quantum (44.1-192 kHz); keeps hunt depth/cadence duration constant across 2x buffer.
int quantap_tap_read_quantum(double liveHz);
int quantap_grid_depth_window_frames(double liveHz);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_depth_window_reached(int frames, double liveHz);
int quantap_grid_note_rate_hop(int* _Nonnull rateKey, double liveHz);
#endif

QuantapGridThresholds quantap_grid_thresholds(void);

void quantap_grid_probe(
    const float* _Nullable buffer,
    int stride,
    int count,
    int havePeak,
    float knownPeak,
    int isFloatTap,
    float* _Nullable scaled,
    float* _Nullable rounded,
    float* _Nullable residual,
    int32_t* _Nullable fixed,
    intptr_t* _Nullable lsbBins,
    int capacity,
    QuantapGridVerdict* _Nonnull out);

int quantap_grid_window_on_unit_dyadic(
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate);

int quantap_grid_float_pcm_unit_dyadic_pass(
    const float* _Nullable buffer,
    int stride,
    const float* _Nonnull residual,
    int count);

int quantap_grid_on_window(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate);

int quantap_grid_bimodal(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate);

void quantap_grid_merge(QuantapGridVerdict* _Nonnull dst, const QuantapGridVerdict* _Nonnull other);

/// Blends meanBest/rates by sample weight across IO buffers, then re-votes `on_window`.
void quantap_grid_accumulate(
    QuantapGridVerdict* _Nonnull dst, const QuantapGridVerdict* _Nonnull other);

int quantap_silence_fold(int* _Nonnull acc, int isSilence, int samples, int windowFrames);

/// x^16 + x^15 + x^13 + x^4 + 1 (0xD008).
void quantap_synthetic_lfsr16(int count, uint16_t seed, int16_t* _Nonnull out);
/// x^24 + x^23 + x^22 + x^17 + 1.
void quantap_synthetic_lfsr24(int count, uint32_t seed, int32_t* _Nonnull out);
/// x^32 + x^22 + x^2 + x + 1.
void quantap_synthetic_lfsr32(int count, uint32_t seed, int32_t* _Nonnull out);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_synthetic_rme_cycle(int depthBits, int altSeed, int32_t* _Nonnull out, int cap);
#endif
void quantap_synthetic_store_packed(int32_t code, int depthBits, uint8_t* _Nonnull dest);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_synthetic_fill_packed(
    const int32_t* _Nonnull cycleL,
    int countL,
    const int32_t* _Nonnull cycleR,
    int countR,
    int decorrelated,
    int depthBits,
    int frames,
    int* _Nonnull cursor,
    uint8_t* _Nonnull out);
#endif

const char* _Nonnull quantap_grid_off_why(
    float meanBest,
    float hitRate,
    float quarterRate,
    float unitDyadic25Rate,
    float messyRate,
    float halfRate,
    int isFloatTap,
    int floatPCMUnitDyadic);

#ifdef __cplusplus
}
#endif
