#pragma once

#include <stdint.h>

#include "DACDeadline.h"
#include "USBPhysicalFormatBridge.h"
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

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_sample(void* _Nullable ctx, int32_t kind, void* _Nullable facts);
void quantap_host_perform(void* _Nullable ctx, int32_t action);
#endif
void quantap_host_perform_effect(
    void* _Nullable ctx, int32_t action, QuantapHostEffect* _Nonnull effect);
const QuantapHostEffect* _Nullable quantap_host_pipe_bound_effect(void);
void quantap_host_pipe_note_effect_clamped(int32_t didClamp);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_prefs_write_int(void* _Nullable ctx, const char* key, int32_t value);
#endif
void quantap_host_set_text(void* _Nullable ctx, int32_t slot, const char* _Nullable text);
// Nested flows need distinct scratch frames while a host perform has one open.
void quantap_host_flow_push(void* _Nullable ctx);
void quantap_host_flow_pop(void* _Nullable ctx);

struct QuantapDSPTapClockAdoptSampleLiveIn;
struct QuantapPackedPipeRebuildSampleBindIn;
struct QuantapPackedPipeRebuildMixLiveSampleIn;
struct QuantapDownstreamPipeFacts;
struct QuantapPipelineHTTPFacts;
struct QuantapRestoreFacts;
struct QuantapDSPMultiplierSampleEnableIn;
struct QuantapDSPMultiplierApplySampleIn;
struct QuantapEgressSession;
struct QuantapPipeMuteSwitchSession;

typedef struct QuantapHostPipePrepareMayFacts {
    uint64_t currentGeneration; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionDSPOn;       // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostPipePrepareMayFacts;

typedef struct QuantapHostPipePrepareAfterFacts {
    int32_t sessionOn;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isStreaming;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gridPhase;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t onPipeMatches; // cppcheck-suppress uninitMemberVarNoCtor
    double onTargetHz;     // cppcheck-suppress uninitMemberVarNoCtor
    double offTargetHz;    // cppcheck-suppress uninitMemberVarNoCtor
    double minRate;        // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostPipePrepareAfterFacts;

typedef struct QuantapHostPipeReadyFormatFacts {
    double targetHz;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetBits;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetChannels; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostPipeReadyFormatFacts;

typedef struct QuantapHostPipePipeCommitFacts {
    double onHz;                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t onBits;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t onChannels;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t onIsFloat;            // cppcheck-suppress uninitMemberVarNoCtor
    double nativeHz;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t nativeBits;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t nativeChannels;       // cppcheck-suppress uninitMemberVarNoCtor
    double formatHz;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t formatBits;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t formatChannels;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t formatIsFloat;        // cppcheck-suppress uninitMemberVarNoCtor
    double httpHz;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t httpBits;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t httpChannels;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t httpIsFloat;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t hasDlna;              // cppcheck-suppress uninitMemberVarNoCtor
    double dlnaHz;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dlnaBits;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dlnaChannels;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dlnaIsFloat;          // cppcheck-suppress uninitMemberVarNoCtor
    double mixHzForDSPOff;        // cppcheck-suppress uninitMemberVarNoCtor
    double physicalHz;            // cppcheck-suppress uninitMemberVarNoCtor
    double clientHz;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isStreaming;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionDSPOn;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t upsampling;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t deferColdStartUSB;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dacLive;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dacExclusive;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t monitorLive;          // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t currentGeneration;   // cppcheck-suppress uninitMemberVarNoCtor
    double packHz;                // cppcheck-suppress uninitMemberVarNoCtor
    double egressPlayHz;          // cppcheck-suppress uninitMemberVarNoCtor
    double intendedFinalEgressHz; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t upsampleMultiplier;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t resolvedLiveL;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t designMultiplier;     // cppcheck-suppress uninitMemberVarNoCtor
    double minRate;               // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHostPipePipeCommitFacts;

void quantap_host_pipe_publish_tap_clock(
    const struct QuantapDSPTapClockAdoptSampleLiveIn* _Nullable in);
void quantap_host_pipe_publish_packed_rebuild(
    const struct QuantapPackedPipeRebuildSampleBindIn* _Nullable in);
void quantap_host_pipe_publish_packed_mix_live(
    const struct QuantapPackedPipeRebuildMixLiveSampleIn* _Nullable in);
void quantap_host_pipe_publish_downstream(
    const struct QuantapDownstreamPipeFacts* _Nullable facts);
void quantap_host_pipe_publish_pipeline_http(
    const struct QuantapPipelineHTTPFacts* _Nullable facts);
void quantap_host_pipe_publish_restore(const struct QuantapRestoreFacts* _Nullable facts);
void quantap_host_pipe_publish_multiplier(
    int32_t reconfigure,
    double musicHz,
    int32_t musicBits,
    int32_t musicChannels,
    const struct QuantapDSPMultiplierSampleEnableIn* _Nullable enableIn,
    const struct QuantapDSPMultiplierApplySampleIn* _Nullable applyIn);
void quantap_host_pipe_publish_egress(const struct QuantapEgressSession* _Nullable session);
void quantap_host_pipe_publish_prepare_may(
    const QuantapHostPipePrepareMayFacts* _Nullable facts);
void quantap_host_pipe_publish_prepare_after(
    const QuantapHostPipePrepareAfterFacts* _Nullable facts);
void quantap_host_pipe_publish_mute_switch(
    const struct QuantapPipeMuteSwitchSession* _Nullable facts);
void quantap_host_pipe_publish_ready_format(
    const QuantapHostPipeReadyFormatFacts* _Nullable facts);
void quantap_host_pipe_publish_pipe_commit(
    const QuantapHostPipePipeCommitFacts* _Nullable facts);
void quantap_host_pipe_publish_pipe_mode_hop(
    const struct QuantapPipeModeHopLiveSampleIn* _Nullable in,
    const char* _Nullable reason);
/// 1 when published multiplier music was copied out.
int quantap_host_pipe_copy_multiplier_music(
    double* _Nullable hz,
    int32_t* _Nullable bits,
    int32_t* _Nullable channels,
    int32_t* _Nullable reconfigure);
#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when `facts` was filled from the Main-published snapshot.
int quantap_host_pipe_sample_from_published(
    void* _Nullable ctx, int32_t kind, void* _Nullable facts);
int quantap_host_pipe_enqueue_perform_if_off_main(void* _Nullable ctx, int32_t action);
void quantap_host_pipe_publish_rebuild_reason(const char* _Nullable reason);
#endif
void quantap_host_pipe_drain_pending_performs(void);

/// Bound session (or test stand-in) for the Control-thread PipeMode step flow.
void quantap_host_pipe_bind_ctx(void* _Nullable ctx);
#if defined(__cplusplus) || !defined(__OBJC__)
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
#endif
void quantap_packed_pipe_rebuild_flow(
    void* _Nullable ctx,
    const char* _Nullable reason,
    int32_t rebuildKernel,
    int32_t afterOffProgram);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_tap_clock_adopt_flow(void* _Nullable ctx);
#endif
void quantap_dsp_multiplier_flow(void* _Nullable ctx);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_commit_flow(void* _Nullable ctx);
void quantap_pipe_ready_handoff_flow(void* _Nullable ctx);
void quantap_ready_output_flow(void* _Nullable ctx);
#endif
void quantap_egress_flow(void* _Nullable ctx);
void quantap_pipe_mode_hop_flow(void* _Nullable ctx);
struct QuantapPipeModeActionPlan;
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_mode_action_apply_flow(
    void* _Nullable ctx,
    const struct QuantapPipeModeActionPlan* _Nullable plan,
    const char* _Nullable reason);
#endif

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
