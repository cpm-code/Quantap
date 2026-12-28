#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapDSPPersistedParameters {
    int32_t isUpsamplingEnabledFlag;
    int32_t upsampleMultiplierModeValue;
    int32_t upsampleFilterLengthValue;
    int32_t dspPhaseValue;
    int32_t dspPassbandValue;
    int32_t dspAllowImagingFlag;
    int32_t dspSoloDeltaFlag;
    int32_t dspDitherValue;
    int32_t prototypeValue;
    int32_t phaseMathValue;
    int32_t hybridSplitValue;
    int32_t convolveValue;
} QuantapDSPPersistedParameters;

void quantap_dsp_persisted_settings_restore(
    int32_t hasEnabled,
    int32_t enabled,
    int32_t hasMode,
    int32_t mode,
    int32_t hasTaps,
    int32_t taps,
    const char* _Nullable phaseRaw,
    const char* _Nullable passbandRaw,
    int32_t hasImaging,
    int32_t imaging,
    int32_t hasSolo,
    int32_t solo,
    const char* _Nullable prototypeRaw,
    const char* _Nullable phaseMathRaw,
    const char* _Nullable hybridSplitRaw,
    const char* _Nullable convolveRaw,
    QuantapDSPPersistedParameters* _Nullable out);

QUANTAP_C_BRIDGE_END
