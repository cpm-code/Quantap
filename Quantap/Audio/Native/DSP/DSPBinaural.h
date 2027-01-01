#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// Binaural / HRTF speaker virtualization code:
/// bits 0-1: preset (Off=0, Nearfield 30°=1, Intimate 25°=2, Wide 40°=3), bit 2: early reflections.
enum {
    quantapBinauralOff = 0,
    quantapBinauralNearfield = 1,
    quantapBinauralIntimate = 2,
    quantapBinauralWide = 3,
    quantapBinauralPresetMask = 3,
    quantapBinauralEarlyReflections = 4,
    quantapBinauralCodeMask = 7,
};

/// Diffuse-field-compensated stereo HRTF + optional subtle nearfield early reflections.
typedef struct QuantapBinauralDesign {
    double sampleRate;
    double azimuthDeg;
    double itdSeconds;
    double delaySamples;
    double ipsiGain;
    double contraGain;
    double reflectionScale;
    /// 2nd-order biquad coeffs (b0, b1, b2, a1, a2) normalized to a0 = 1:
    /// ipsiPinna1 (3.1 kHz frontal presence), ipsiPinna2 (7.8 kHz frontal notch),
    /// contraShadow (Brown-Duda head-shadow shelf), contraPinna (4.4 kHz pinna shadow),
    /// dfComp (diffuse-field high-shelf compensation).
    double ipsiPinna1[5];
    double ipsiPinna2[5];
    double contraShadow[5];
    double contraPinna[5];
    double dfComp[5];
    /// 1st-order air/wall absorption low-pass for early reflections.
    double reflB;
    double reflA1;
    int32_t preset;
    int32_t earlyReflections;
    int32_t active;
} QuantapBinauralDesign;

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_binaural_fade_seconds(void);
double quantap_binaural_slew_seconds(void);
#endif

int32_t quantap_binaural_code_make(int32_t preset, int32_t earlyReflections);
int32_t quantap_binaural_code_preset(int32_t code);
int32_t quantap_binaural_code_early_reflections(int32_t code);
int32_t quantap_binaural_code_clamp(int32_t code);
int32_t quantap_binaural_restore_code(int32_t hasSaved, int32_t saved);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Fills `out` for `code` at `sampleRate` (clamped 8..768 kHz).
void quantap_binaural_design(int32_t code, double sampleRate, QuantapBinauralDesign* _Nullable out);
#endif

QUANTAP_EXTERN_C_END
