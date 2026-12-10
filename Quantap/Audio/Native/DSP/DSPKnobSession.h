#pragma once

#include "DSPPersistedSettingsDoor.h"
#include "HostPipeSamplePolicyDoor.h"
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapDSPKnobKindFilterLength = 1,
    quantapDSPKnobKindPassband = 2,
    quantapDSPKnobKindAllowImaging = 3,
    quantapDSPKnobKindSoloDelta = 4,
    quantapDSPKnobKindPhase = 5,
    quantapDSPKnobKindPrototype = 6,
    quantapDSPKnobKindPhaseMath = 7,
    quantapDSPKnobKindHybridSplit = 8,
    quantapDSPKnobKindConvolve = 9,
    quantapDSPKnobKindSoloGuide = 10
};

int32_t quantap_dsp_knob_compatible_applies(
    int32_t kind, int32_t phase, int32_t convolve, int32_t multiplier);

typedef struct QuantapDSPKnobStage {
    int32_t taps;
    int32_t hasPassband;
    int32_t passband;
    int32_t hasImaging;
    int32_t imaging;
    int32_t hasSolo;
    int32_t solo;
    int32_t hasWantOn;
    int32_t wantOn;
    int32_t hasPhase;
    int32_t phase;
    int32_t hasPrototype;
    int32_t prototype;
    int32_t hasPhaseMath;
    int32_t phaseMath;
    int32_t hasHybridSplit;
    int32_t hybridSplit;
    int32_t hasConvolve;
    int32_t convolve;
} QuantapDSPKnobStage;

typedef struct QuantapDSPKnobLiveSnap {
    int32_t phase;
    int32_t convolve;
    int32_t solo;
    int32_t passband;
    int32_t imaging;
    int32_t prototype;
    int32_t phaseMath;
    int32_t hybridSplit;
    int32_t filterLength;
    int32_t multiplier;
    int32_t multiplierMode;
} QuantapDSPKnobLiveSnap;

typedef struct QuantapDSPKnobSampleWork {
    int32_t kind;
    QuantapDSPKnobStage stage;
    QuantapDSPKnobLiveSnap live;
    int32_t isPreview;
    int32_t applies;
    int32_t changed;
    int32_t wantOn;
    int32_t phaseChanged;
    int32_t nextTaps;
    int32_t nextPassband;
    int32_t nextImaging;
    int32_t nextSolo;
    int32_t nextPhase;
    int32_t nextConvolve;
    int32_t nextPrototype;
    int32_t nextPhaseMath;
    int32_t nextHybridSplit;
    int32_t writesPrefsEarly;
    int32_t writesPrefsLate;
    int32_t publishesDelay;
    int32_t syncsAB;
    char logLine[128];
} QuantapDSPKnobSampleWork;

void quantap_dsp_knob_sample_policy_fill(QuantapDSPKnobSampleWork* _Nonnull work);
int32_t quantap_dsp_knob_log_line(
    int32_t kind, const QuantapDSPKnobSampleWork* _Nonnull work, char* _Nonnull buf, int32_t cap);

typedef struct QuantapDSPUserConfigPresetIn {
    int32_t configOn;
    int32_t mode;
    int32_t taps;
    int32_t phase;
    int32_t passband;
    int32_t imaging;
    int32_t prototype;
    int32_t phaseMath;
    int32_t hybridSplit;
    int32_t convolve;
} QuantapDSPUserConfigPresetIn;

typedef struct QuantapDSPUserConfigSamplePolicyIn {
    int32_t hasPreset;
    int32_t sessionOn;
    int32_t isPreview;
    int32_t liveMultiplier;
    QuantapDSPPersistedKnobs liveKnobs;
    QuantapDSPUserConfigPresetIn preset;
    const char* _Nullable configName;
} QuantapDSPUserConfigSamplePolicyIn;

typedef struct QuantapDSPUserConfigPlanOut {
    int32_t matches;
    int32_t configOn;
    int32_t enableChanged;
    int32_t wantOn;
    int32_t isPreview;
    int32_t rebuilds;
    QuantapDSPPersistedKnobs nextKnobs;
    char logLine[160];
} QuantapDSPUserConfigPlanOut;

void quantap_dsp_user_config_decide(
    const QuantapDSPUserConfigSamplePolicyIn* _Nullable in,
    QuantapDSPUserConfigPlanOut* _Nullable out);

typedef struct QuantapDSPMultiplierModePlanOut {
    int32_t noop;
    int32_t clamped;
    int32_t writePrefs;
} QuantapDSPMultiplierModePlanOut;

void quantap_dsp_multiplier_mode_decide(
    const QuantapDSPMultiplierModeSamplePolicyIn* _Nullable in,
    QuantapDSPMultiplierModePlanOut* _Nullable out);

QUANTAP_C_BRIDGE_END
