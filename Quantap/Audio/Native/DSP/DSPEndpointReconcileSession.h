#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapDSPEndpointReconcileLogHeal = 1,
    quantapDSPEndpointReconcileLogAbort = 2,
    quantapDSPEndpointReconcileLogRestored = 3
};

typedef struct QuantapDSPEndpointReconcileSamplePolicyIn {
    int32_t sessionOn;
    int32_t blocked;
    int32_t userChoseOff;
    int32_t hasGlobal;
    int32_t global;
    int32_t huntPhase;
    int32_t usesLocalDAC;
    int32_t isPreview;
    int32_t hasRowDSPEnabled;
    int32_t rowDSPEnabled;
    int32_t rowHasMode;
    int32_t rowMode;
    int32_t rowHasBits;
    int32_t rowBits;
    int32_t currentMode;
    int32_t currentBits;
    int32_t rendererMaxBits;
} QuantapDSPEndpointReconcileSamplePolicyIn;

typedef struct QuantapDSPEndpointReconcilePlanOut {
    int32_t noop;
    int32_t clampOff;
    int32_t restore;
    int32_t healPersist;
    int32_t applyStoredBits;
    int32_t writeBitsPrefs;
    int32_t storedBits;
    int32_t rendererMaxBits;
    int32_t logKind;
    char logLine[192];
} QuantapDSPEndpointReconcilePlanOut;

void quantap_dsp_endpoint_reconcile_decide(
    const QuantapDSPEndpointReconcileSamplePolicyIn* _Nullable in,
    QuantapDSPEndpointReconcilePlanOut* _Nullable out);

QUANTAP_C_BRIDGE_END
