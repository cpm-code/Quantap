#pragma once

#include "DSPQuantizer.h"
#include "AudioDeadlineShared.h"
#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <os/lock.h>

// Opaque in DSPQuantizer.h; complete definition for Native TUs that touch fields.
struct QuantapDSPQuantizerState : quantap::Psycho16Shaper {
    uint32_t ditherState{0};
    double prevRandL{0.0};
    double prevRandR{0.0};
    double errorHistoryL{0.0};
    double errorHistoryR{0.0};
    double sampleRate{48000.0};
    int outputBits{24};
    QuantapDitherMode mode{quantapDitherModeTruncate};

    QuantapDSPQuantizerState() noexcept {
        psychoRegime = quantap::Psycho16Shaper::regimeFor(sampleRate);
    }
};

inline bool useMultiOrderShaper(const QuantapDSPQuantizerState* state, bool bits16, bool bits32) QUANTAP_RT {
    if (bits32) return false;
    if (state->mode == quantapDitherModePsychoacoustic) {
        if (bits16 && quantap::Psycho16Shaper::supportedFor(state->outputBits, state->sampleRate)) {
            return true;
        }
        return quantap::Psycho16Shaper::ultrasonicSupportedFor(state->outputBits, state->sampleRate);
    }
    if (state->mode == quantapDitherModeHPTPDFShaped) {
        return quantap::Psycho16Shaper::ultrasonicSupportedFor(state->outputBits, state->sampleRate);
    }
    return false;
}

// Meter peak from float tap (pre-quantize) + NEON all-finite probe.
bool scanFinitePeaksDoubles(
    const double* left, const double* right, int frames, float* peakL, float* peakR);
bool allFiniteStereoDoublesNeon(const double* left, const double* right, int frames);

// Full scale is the TAP grid, 2^n: the interpolator hears int24 as `n / 2^23`, so a pass-through design returns exactly `n`.
// A `2^n − 1` scale would be a gain of (1 − 2^-23), a signal-dependent bias no dither removes.
// +1.0 itself clamps to the largest word, as on the TAP.
inline constexpr double kErrorClamp = 2.0;
inline constexpr double kScale16 = quantap::pcm::kInt16FullScale;
inline constexpr double kMin16 = quantap::pcm::kInt16MinD;
inline constexpr double kMax16 = quantap::pcm::kInt16MaxD;
inline constexpr double kScale24 = quantap::pcm::kInt24FullScale;
inline constexpr double kMin24 = quantap::pcm::kInt24MinD;
inline constexpr double kMax24 = quantap::pcm::kInt24MaxD;
inline constexpr double kScale32 = quantap::pcm::kInt32FullScale;
inline constexpr double kMin32 = quantap::pcm::kInt32MinD;
inline constexpr double kMax32 = quantap::pcm::kInt32MaxD;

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
