#pragma once

#include "DSPPersistedSettingsBridge.h"
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum { quantapDSPRestoreRawCap = 64 };

/// UserDefaults facts plus session chrome read by `restoreDSP()`.
typedef struct QuantapDSPRestoreSamplePolicyIn {
    int32_t hasEnabled;
    int32_t enabled;
    int32_t hasMode;
    int32_t mode;
    int32_t hasTaps;
    int32_t taps;
    int32_t hasPhaseRaw;
    char phaseRaw[quantapDSPRestoreRawCap];
    int32_t hasPassbandRaw;
    char passbandRaw[quantapDSPRestoreRawCap];
    int32_t hasImaging;
    int32_t imaging;
    int32_t hasSolo;
    int32_t solo;
    int32_t hasPrototypeRaw;
    char prototypeRaw[quantapDSPRestoreRawCap];
    int32_t hasPhaseMathRaw;
    char phaseMathRaw[quantapDSPRestoreRawCap];
    int32_t hasHybridSplitRaw;
    char hybridSplitRaw[quantapDSPRestoreRawCap];
    int32_t hasConvolveRaw;
    char convolveRaw[quantapDSPRestoreRawCap];
    int32_t hasStoredCeiling;
    double storedCeiling;
    int32_t hasStoredDither;
    char storedDither[quantapDSPRestoreRawCap];
    int32_t hasStoredConvolve;
    char storedConvolve[quantapDSPRestoreRawCap];
    int32_t hasStoredSolo;
    int32_t storedSolo;
    int32_t usesLocalDAC;
    int32_t isPreview;
    int32_t hasUIDEnabled;
    int32_t uidEnabled;
} QuantapDSPRestoreSamplePolicyIn;

typedef struct QuantapDSPRestorePlanOut {
    int32_t noop;
    QuantapDSPPersistedParameters restoredParameters;
    int32_t hasStoredCeiling;
    double storedCeilingDb;
    int32_t userChoseOff;
    int32_t pipeDSPOn;
    int32_t healPersist;
    int32_t allowOversampled;
    int32_t isPreview;
    int32_t rewriteDither;
    char ditherPersistBuf[quantapDSPRestoreRawCap];
    int32_t rewriteTaps;
    int32_t rewriteMode;
    int32_t rewriteConvolve;
    char convolvePersistBuf[quantapDSPRestoreRawCap];
    int32_t rewriteSolo;
    int32_t rewriteCeiling;
} QuantapDSPRestorePlanOut;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Pref rewrite flags from stored UserDefaults facts vs restored parameters.
/// Missing stored dither / taps / convolve / solo / ceiling rewrite;
/// missing multiplier mode does not.
void quantap_dsp_restore_rewrite_flags_fill(
    const struct QuantapDSPPersistedParameters* _Nullable restored,
    int32_t hasStoredTaps,
    int32_t storedTaps,
    int32_t hasStoredMode,
    int32_t storedMode,
    const char* _Nullable storedDither,
    const char* _Nullable storedConvolve,
    int32_t hasStoredSolo,
    int32_t storedSolo,
    int32_t hasStoredCeiling,
    double storedCeiling,
    QuantapDSPRestorePlanOut* _Nullable plan);
#endif

void quantap_dsp_restore_decide(
    const QuantapDSPRestoreSamplePolicyIn* _Nullable in,
    QuantapDSPRestorePlanOut* _Nullable out);

QUANTAP_C_BRIDGE_END
