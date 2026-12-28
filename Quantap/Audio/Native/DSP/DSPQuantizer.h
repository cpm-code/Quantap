#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapDSPQuantizerState QuantapDSPQuantizerState;

typedef int32_t QuantapDitherMode;
enum {
    quantapDitherModeHPTPDFShaped = 0,
    quantapDitherModeHPTPDF = 1,
    quantapDitherModeTPDF = 2,
    quantapDitherModeRPDF = 3,
    quantapDitherModeTruncate = 4,
    quantapDitherModePsychoacoustic = 5
};

QuantapDSPQuantizerState* _Nonnull quantap_dsp_quantizer_create(uint32_t seed);
void quantap_dsp_quantizer_state_destroy(QuantapDSPQuantizerState* _Nonnull state);
void quantap_dsp_quantizer_state_set_dither(QuantapDSPQuantizerState* _Nonnull state, QuantapDitherMode mode);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_quantizer_state_set_format(
    QuantapDSPQuantizerState* _Nonnull state, int outputBits, double sampleRate);

/// Quantize one 16-bit sample (`channel` 0=L, 1=R) with safety-gated psychoacoustic shaping.
int16_t quantap_dsp_quantizer_state_quantize16(
    QuantapDSPQuantizerState* _Nonnull state, double sample, int channel);
#endif

/// Quantize one sample: `bits32 != 0` uses the `2^31` grid; `0` uses `2^23`.
int32_t quantap_dsp_quantizer_quantize_sample(
    uint32_t* _Nonnull ditherState,
    double* _Nonnull prevRand,
    double* _Nonnull errorHistory,
    QuantapDitherMode mode,
    double sample,
    int bits32);

void quantap_dsp_quantizer_state_pack_stereo24(
    QuantapDSPQuantizerState* _Nonnull state,
    const double* _Nonnull left,
    const double* _Nonnull right,
    int frames,
    uint8_t* _Nonnull dest,
    float* _Nonnull peakL,
    float* _Nonnull peakR);
void quantap_dsp_quantizer_state_pack_stereo32(
    QuantapDSPQuantizerState* _Nonnull state,
    const double* _Nonnull left,
    const double* _Nonnull right,
    int frames,
    uint8_t* _Nonnull dest,
    float* _Nonnull peakL,
    float* _Nonnull peakR);

/// Decode packed stereo words to interleaved float (`outputBits >= 32` as `n / 2^31`, else 24-bit `n / 2^23`).
int quantap_dsp_shaped_pcm_decode(
    const uint8_t* _Nonnull packed,
    int frames,
    int outputBits,
    float* _Nonnull dest);

/// Zero-order-hold pack of float TAP frames (`outputBits >= 32` packs `i24 << 8` in int32, else 3-byte int24).
void quantap_dsp_pack_hold(
    const float* _Nullable interleavedTap,
    int tapFrames,
    int multiplier,
    int outputBits,
    uint8_t* _Nullable dest,
    float* _Nullable peakL,
    float* _Nullable peakR);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Zero-order-hold pack of interleaved `int32_t` words (`outputBits >= 32` is 32-bit bit-exact).
void quantap_dsp_pack_hold_words(
    const int32_t* _Nullable interleavedWords,
    int tapFrames,
    int multiplier,
    int outputBits,
    uint8_t* _Nullable dest,
    float* _Nullable peakL,
    float* _Nullable peakR);
#endif

/// Peak |a − b| / full scale. `outputBits` ≥ 32 uses 2³¹; otherwise 2²³.
float quantap_dsp_packed_max_abs_delta(
    const uint8_t* _Nullable a,
    const uint8_t* _Nullable b,
    int frames,
    int outputBits);

/// Peak |held copies − TAP int24| / full scale. 32-bit hold words are `i24 << 8`.
float quantap_dsp_packed_hold_tap_delta(
    const uint8_t* _Nullable packed,
    const float* _Nullable interleavedTap,
    int tapFrames,
    int multiplier,
    int outputBits);

/// Peak |packed word at `tapPhase` − TAP int24| / full scale.
float quantap_dsp_packed_fir_tap_delta(
    const uint8_t* _Nullable packed,
    const float* _Nullable interleavedTap,
    int tapFrames,
    int multiplier,
    int tapPhase,
    int outputBits);

QUANTAP_C_BRIDGE_END
