#pragma once

#include "DSPBlockInternal.hpp"
#include "DSPKernelBridge.h"
#include "NativeTestAssert.hpp"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"
#include "PolicyTables.h"
#include "SourceToSinkClockTest.h"

#include <cstdio>

using quantap::playback_sim::kMs;

constexpr double k441 = kPCMRate44100;
constexpr double k48 = kPCMRate48000;
constexpr double kDACMaxHz = 768000.0;
constexpr int kAutoL = 16;
constexpr uint64_t kAfterFirstAudio = ~0ULL; // lead: play until the lock's first audio
constexpr uint64_t kSettleCapNs = 3000 * kMs;
constexpr uint64_t kRateWindowNs = 200 * kMs;
constexpr uint64_t kCaptureNs = 100 * kMs;
constexpr uint64_t kRecoveryProbeNs = 50 * kMs;
// Bit-perfect recovery budget: DAC play lead refill + 50 ms probe quantum + 25 ms margin.
constexpr uint64_t kRecoveryCaptureQuantumNs = 50 * kMs;
constexpr uint64_t kRecoveryMarginNs = 25 * kMs;

inline uint64_t bitPerfectRecoveryLimitNs(double hz) {
    const int lead = quantap_clock_domain_dac_frames(hz, 512);
    return static_cast<uint64_t>(1e9 * lead / hz) + kRecoveryCaptureQuantumNs + kRecoveryMarginNs;
}
constexpr uint64_t kPollNs = 25 * kMs;
constexpr uint64_t kStableNs = 100 * kMs;
constexpr uint64_t kPauseNs = 1500 * kMs;
constexpr double kTTFABoundSec = 1.0;

enum class Step {
    kNone,
    kPause,
    kRehunt,
    kRehuntVia,
    kDoubleConfigure,
    kRestartGhost, // same-format restart; a write packed before it lands after it
};

// Post-relock drains exercised right after a re-hunt's second lock.
constexpr int kDrainResets = 1;
constexpr int kDrainIngestOff = 2;
constexpr int kDrainConfigure = 4;
constexpr int kDrainResetCount = 10;
constexpr uint64_t kDrainStepNs = 10 * kMs;

struct Scenario {
    const char* name;
    Step step;
    uint64_t leadNs;
    int playFromZero;
    int drain = 0;
};

struct Case {
    const Scenario* sc;
    double srcHz;
    int dspOn;
    int bits;
    char tuple[160];
};

double dacHz(double hz, int dspOn);
void runFirstPlayCase(const Case& c);
