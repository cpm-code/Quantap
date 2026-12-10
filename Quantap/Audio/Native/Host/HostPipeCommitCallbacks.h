#pragma once

#include <stdint.h>

#include "DACDeadline.h"
#include "USBPhysicalFormatDoor.h"
#include "HostHuntPackCallbacks.h"
#include "HostPostLockCallbacks.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapEgressSession;

enum { quantapPrefsTypeInt = 1 };

enum {
    quantapHostSamplePrepareMay = 7,
    quantapHostSamplePrepareAfter = 8,
    quantapHostSampleMuteSwitch = 9,
    quantapHostSamplePackedRebuild = 10,
    quantapHostSamplePackedRebuildMixLive = 11,
    quantapHostSampleDSPTapClockAdopt = 19,
    quantapHostSampleDSPMultiplier = 24,
    quantapHostSamplePipeCommit = 25,
    quantapHostSamplePipeReadyHandoff = 26,
    quantapHostSampleReadyOutput = 28,
    quantapHostSampleEgress = 29,
    quantapHostSamplePipeModeHop = 30,
    quantapHostSamplePrepareTail = 36,
    quantapHostSamplePipelineHTTP = 37,
    quantapHostSampleDownstreamPipe = 38,
    quantapHostSampleRestore = 39,
    quantapHostSamplePipeModeExec = 40,
    quantapHostSamplePipeModeExecPrepare = 41
};

enum {
    quantapHostTextRebuildReason = 1,
    quantapHostTextFormatLog = 2
};

typedef struct QuantapPrefsValue {
    int32_t present;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t intValue; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPrefsValue;

/// Coalesced host-effect payload owned by C++ for the duration of a single-hop host perform.
typedef struct QuantapHostEffect {
    int32_t action;         // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t duties;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t liveMultiplier; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t didClamp;       // cppcheck-suppress uninitMemberVarNoCtor
    double mixHz;           // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostEffect;

typedef struct QuantapHostPipeCommitCallbacks {
    void (*_Nullable prefsWrite)(
        void* ctx, const char* key, int32_t type, const QuantapPrefsValue* value);
    void (*_Nullable sample)(void* ctx, int32_t kind, void* facts);
    void (*_Nullable perform)(void* ctx, int32_t action);
    void (*_Nullable setText)(void* ctx, int32_t slot, const char* text);
    void (*_Nullable flowPush)(void* ctx);
    void (*_Nullable flowPop)(void* ctx);
    /// Non-zero when registered by the live session host; 0 in mock native tests.
    int32_t sessionHostBound;
    /// Optional test hook when a session flow triggers a reconfigure.
    void (*_Nullable runReconfigure)(void* _Nullable ctx);
    QuantapHostHuntPack huntPack; // cppcheck-suppress uninitMemberVarNoCtor
    QuantapHostPostLock postLock; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostPipeCommitCallbacks;

void quantap_host_pipe_commit_callbacks_register(
    const QuantapHostPipeCommitCallbacks* _Nullable callbacks);

void quantap_host_sample(void* _Nullable ctx, int32_t kind, void* _Nullable facts);
void quantap_host_perform(void* _Nullable ctx, int32_t action);
void quantap_host_perform_effect(
    void* _Nullable ctx, int32_t action, QuantapHostEffect* _Nonnull effect);
const QuantapHostEffect* _Nullable quantap_host_pipe_bound_effect(void);
void quantap_host_pipe_note_effect_clamped(int32_t didClamp);
void quantap_host_prefs_write_int(void* _Nullable ctx, const char* key, int32_t value);
void quantap_host_set_text(void* _Nullable ctx, int32_t slot, const char* _Nullable text);
// Nested flows need distinct scratch frames while a host perform has one open.
void quantap_host_flow_push(void* _Nullable ctx);
void quantap_host_flow_pop(void* _Nullable ctx);

/// Bound session (or test stand-in) for the Control-thread PipeMode step flow.
void quantap_host_pipe_bind_ctx(void* _Nullable ctx);
void* _Nullable quantap_host_pipe_bound_ctx(void);

/// Non-zero when a production session host is bound for `ctx`.
int32_t quantap_host_session_bound(const void* _Nullable ctx);
/// 1 when a production session host handled reconfigure.
int32_t quantap_host_reconfigure_capture(void* _Nullable ctx);
/// Reconfigure capture engine, or `perform` action when no engine is registered (tests).
void quantap_host_reconfigure_or_perform(void* _Nullable ctx, int32_t action);

void quantap_dsp_prepare_commit_flow(
    void* _Nullable ctx,
    int32_t kind,
    int32_t deferShrink,
    int32_t willRebuild);
void quantap_pipe_mute_switch_flow(void* _Nullable ctx);
int32_t quantap_pipe_mute_switch_kind(void);
int32_t quantap_pipe_mute_switch_is_streaming(void);
void quantap_packed_pipe_rebuild_flow(
    void* _Nullable ctx,
    const char* _Nullable reason,
    int32_t rebuildKernel,
    int32_t afterOffProgram);
void quantap_dsp_tap_clock_adopt_flow(void* _Nullable ctx);
void quantap_dsp_multiplier_flow(void* _Nullable ctx);
void quantap_pipe_commit_flow(void* _Nullable ctx);
void quantap_pipe_ready_handoff_flow(void* _Nullable ctx);
void quantap_ready_output_flow(void* _Nullable ctx);
void quantap_egress_flow(void* _Nullable ctx);
void quantap_pipe_mode_hop_flow(void* _Nullable ctx);
struct QuantapPipeModeActionPlan;
void quantap_pipe_mode_action_apply_flow(
    void* _Nullable ctx,
    const struct QuantapPipeModeActionPlan* _Nullable plan,
    const char* _Nullable reason);

QUANTAP_C_BRIDGE_END

#ifdef __cplusplus
struct HostFlowScope {
    void* _Nullable mCtx;

    explicit HostFlowScope(void* _Nullable ctx) : mCtx(ctx) { quantap_host_flow_push(ctx); }

    ~HostFlowScope() { quantap_host_flow_pop(mCtx); }

    HostFlowScope(const HostFlowScope&) = delete;
    HostFlowScope& operator=(const HostFlowScope&) = delete;
};
#endif
