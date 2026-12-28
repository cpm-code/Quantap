#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapDSPMultiplierHostDone = 0,
    quantapDSPMultiplierHostSampleEnable = 591,
    quantapDSPMultiplierHostClamp = 592,
    quantapDSPMultiplierHostSampleApply = 593,
    quantapDSPMultiplierHostApply = 594,
    quantapDSPMultiplierHostSyncAB = 595,
    quantapDSPMultiplierHostLog = 596,
    quantapDSPMultiplierHostReconfigure = 597,
    quantapDSPMultiplierHostApplyEffect = 598
};

enum {
    quantapDSPMultiplierDutyNone = 0,
    quantapDSPMultiplierDutyClamp = 1 << 0,
    quantapDSPMultiplierDutyApply = 1 << 1,
    quantapDSPMultiplierDutySyncAB = 1 << 2
};

enum {
    quantapDSPMultiplierLogAuto = 1,
    quantapDSPMultiplierLogManual = 2
};

typedef struct QuantapDSPMultiplierSession {
    int32_t sessionOn;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t didClamp;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t liveMultiplier;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t mayEnable;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t changed;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t reconfigure;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isPreview;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dspLoopIsLive;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isAuto;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t maxRendererRate; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t logKind;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t capsUnresolved;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;           // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPMultiplierSession;

void quantap_dsp_multiplier_flow(void* _Nullable ctx);
void quantap_dsp_multiplier_apply(
    void* _Nullable ctx, double hz, int bits, int channels, int reconfigure);
int quantap_dsp_multiplier_take(
    double* _Nullable hz, int* _Nullable bits, int* _Nullable channels, int* _Nullable reconfigure);

typedef struct QuantapDSPMultiplierApplySampleIn {
    double musicHz;
    int32_t modeTyped;
    int32_t modeFactorOrZero;
    int32_t modeRaw;
    int32_t currentMultiplier;
    int32_t isPreview;
    int32_t dspLoopIsLive;
    int32_t isAuto;
    int32_t capsUnknown;
    int32_t ratesEmpty;
    int32_t pcmRateOpen;
    int32_t noSharedModes;
    int32_t maxRendererRate;
    const double* _Nullable rates;
    int32_t rateCount;
    const double* _Nullable modeRates;
    const int* _Nullable modeDepths;
    int32_t modeCount;
    const int* _Nullable bitDepths;
    int32_t depthCount;
    const int* _Nullable allowed;
    int32_t allowedCount;
} QuantapDSPMultiplierApplySampleIn;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_multiplier_apply_sample_fill(
    const QuantapDSPMultiplierApplySampleIn* _Nullable in,
    QuantapDSPMultiplierSession* _Nullable session);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapDSPMultiplierSampleEnableIn {
    int32_t sessionOn; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t blocked;   // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPMultiplierSampleEnableIn;

void quantap_dsp_multiplier_sample_preamble(
    int32_t reconfigure, QuantapDSPMultiplierSession* _Nullable session);

void quantap_dsp_multiplier_sample_policy_fill(
    int32_t op,
    const QuantapDSPMultiplierSampleEnableIn* _Nullable enableIn,
    const QuantapDSPMultiplierApplySampleIn* _Nullable applyIn,
    QuantapDSPMultiplierSession* _Nullable session);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_multiplier_perform(
    void* _Nullable ctx, int32_t op, QuantapDSPMultiplierSession* _Nullable session);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
