#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// Packed ISO 226 loudness code (uint64_t):
/// bit 0: enabled (0|1)
/// bits 1..10: attenTenthsDb (0..400 -> 0.0..40.0 dB below reference)
/// bits 11..18: strengthPct (0..100 -> 0%..100%)
/// bits 20..28: DSP stereo balance (0 = none, else balance + 128)
/// bits 32..47: DSP soft-volume gain (0 = unity, 1 = silence, 2..65535 = 0.002 dB/step)
/// bit 48: optional -3 dB pre-upsample ISP headroom trim
enum : uint64_t {
    quantapLoudnessCodeBaseMask = 0x7FFFFULL,
    quantapLoudnessCodeBalanceShift = 20ULL,
    quantapLoudnessCodeBalanceMask = 0x1FFULL,
    quantapLoudnessCodeSoftGainShift = 32ULL,
    quantapLoudnessCodeSoftGainMask = 0xFFFFULL,
    quantapLoudnessCodeISPHeadroomShift = 48ULL,
    quantapLoudnessCodeISPHeadroomBit = 1ULL << 48,
};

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

#if defined(__cplusplus)
inline constexpr uint64_t kQuantapLoudnessCodeUpperMask =
    (quantapLoudnessCodeBalanceMask << quantapLoudnessCodeBalanceShift) |
    (quantapLoudnessCodeSoftGainMask << quantapLoudnessCodeSoftGainShift) |
    quantapLoudnessCodeISPHeadroomBit;

inline uint64_t quantapLoudnessCodeClampPacked(uint64_t code) {
    return quantap_loudness_code_clamp(code & quantapLoudnessCodeBaseMask) |
           (code & kQuantapLoudnessCodeUpperMask);
}
#endif
