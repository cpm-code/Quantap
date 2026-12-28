#pragma once

#include "MixPlaybackBridge.h"
#include "PlaybackSimProbe.hpp"
#include "TapSlidingGrid.h"

#include <cmath>

namespace quantap::playback_sim {

/// Phase-continuous 997 Hz tone at `mixHz`, quantised to the source's `bits` (16 or 24; a float
/// TAP cannot carry more than 24). When mix and file rates differ, add messy-band residual so
/// hunt cannot false-lock at mix.
inline float sourceSample(uint64_t n, double mixHz, double fileHz, int bits = 24, double toneHz = kToneHz) {
    const double x = kToneAmp * std::sin(2.0 * M_PI * toneHz * static_cast<double>(n) / mixHz);
    const double scale = bits == 16 ? 32768.0 : 8388608.0;
    float sample = static_cast<float>(std::round(x * scale) / scale);
    if (quantap_hal_rate_matches(mixHz, fileHz) == 0 && sample != 0.f) {
        sample += 0.37f / quantap_grid_thresholds().scale24;
    }
    return sample;
}

} // namespace quantap::playback_sim
