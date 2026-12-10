#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

typedef struct QuantapDACStateFields {
    double ringRate;
    double clientRate;
    double physicalRate;
    uint32_t outputDeviceID;
    int32_t ringDepth;
    int32_t ringChannels;
    int32_t ringFloat;
    int32_t live;
    int32_t exclusive;
    int32_t programInFlight;
    int32_t integerDeclined;
    int32_t integerDeclineStatus;
    double integerDeclineRateHz;
    int32_t preRollMet;
    int32_t underrunStreak;
    int32_t gapFading;
    float gapRestoreGain;
    int32_t gapFullFrames;
    int32_t gapDroppedAfterResumeFrames;
    int32_t clientFormatSet;
    int32_t clientIsFloat;
    int32_t hasClientLayout;
    int32_t layoutPlanar;
    int32_t layoutContainerBytes;
    int32_t layoutBits;
    int32_t layoutPayloadBits;
    int32_t layoutAlignedHigh;
    int32_t layoutChannels;
} QuantapDACStateFields;

enum {
    quantapDACStateOpResetPrerollFields = 1,
    quantapDACStateOpSetPreRollMet = 2,
    quantapDACStateOpSetIntegerDecline = 3,
    quantapDACStateOpClearIntegerDecline = 4,
    quantapDACStateOpSetGapFading = 5
};

typedef struct QuantapDACEgressSensors {
    int32_t live;
    int32_t exclusive;
    int32_t ringAtWant;
    int32_t renderingOK;
    int32_t clientOK;
    int32_t physicalOK;
    uint32_t outputDeviceID;
    int32_t reserved;
} QuantapDACEgressSensors;

typedef struct QuantapDACState QuantapDACState;

QuantapDACState* quantap_dac_state_create(void);
void quantap_dac_state_destroy(QuantapDACState* state);
void quantap_dac_state_publish(QuantapDACState* state, const QuantapDACStateFields* fields);
void quantap_dac_state_read(QuantapDACState* state, QuantapDACStateFields* out);
void quantap_dac_state_egress_sensors(
    QuantapDACState* state,
    double wantRate,
    int wantDepth,
    int wantChannels,
    int wantFloat,
    QuantapDACEgressSensors* out);

void quantap_dac_state_bind_ctx(void* ctx, QuantapDACState* state);
void quantap_dac_state_unbind_state(QuantapDACState* state);
QuantapDACState* quantap_dac_state_for_ctx(void* ctx);

void quantap_dac_state_apply_local(
    QuantapDACState* state,
    int32_t op,
    int32_t i0,
    int32_t status,
    double rateHz,
    float gapRestoreGain);

QUANTAP_EXTERN_C_END
