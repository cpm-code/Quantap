#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

double quantap_dac_clock_intent_mix(void* _Nullable ctx, double hz, int write);
uint64_t quantap_dac_clock_intent_arm_off(void* _Nullable ctx, double mixHz, int* _Nullable cleared);
void quantap_dac_clock_intent_arm_on(void* _Nullable ctx);
int quantap_dac_clock_intent_note(void* _Nullable ctx, double hz, double* _Nullable outHz);
void quantap_dac_clock_intent_forget(void* _Nullable ctx);

typedef struct QuantapLocalDACEndpointRecord {
    int32_t wireBitsValue;
    int32_t hasWireBits;
    int32_t dspEnabledFlag;
    int32_t hasDSPEnabled;
    int32_t dspMultiplierModeValue;
    int32_t hasDSPMultiplierMode;
    int32_t dspOutputBitsValue;
    int32_t hasDSPOutputBits;
    double volumeScalarValue;
    int32_t hasVolumeScalar;
    int32_t crossfeedCodeValue;
    int32_t hasCrossfeedCode;
} QuantapLocalDACEndpointRecord;

void quantap_local_dac_endpoint_record_apply_patch(
    QuantapLocalDACEndpointRecord* _Nullable row,
    const QuantapLocalDACEndpointRecord* _Nullable patch);

QUANTAP_C_BRIDGE_END
