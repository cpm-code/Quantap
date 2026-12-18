#pragma once

#include "DSPQuantizer.h"
#include "AudioDeadlineShared.h"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <os/lock.h>

// Opaque in DSPQuantizer.h; complete definition for Native TUs that touch fields.
struct QuantapDSPQuantizerState {
    uint32_t ditherState;
    double prevRandL;
    double prevRandR;
    double errorHistoryL;
    double errorHistoryR;
    double psychoErrL[3]{};
    double psychoErrR[3]{};
    double sampleRate{48000.0};
    int outputBits{24};
    QuantapDitherMode mode;
};

// Meter peak from float tap (pre-quantize) + NEON all-finite probe.
bool scanFinitePeaksDoubles(
    const double* left, const double* right, int frames, float* peakL, float* peakR);
bool allFiniteStereoDoublesNeon(const double* left, const double* right, int frames);
void peakMagnitudeDoubles(const double* left, const double* right, int frames, float* peakL, float* peakR);

// Full scale is the TAP grid, 2^n: the interpolator hears int24 as `n / 2^23`, so a pass-through design returns exactly `n`.
// A `2^n − 1` scale would be a gain of (1 − 2^-23), a signal-dependent bias no dither removes.
// +1.0 itself clamps to the largest word, as on the TAP.
inline constexpr double kErrorClamp = 2.0;
inline constexpr double kScale24 = quantap::pcm::kInt24FullScale;
inline constexpr double kMin24 = -quantap::pcm::kInt24FullScale;
inline constexpr double kMax24 = static_cast<double>(quantap::pcm::kInt24Max);
inline constexpr double kScale32 = quantap::pcm::kInt32FullScale;
inline constexpr double kMin32 = -quantap::pcm::kInt32FullScale;
inline constexpr double kMax32 = static_cast<double>(INT32_MAX);

inline void packInt24LE(int32_t value, uint8_t* p) {
    quantap::pcm::storeBytes(p, value, 3);
}

inline void packInt32LE(int32_t value, uint8_t* p) {
    quantap::pcm::storeBytes(p, value, 4);
}

inline int32_t readPackedWord(const uint8_t* p, int bps) {
    return quantap::pcm::loadNative(p, bps);
}

/// 24-bit quantize left-justified in int32; C++ only, not exported to the Swift C ABI.
void packStereo24In32(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* dest,
    float* peakL,
    float* peakR);

/// 16-bit quantize left-justified in 24-bit or 32-bit; C++ only, not exported to the Swift C ABI.
void packStereo16(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    bool pack32,
    uint8_t* dest,
    float* peakL,
    float* peakR);
