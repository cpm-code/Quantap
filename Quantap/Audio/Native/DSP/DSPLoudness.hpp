#pragma once

#include "DSPLoudness.h"
#include "QuantapAtomic.h"
#include "AudioDeadlineShared.h"

#include <atomic>
#include <cstdint>

/// 4-band minimum-phase ISO 226:2023 equal-loudness processor (all state inline, no heap).
struct QuantapLoudness {
    static constexpr int kSections = 4;
    static constexpr int kCoeffs = kSections * 5;
    static constexpr int kSlewDesignStride = 32;

    std::atomic<uint64_t> requested{0};
    double sampleRate = kPCMRate48000;
    uint64_t code = 0;
    int32_t primed = 0;
    int32_t slewLeft = 0;
    int32_t slewCountdown = 0;
    int32_t fadeFrames = 1;
    int32_t slewFrames = 1;

    double coeffs[kCoeffs] = {};
    double attenCur = 0.0;
    double attenTo = 0.0;
    double attenStep = 0.0;
    double strengthCur = 0.0;
    double strengthTo = 0.0;
    double strengthStep = 0.0;
    double gain = 1.0;
    double gainTo = 1.0;
    double gainStep = 0.0;

    int32_t fadeAt = 0;
    int32_t fadeGoal = 0;
    double weight = 0.0;

    // Transposed Direct-Form II state: 2 doubles per section per channel.
    double stateL[kSections * 2] = {};
    double stateR[kSections * 2] = {};
};

void quantap_loudness_prepare(QuantapLoudness* ld, double sampleRate) QUANTAP_RT;
void quantap_loudness_reset(QuantapLoudness* ld) QUANTAP_RT;
void quantap_loudness_request(QuantapLoudness* ld, uint64_t code) QUANTAP_RT;
int32_t quantap_loudness_is_active(const QuantapLoudness* ld) QUANTAP_RT;
int32_t quantap_loudness_wanted(const QuantapLoudness* ld) QUANTAP_RT;
void quantap_loudness_process(QuantapLoudness* ld, double* left, double* right, int frames) QUANTAP_RT;
