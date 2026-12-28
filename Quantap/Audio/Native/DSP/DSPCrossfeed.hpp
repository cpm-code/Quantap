#pragma once

#include "DSPCrossfeed.h"
#include "QuantapAtomic.h"

#include <atomic>
#include <cstdint>
#include "AudioDeadlineShared.h"

/// Side-only crossfeed (delay ring in struct, no heap); L+R is untouched (mono bit-exact) and ramps advance per sample.
struct QuantapCrossfeed {
    static constexpr int kRing = 1024;
    static constexpr uint32_t kMask = kRing - 1;

    std::atomic<int32_t> requested{0};
    double sampleRate = kPCMRate48000;
    int32_t code = 0;
    int32_t primed = 0;
    int32_t slewLeft = 0;
    int32_t fadeFrames = 1;
    int32_t slewFrames = 1;

    double gb = 0, b = 0, a1 = 0, delay = 0, depth = 0;
    double gbTo = 0, bTo = 0, a1To = 0, delayTo = 0, depthTo = 0;
    double gbStep = 0, bStep = 0, a1Step = 0, delayStep = 0, depthStep = 0;
    double bassB = 0, bassA1 = 0;

    // Off<->on raised-cosine crossfade.
    int32_t fadeAt = 0, fadeGoal = 0;
    double weight = 0;

    double tapDelay = -1;
    uint32_t tapBase = 0;
    double taps[4] = {};

    uint32_t write = 0;
    double sidePrev = 0, bassY = 0, crossPrev = 0, y1 = 0, y1Prev = 0, y = 0;
    double ring[kRing] = {};
};

/// Sets rate, clears state, and snaps to requested code on next block (no ramp).
void quantap_crossfeed_prepare(QuantapCrossfeed* xf, double sampleRate) QUANTAP_RT;
void quantap_crossfeed_reset(QuantapCrossfeed* xf) QUANTAP_RT;
/// Thread-safe; stage reads requested code at block start.
void quantap_crossfeed_request(QuantapCrossfeed* xf, int32_t code) QUANTAP_RT;
/// 1 while touching audio (on or fading out).
int32_t quantap_crossfeed_is_active(const QuantapCrossfeed* xf) QUANTAP_RT;
void quantap_crossfeed_process(QuantapCrossfeed* xf, double* left, double* right, int frames) QUANTAP_RT;
