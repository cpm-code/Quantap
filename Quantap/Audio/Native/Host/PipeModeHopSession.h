#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// `applyPipeMode` / `applyPipeTransition` yield opcodes.
enum {
    quantapPipeModeHopHostDone = 0,
    quantapPipeModeHopHostSample = 771,
    quantapPipeModeHopHostUpdateProfile = 772,
    quantapPipeModeHopHostLogBlock = 773,
    quantapPipeModeHopHostSetUserChoseOff = 774,
    quantapPipeModeHopHostClearAutoOff = 775,
    quantapPipeModeHopHostSetPipeMode = 776,
    quantapPipeModeHopHostLogTransition = 777,
    quantapPipeModeHopHostClearHold = 778,
    quantapPipeModeHopHostSetSessionEnabled = 779,
    quantapPipeModeHopHostBumpOnGen = 780,
    quantapPipeModeHopHostClearUserChoseOff = 781,
    quantapPipeModeHopHostAllowOversampled = 782,
    quantapPipeModeHopHostClearDSPAB = 783,
    quantapPipeModeHopHostSetMultiplierOne = 784,
    quantapPipeModeHopHostBumpOffGen = 785,
    quantapPipeModeHopHostArmOffGate = 786,
    quantapPipeModeHopHostWritePrefs = 787,
    quantapPipeModeHopHostComputeMultiplier = 788,
    quantapPipeModeHopHostRefreshTapEgressLead = 789,
    quantapPipeModeHopHostAdoptLastStage = 790,
    quantapPipeModeHopHostLogEnabled = 791,
    quantapPipeModeHopHostPublishDelayVisual = 792,
    quantapPipeModeHopHostPushSettings = 793,
    quantapPipeModeHopHostApplyChain = 794,
    quantapPipeModeHopHostApplyVolume = 795,
    quantapPipeModeHopHostApplyBuffer = 796,
    quantapPipeModeHopHostLogReady = 797,
    quantapPipeModeHopHostSpawnOnPlan = 798,
    quantapPipeModeHopHostSpawnOffPlan = 799,
    quantapPipeModeHopHostApplyEffect = 800
};

enum {
    quantapPipeModeHopDutyNone = 0,
    quantapPipeModeHopDutyClearAutoOff = 1 << 0,
    quantapPipeModeHopDutySetPipeMode = 1 << 1,
    quantapPipeModeHopDutyClearHold = 1 << 2,
    quantapPipeModeHopDutySetSessionEnabled = 1 << 3,
    quantapPipeModeHopDutyBumpOnGen = 1 << 4,
    quantapPipeModeHopDutyClearUserChoseOff = 1 << 5,
    quantapPipeModeHopDutyAllowOversampled = 1 << 6,
    quantapPipeModeHopDutySetUserChoseOff = 1 << 7,
    quantapPipeModeHopDutyClearDSPAB = 1 << 8,
    quantapPipeModeHopDutySetMultiplierOne = 1 << 9,
    quantapPipeModeHopDutyBumpOffGen = 1 << 10,
    quantapPipeModeHopDutyArmOffGate = 1 << 11,
    quantapPipeModeHopDutyWriteLocalDACPrefs = 1 << 12,
    quantapPipeModeHopDutyUpdateProfile = 1 << 13,
    quantapPipeModeHopDutyLogBlock = 1 << 14,
    quantapPipeModeHopDutyComputeMultiplier = 1 << 15,
    quantapPipeModeHopDutyRefreshTapEgressLead = 1 << 16,
    quantapPipeModeHopDutyAdoptLastStage = 1 << 17,
    quantapPipeModeHopDutyLogEnabled = 1 << 18,
    quantapPipeModeHopDutyPublishDelayVisual = 1 << 19,
    quantapPipeModeHopDutyPushSettings = 1 << 20,
    quantapPipeModeHopDutyApplyChain = 1 << 21,
    quantapPipeModeHopDutyApplyVolume = 1 << 22,
    quantapPipeModeHopDutyApplyBuffer = 1 << 23,
    quantapPipeModeHopDutySpawnOnPlan = 1 << 24,
    quantapPipeModeHopDutySpawnOffPlan = 1 << 25
};

typedef struct QuantapPipeModeHopEffect {
    uint32_t duties;
    int32_t wantOn;
    int32_t pipeMode;
    int32_t profileOn;
    int32_t deferClient;
    int32_t deferShrink;
    int32_t willRebuild;
    char blockLog[160];
    char enabledLog[160];
    char transitionLog[192];
    char readyLog[128];
} QuantapPipeModeHopEffect;

/// Host Sample fills input facts; C++ fills output decision fields and `op`/`phase`.
typedef struct QuantapPipeModeHopSession {
    int32_t diagnosticPersist; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t persist;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wantOn;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionOn;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t engineOn;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeMode;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t blocked;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isPreview;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdIsHolding;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsReadyUSB;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t blockCode;         // cppcheck-suppress uninitMemberVarNoCtor
    char reason[96];
    int32_t cancelPending; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t armSessionNow; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t rebuild;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t deferShrink;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t deferClient;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t profileOn;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;         // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPipeModeHopSession;

/// Next host op. A null session returns Done.
void quantap_pipe_mode_hop_flow(void* _Nullable ctx);

int32_t quantap_pipe_mode_hop_session_step(
    QuantapPipeModeHopSession* _Nullable session);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapPipeModeHopLiveSampleIn {
    int32_t bitExactDiagnostic; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t persistIntent;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wantOn;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionOn;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t engineOn;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeMode;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t blocked;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t blockCode;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isPreview;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdIsHolding;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntPhase;          // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPipeModeHopLiveSampleIn;

void quantap_pipe_mode_hop_live_sample_fill(
    const QuantapPipeModeHopLiveSampleIn* _Nonnull in,
    QuantapPipeModeHopSession* _Nonnull session);

void quantap_pipe_mode_hop_bind_reason(
    QuantapPipeModeHopSession* _Nonnull session,
    const char* _Nullable reason);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Logs, prefs, and multipliers stay in the door; session HAL/fields fall through to the host.
void quantap_pipe_mode_hop_perform(
    void* _Nullable ctx,
    QuantapPipeModeHopSession* _Nullable session,
    int32_t op);

void quantap_pipe_mode_hop_collect_effect(
    QuantapPipeModeHopSession* _Nullable session,
    QuantapPipeModeHopEffect* _Nullable out);

void quantap_pipe_mode_hop_bind_effect(const QuantapPipeModeHopEffect* _Nullable effect);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
