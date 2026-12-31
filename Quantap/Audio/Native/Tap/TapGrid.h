#pragma once

#include <stdint.h>
#include "DACDeadline.h"
#include "QuantapAtomic.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `block`: 0 int16, 1 int24, 2 int32, 3 off unit-dyadic (rounded 24-bit in 32-bit pipe; wider draws HP-TPDF).
int32_t quantap_grid_word(
    double x,
    int block,
    int pipeBytes,
    uint32_t* _Nullable ditherState,
    double* _Nullable prevL,
    double* _Nullable prevR,
    int channel);

enum {
    quantapGridInt16 = 0,
    quantapGridInt24 = 1,
    quantapGridInt32 = 2,
    quantapGridOffUnitDyadic = 3
};

int quantap_grid_of_double(double x);
/// Float32 has 24-bit significand: returns 16, 24, or modified (never int32).
int quantap_grid_of_source_float(float x);
int quantap_grid_join(int a, int b);
int quantap_grid_classify_float(const float* _Nullable src, int stride, int count);
int quantap_grid_classify_stereo(
    const float* _Nullable left,
    int leftStride,
    const float* _Nullable right,
    int rightStride,
    int frames);

typedef struct QuantapTapSourceFormat {
    int isFloat;
    int isNonInterleaved;
    int containerBytes;
    int bitsPerChannel;
    int alignedHigh;
    int channels;
} QuantapTapSourceFormat;

int quantap_tap_source_bits(const QuantapTapSourceFormat* format);

double quantap_tap_source_read(
    const QuantapTapSourceFormat* format,
    const void* _Nullable left,
    const void* _Nullable right,
    const void* _Nullable interleaved,
    int frame,
    int channel);

void quantap_tap_pack_float(
    const float* _Nullable left,
    int leftStride,
    const float* _Nullable right,
    int rightStride,
    int frames,
    int outBPS,
    float* scratch,
    int16_t* i16L,
    int16_t* i16R,
    int32_t* i32L,
    int32_t* i32R,
    uint32_t* _Nullable ditherState,
    double* _Nullable ditherPrevL,
    double* _Nullable ditherPrevR,
    uint8_t* _Nullable out) QUANTAP_RT;

void quantap_tap_convert_int16(const float* _Nullable src, int stride, int count, float* _Nullable scratch, int16_t* _Nullable dest);
void quantap_tap_convert_int24(const float* _Nullable src, int stride, int count, float* _Nullable scratch, int32_t* _Nullable dest);
void quantap_tap_pack_int32_shift(const int32_t* _Nullable left, const int32_t* _Nullable right, int frames, int mono, uint8_t* _Nullable out);

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapDACFillPeaks quantap_tap_pack_generic(
    const QuantapTapSourceFormat* format,
    const void* _Nullable left,
    const void* _Nullable right,
    const void* _Nullable interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint32_t* _Nullable ditherState,
    double* _Nullable ditherPrevL,
    double* _Nullable ditherPrevR,
    uint8_t* _Nullable out);
#endif

QUANTAP_C_BRIDGE_END
