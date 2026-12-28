#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Newer DSP generation aborts before USB; cold-start defer skips Off USB program.
enum {
    quantapPipeCommitKindOff = 0,
    quantapPipeCommitKindOn = 1
};

enum {
    quantapPipeCommitHostDone = 0,
    quantapPipeCommitHostCommitPacked = 611,
    quantapPipeCommitHostSample = 612,
    quantapPipeCommitHostAdoptMix = 613,
    quantapPipeCommitHostNoteDefer = 614,
    quantapPipeCommitHostReenter = 615,
    quantapPipeCommitHostNoteFinalZero = 616,
    quantapPipeCommitHostRequestEgress = 617,
    quantapPipeCommitHostAssert = 618,
    quantapPipeCommitHostLog = 619,
    quantapPipeCommitHostReconfigure = 620,
    quantapPipeCommitHostResolve = 621,
    quantapPipeCommitHostPublish = 622,
    quantapPipeCommitHostAdopt = 623,
    quantapPipeCommitHostRebuild = 624,
    quantapPipeCommitHostApplyEffect = 625
};

enum {
    quantapPipeCommitDutyNone = 0,
    quantapPipeCommitDutyAdoptMix = 1 << 0,
    quantapPipeCommitDutyPublishFormat = 1 << 1
};

enum {
    quantapPipeCommitLogDefer = 1,
    quantapPipeCommitLogOff = 2,
    quantapPipeCommitLogOnEgress = 3,
    quantapPipeCommitLogOnRebuild = 4
};

enum {
    quantapPipeCommitReenterOff = 1,
    quantapPipeCommitReenterOn = 2
};

/// Host sets `kind` and `jobGeneration` before step 1.
typedef struct QuantapPipeCommitSession {
    int32_t kind;                        // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t jobGeneration;              // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t currentGeneration;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionDSPOn;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t upsampling;                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t deferUSB;                    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeHzOk;                    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;                   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t needsRebuild;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateOpen;                    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t logKind;                     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t reenterKind;                 // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;                          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;                       // cppcheck-suppress uninitMemberVarNoCtor
    double mixHz;                        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeBits;                    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeChannels;                // cppcheck-suppress uninitMemberVarNoCtor
    double nativeHz;                     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t nativeBits;                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t nativeChannels;              // cppcheck-suppress uninitMemberVarNoCtor
    double packHz;                       // cppcheck-suppress uninitMemberVarNoCtor
    double stampedLogHz;                 // cppcheck-suppress uninitMemberVarNoCtor
    double intendedFinalEgressHz;        // cppcheck-suppress uninitMemberVarNoCtor
    double deferSupplementalHz;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleIsStreaming;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleSessionDSPOn;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleUpsampling;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleDeferColdStartUSB;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t samplePipeMatchesOutput;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleDACEngaged;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleClockMatchesPlayRate;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleClientMatchesPlayRate; // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t sampleCurrentGeneration;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleUpsampleMultiplier;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleResolvedLiveL;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sampleDesignMultiplier;      // cppcheck-suppress uninitMemberVarNoCtor
    double initialMixHz;                 // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPipeCommitSession;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_commit_flow(void* _Nullable ctx);
void quantap_pipe_commit_arm(int32_t kind, double mixHz, uint64_t jobGeneration);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapPipeCommitSwiftSampleIn {
    int32_t isStreaming;
    int32_t sessionDSPOn;
    int32_t upsampling;
    int32_t deferColdStartUSB;
    int32_t pipeMatchesOutput;
    int32_t dacLive;
    int32_t dacExclusive;
    int32_t monitorLive;
    int32_t clockMatchesPlayRate;
    int32_t clientMatchesPlayRate;
    uint64_t currentGeneration;
    double packHz;
    double stampedLogHz;
    double intendedFinalEgressHz;
    double pipeHz;
    int32_t upsampleMultiplier;
    int32_t resolvedLiveL;
    int32_t designMultiplier;
} QuantapPipeCommitSwiftSampleIn;

typedef struct QuantapPipeCommitSampleHostIn {
    int32_t isStreaming;
    int32_t sessionDSPOn;
    int32_t upsampling;
    int32_t deferColdStartUSB;
    int32_t pipeMatchesOutput;
    int32_t dacEngaged;
    int32_t clockMatchesPlayRate;
    int32_t clientMatchesPlayRate;
    uint64_t currentGeneration;
    double packHz;
    double stampedLogHz;
    double intendedFinalEgressHz;
    int32_t upsampleMultiplier;
    int32_t resolvedLiveL;
    int32_t designMultiplier;
} QuantapPipeCommitSampleHostIn;

void quantap_pipe_commit_sample_host_fill(
    QuantapPipeCommitSession* _Nonnull session,
    const QuantapPipeCommitSwiftSampleIn* _Nonnull in);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_commit_sample_host_apply(
    QuantapPipeCommitSession* _Nonnull session,
    const QuantapPipeCommitSampleHostIn* _Nonnull in);

void quantap_pipe_commit_resolve_apply(QuantapPipeCommitSession* _Nonnull session);

double quantap_pipe_commit_defer_supplemental_final_hz(
    double pipeHz,
    double notedFinalHz,
    int32_t upsampleMultiplier,
    int32_t resolvedLiveL,
    int32_t designMultiplier);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_commit_perform(
    void* _Nullable ctx, int32_t op, QuantapPipeCommitSession* _Nullable session);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
