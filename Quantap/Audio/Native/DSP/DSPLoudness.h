#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// Packed ISO 226 loudness code (uint64_t):
/// bit 0: enabled (0|1)
/// bits 1..10: attenTenthsDb (0..400 -> 0.0..40.0 dB below reference)
/// bits 11..18: strengthPct (0..100 -> 0%..100%)
typedef struct QuantapLoudnessDesign {
    double sampleRate;
    double attenDb;
    double strength;
    double bassBoostDb;
    double trebleBoostDb;
    double headroomDb;
    double headroomGain;
    /// 4 biquad sections, 5 coefficients each: (b0, b1, b2, a1, a2) normalized (a0 = 1).
    double coeffs[20];
    int32_t enabled;
    int32_t active;
} QuantapLoudnessDesign;

uint64_t quantap_loudness_code_make(int32_t enabled, double attenDb, int32_t strengthPct);
int32_t quantap_loudness_code_enabled(uint64_t code);
#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_loudness_code_atten_db(uint64_t code);
int32_t quantap_loudness_code_strength_pct(uint64_t code);
uint64_t quantap_loudness_code_clamp(uint64_t code);
#endif

void quantap_loudness_design(uint64_t code, double sampleRate, QuantapLoudnessDesign* _Nullable out);

QUANTAP_EXTERN_C_END
