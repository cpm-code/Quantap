#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapToneSOSCoeff QuantapToneSOSCoeff;

enum {
    quantapDSPLimitCeilingTight = 0,
    quantapDSPLimitCeilingStandard = 1,
    quantapDSPLimitCeilingDACMargin = 2
};

/// Nearest ceiling code; non-finite or tie within `1e-12` selects `Standard`.
int quantap_dsp_limit_ceiling_clamp(double rawDb);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dsp_limit_ceiling_db(int code);
#endif

int quantap_dsp_sinc_tap_length_clamp(int length);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_sinc_tap_length_default(void);
#endif

/// Expand one band into up to `outCap` biquad sections (cascading 6/12 dB/oct stages when `slope != 12`).
int quantap_tone_sos_make_all(
    int kind,
    int topology,
    int enabled,
    double frequency,
    double gainDb,
    double q,
    int slope,
    double sampleRate,
    QuantapToneSOSCoeff* out,
    int outCap);

QUANTAP_C_BRIDGE_END
