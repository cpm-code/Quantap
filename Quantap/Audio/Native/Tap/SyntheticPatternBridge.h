#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef enum QuantapSyntheticBitDepth : int32_t {
    quantapSyntheticBitDepthInt16 __attribute__((swift_name("int16"))) = 16,
    quantapSyntheticBitDepthInt24 __attribute__((swift_name("int24"))) = 24,
    quantapSyntheticBitDepthInt32 __attribute__((swift_name("int32"))) = 32
} __attribute__((enum_extensibility(open))) QuantapSyntheticBitDepth;

typedef enum QuantapSyntheticStereoMode : int32_t {
    quantapSyntheticStereoModeIdentical __attribute__((swift_name("identical"))) = 0,
    quantapSyntheticStereoModeDecorrelated __attribute__((swift_name("decorrelated"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSyntheticStereoMode;

enum { quantapSyntheticCycleCap = 600 };

typedef struct QuantapSyntheticTestPatternGenerator {
    int32_t depthValue;
    double sampleRateValue;
    int32_t stereoValue;
    int32_t cycleCount;
    int32_t cycleRightCount;
    int32_t cursorValue;
    int32_t cycleBuf[quantapSyntheticCycleCap];
    int32_t cycleRightBuf[quantapSyntheticCycleCap];
} QuantapSyntheticTestPatternGenerator;

const char* _Nonnull quantap_synthetic_stereo_bit_test_label(int32_t stereo);

void quantap_synthetic_generator_init(
    int32_t depthBits,
    double sampleRate,
    int32_t stereo,
    const int32_t* _Nullable cycle,
    int32_t cycleLen,
    QuantapSyntheticTestPatternGenerator* _Nullable out);

void quantap_synthetic_generator_reset(QuantapSyntheticTestPatternGenerator* _Nullable gen);

/// Packed interleaved stereo. Returns byte count written (0 when frames <= 0).
int32_t quantap_synthetic_generator_next_packed(
    QuantapSyntheticTestPatternGenerator* _Nullable gen,
    int32_t frames,
    uint8_t* _Nullable dest,
    int32_t destCap);

/// Sign-extended interleaved L,R codes. Returns sample count written.
int32_t quantap_synthetic_generator_next_integer(
    QuantapSyntheticTestPatternGenerator* _Nullable gen,
    int32_t frames,
    int32_t* _Nullable dest,
    int32_t destCap);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
