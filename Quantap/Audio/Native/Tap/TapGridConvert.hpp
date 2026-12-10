#pragma once

#include "TapGrid.h"
#include "QuantapAtomic.h"
#include "QuantapDither.hpp"

#include <stdint.h>

/// Pack dither: the shared HP-TPDF with the path seed.
struct PathDither : quantap::HPTPDF {
    constexpr PathDither() : HPTPDF(0x7A9D1616u) {}
};

/// Contiguous float → packed PCM. Used by TapPath pack and the public
/// `quantap_tap_pack_float` entry. No alloc.
void packFloatCore(
    PathDither* dither,
    float* scratch,
    int16_t* i16L,
    int16_t* i16R,
    int32_t* i32L,
    int32_t* i32R,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int outBPS,
    uint8_t* out) QUANTAP_RT;
