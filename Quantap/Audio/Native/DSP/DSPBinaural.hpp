#pragma once

#include "DSPBinaural.h"
#include "QuantapAtomic.h"
#include "AudioDeadlineShared.h"

#include <atomic>
#include <cstdint>

/// Diffuse-field-compensated stereo HRTF virtualizer with optional nearfield early reflections (inline state, no heap).
struct QuantapBinaural {
    // 16384 samples covers >21 ms at 768 kHz (all early reflection taps + Lagrange ITD).
    static constexpr int kRing = 16384;
    static constexpr uint32_t kMask = kRing - 1;
    static constexpr int kReflTaps = 6;
    static constexpr int kBiquadCount = 5;
    static constexpr int kBiquadCoeffs = 5;

    enum BiquadSlot : int {
        kIpsiPinna1 = 0,
        kIpsiPinna2 = 1,
        kContraShadow = 2,
        kContraPinna = 3,
        kDfComp = 4,
    };

    std::atomic<int32_t> requested{0};
    double sampleRate = kPCMRate48000;
    int32_t code = 0;
    int32_t primed = 0;
    int32_t slewLeft = 0;
    int32_t fadeFrames = 1;
    int32_t slewFrames = 1;

    double ipsiGain = 1.0, ipsiGainTo = 1.0, ipsiGainStep = 0.0;
    double contraGain = 0.0, contraGainTo = 0.0, contraGainStep = 0.0;
    double delay = 0.0, delayTo = 0.0, delayStep = 0.0;
    double reflMix = 0.0, reflMixTo = 0.0, reflMixStep = 0.0;
    double reflScale = 1.0, reflScaleTo = 1.0, reflScaleStep = 0.0;

    double bq[kBiquadCount][kBiquadCoeffs] = {};
    double bqTo[kBiquadCount][kBiquadCoeffs] = {};
    double bqStep[kBiquadCount][kBiquadCoeffs] = {};
    double reflB = 0.0, reflA1 = 0.0;

    int32_t fadeAt = 0, fadeGoal = 0;
    double weight = 0.0;

    double tapDelay = -1.0;
    uint32_t tapBase = 0;
    double taps[4] = {};

    uint32_t reflDelay[kReflTaps] = {};
    double reflGain[kReflTaps] = {};
    int32_t reflCross[kReflTaps] = {};

    // Transposed Direct-Form II biquad states (2 doubles each, per channel).
    double stIpsi1L[2] = {}, stIpsi1R[2] = {};
    double stIpsi2L[2] = {}, stIpsi2R[2] = {};
    double stContra1L[2] = {}, stContra1R[2] = {};
    double stContra2L[2] = {}, stContra2R[2] = {};
    double stDfL[2] = {}, stDfR[2] = {};
    double reflPrevL = 0.0, reflPrevR = 0.0;
    double reflLpL = 0.0, reflLpR = 0.0;

    uint32_t write = 0;
    double ringL[kRing] = {};
    double ringR[kRing] = {};
};

/// Sets rate, clears state, and snaps to requested code on next block (no ramp).
void quantap_binaural_prepare(QuantapBinaural* bn, double sampleRate) QUANTAP_RT;
void quantap_binaural_reset(QuantapBinaural* bn) QUANTAP_RT;
/// Thread-safe; stage reads requested code at block start.
void quantap_binaural_request(QuantapBinaural* bn, int32_t code) QUANTAP_RT;
/// 1 while touching audio (on or fading out).
int32_t quantap_binaural_is_active(const QuantapBinaural* bn) QUANTAP_RT;
void quantap_binaural_process(QuantapBinaural* bn, double* left, double* right, int frames) QUANTAP_RT;
