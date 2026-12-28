#pragma once

#include <stdint.h>
#include "PackedPipeRebuildSession.h"
#include "SessionExecutionRunContext.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapDSPPrepareCommitKindOff = 0,
    quantapDSPPrepareCommitKindOn = 1
};

enum {
    quantapDSPPrepareCommitHostDone = 0,
    quantapDSPPrepareCommitHostStopDSP = 190,
    quantapDSPPrepareCommitHostSampleMay = 191,
    quantapDSPPrepareCommitHostLogAbort = 192,
    quantapDSPPrepareCommitHostRestoreAbort = 193,
    quantapDSPPrepareCommitHostPush = 194,
    quantapDSPPrepareCommitHostCommit = 195,
    quantapDSPPrepareCommitHostSampleAfter = 196,
    quantapDSPPrepareCommitHostApplyChain = 197,
    quantapDSPPrepareCommitHostApplyVolume = 198,
    quantapDSPPrepareCommitHostApplyBuffer = 199,
    quantapDSPPrepareCommitHostRebuild = 200,
    quantapDSPPrepareCommitHostApplyEffect = 201
};

enum {
    quantapDSPPrepareCommitDutyNone = 0,
    quantapDSPPrepareCommitDutyPush = 1 << 0,
    quantapDSPPrepareCommitDutyApplyChain = 1 << 1,
    quantapDSPPrepareCommitDutyApplyVolume = 1 << 2,
    quantapDSPPrepareCommitDutyApplyBuffer = 1 << 3
};

enum {
    quantapDSPPrepareCommitPhaseTail = 0,
    quantapDSPPrepareCommitPhaseRebuild = 1,
    quantapDSPPrepareCommitPhaseAfterKernel = 2,
    quantapDSPPrepareCommitPhaseDone = 3
};

typedef struct QuantapDSPPrepareCommitSession {
    int32_t kind;                     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t mayCommit;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionOn;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t deferShrink;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t willRebuild;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateOpen;                 // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;                       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;                    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tail;                     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t aborting;                 // cppcheck-suppress uninitMemberVarNoCtor
    int32_t needsFacts;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t rebuildKernel;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t afterOffProgram;          // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t jobGeneration;           // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t currentGeneration;       // cppcheck-suppress uninitMemberVarNoCtor
    double mixHz;                     // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t offEpoch;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t armPipeCommitKind;        // cppcheck-suppress uninitMemberVarNoCtor
    double armPipeCommitMixHz;        // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t armPipeCommitGen;        // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t armPipeCommitOffEpoch;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t armPipeCommitUseOffEpoch; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPPrepareCommitSession;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Direct host execution when `hostCtx != NULL`.
void quantap_dsp_prepare_commit_publish(
    void* _Nullable hostCtx,
    QuantapDSPPrepareCommitSession* _Nullable facts,
    const QuantapPackedPipeRebuildSession* _Nullable rebuild);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
const char* quantap_dsp_prepare_commit_volume_gate_label(int32_t kind);

int32_t quantap_dsp_prepare_commit_on_will_rebuild(
    int32_t isStreaming,
    int32_t targetRateOK,
    int32_t pipeMatches);

void quantap_dsp_prepare_commit_sample_after_fill(
    int32_t kind,
    int32_t isStreaming,
    int32_t targetRateOK,
    int32_t pipeMatches,
    char* labelBuf,
    int32_t labelCap,
    int32_t* outWillRebuild);

int32_t quantap_dsp_prepare_commit_pipe_commit_kind(int32_t kind);
#endif

int32_t quantap_dsp_prepare_commit_off_abort_log_format(
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_prepare_commit_on_abort_log_format(
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap);
#endif

int32_t quantap_dsp_prepare_commit_restore_after_abort_log_format(
    uint64_t jobGeneration,
    char* buf,
    int32_t cap);

typedef struct QuantapDSPPrepareCommitSampleMayIn {
    int32_t kind;
    uint64_t jobGeneration;
    uint64_t currentGeneration;
    int32_t sessionDSPOn;
    double mixHz;
    uint64_t offEpoch;
} QuantapDSPPrepareCommitSampleMayIn;

void quantap_dsp_prepare_commit_sample_may_fill(
    const QuantapDSPPrepareCommitSampleMayIn* in,
    QuantapDSPPrepareCommitSession* out);

typedef struct QuantapDSPPrepareCommitSampleAfterIn {
    int32_t kind;
    int32_t sessionOn;
    int32_t isStreaming;
    int32_t gridPhase;
    double targetHz;
    double minRate;
    int32_t pipeMatches;
} QuantapDSPPrepareCommitSampleAfterIn;

typedef struct QuantapDSPPrepareCommitSampleAfterOut {
    int32_t targetRateOK;
    int32_t gateOpen;
    int32_t willRebuild;
    int32_t shouldLogHold;
    char holdLog[192];
} QuantapDSPPrepareCommitSampleAfterOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_prepare_commit_sample_after_host(
    const QuantapDSPPrepareCommitSampleAfterIn* in,
    QuantapDSPPrepareCommitSampleAfterOut* out);
#endif

void quantap_dsp_prepare_commit_sample_after_bind(
    const QuantapDSPPrepareCommitSampleAfterIn* in,
    QuantapDSPPrepareCommitSession* session,
    QuantapDSPPrepareCommitSampleAfterOut* out);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_prepare_commit_log_abort_line(
    int32_t kind,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_prepare_commit_perform_is_prepare_op(int32_t op);

void quantap_dsp_prepare_commit_arm(
    uint64_t jobGeneration, uint64_t offEpoch, int32_t hasMixHz, double mixHz);

void quantap_dsp_prepare_commit_perform(
    void* _Nullable ctx, int32_t op, QuantapDSPPrepareCommitSession* _Nullable session);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
