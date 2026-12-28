#pragma once

#include <stdint.h>
#include "PolicyTables.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapPackedPipeRebuildReasonCap = 96,
    quantapPackedPipeRebuildShortLabelCap = 48,
};

enum {
    quantapPackedPipeRebuildHostDone = 0,
    quantapPackedPipeRebuildHostSample = 220,
    quantapPackedPipeRebuildHostAssignFormat = 221,
    quantapPackedPipeRebuildHostSyncUI = 222,
    quantapPackedPipeRebuildHostReconfigure = 223,
    quantapPackedPipeRebuildHostRebuildDownstream = 224,
    quantapPackedPipeRebuildHostSampleMixLive = 225,
    quantapPackedPipeRebuildHostAdoptNoRestamp = 226,
    quantapPackedPipeRebuildHostDiscontinuity = 227,
    quantapPackedPipeRebuildHostAdopt = 228,
    quantapPackedPipeRebuildHostClaimLocal = 229,
    quantapPackedPipeRebuildHostHogClock = 230,
    quantapPackedPipeRebuildHostOpenNominalOrHold = 231,
    quantapPackedPipeRebuildHostLog = 232,
    quantapPackedPipeRebuildHostApplyEffect = 233
};

enum {
    quantapPackedPipeRebuildDutyNone = 0,
    quantapPackedPipeRebuildDutyAssignFormat = 1 << 0,
    quantapPackedPipeRebuildDutyRebuildDownstream = 1 << 1,
    quantapPackedPipeRebuildDutyAdoptNoRestamp = 1 << 2,
    quantapPackedPipeRebuildDutyClaimLocal = 1 << 3,
    quantapPackedPipeRebuildDutyHogClock = 1 << 4,
    quantapPackedPipeRebuildDutyOpenNominalOrHold = 1 << 5,
    quantapPackedPipeRebuildDutySyncUI = 1 << 6
};

/// Host sets `rebuildKernel` and `afterOffProgram` before step 1.
typedef struct QuantapPackedPipeRebuildSession {
    int32_t rebuildKernel;                                        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t afterOffProgram;                                      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t lifecycleBlocks;                                      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetRateOK;                                         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isStreaming;                                          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeMatches;                                          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sessionOn;                                            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dacEngaged;                                           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t usbSets;                                              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t idleShouldClaim;                                      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t usesLocalDAC;                                         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t mayWriteClock;                                        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;                                                   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;                                                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t fadeThenWipe;                                         // cppcheck-suppress uninitMemberVarNoCtor
    double targetRate;                                            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetBits;                                           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetChannels;                                       // cppcheck-suppress uninitMemberVarNoCtor
    double tapRate;                                               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapBits;                                              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapChannels;                                          // cppcheck-suppress uninitMemberVarNoCtor
    char reason[quantapPackedPipeRebuildReasonCap];               // cppcheck-suppress uninitMemberVarNoCtor
    char targetShortLabel[quantapPackedPipeRebuildShortLabelCap]; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPackedPipeRebuildSession;

typedef struct QuantapDownstreamPipeFacts {
    double targetRate;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetBits;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetChannels;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isFloat;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t bytesPerFrame;     // cppcheck-suppress uninitMemberVarNoCtor
    double tapRate;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t fadeThenWipe;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t needsFanout;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t packHold;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t httpHold;          // cppcheck-suppress uninitMemberVarNoCtor
    double packCeilingSeconds; // cppcheck-suppress uninitMemberVarNoCtor
    double httpCeilingSeconds; // cppcheck-suppress uninitMemberVarNoCtor
    /// DAC-side live fill ceiling applied to local renderer ring on reset.
    double rendererCeilingSeconds; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t contentBits;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapBits;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapChannels;           // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDownstreamPipeFacts;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_run_rebuild_downstream(void* _Nullable ctx);

/// `skipHostChrome` 1 skips the host perform and leaves `quantap_downstream_host` reads for the caller.
void quantap_run_rebuild_downstream_with_facts(
    void* _Nullable ctx,
    const QuantapDownstreamPipeFacts* _Nullable facts,
    int32_t skipHostChrome);

int quantap_packed_pipe_apply(
    double rate, int bits, int channels, int bytesPerFrame, int contentBits);
#endif

/// Null `open` reads chrome/faded only; non-null `open` returns whether Ready output should run.
void quantap_downstream_host(
    int32_t* _Nullable chromeOnly,
    int32_t* _Nullable faded,
    int32_t* _Nullable open,
    int32_t* _Nullable audioDone,
    uint64_t* _Nullable generation,
    int32_t* _Nullable packNoted,
    int32_t* _Nullable httpNoted);

typedef struct QuantapPackedPipeDepthInputs {
    int32_t musicBitsValue;
    int32_t dspOnFlag;
    int32_t always24Flag;
    int32_t always32Flag;
    int32_t rendererMaxValue;
    int32_t dspOutputBitsValue;
} QuantapPackedPipeDepthInputs;

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapPackedPipeRebuildSampleBindIn {
    QuantapTapLifeSnap life;
    int32_t usesLocalDAC;
    int32_t isExclusive;
    int32_t isLive;
    int32_t monitorLive;
    int32_t huntPhase;
    int32_t streaming;
    int32_t digitallySilent;
    int32_t sessionOn;
    int32_t pipeMatches;
    double minRate;
    double targetRate;
    int32_t targetBits;
    int32_t targetChannels;
    double tapRate;
    int32_t tapBits;
    int32_t tapChannels;
    const char* _Nullable reason;
    const char* _Nullable targetShortLabel;
} QuantapPackedPipeRebuildSampleBindIn;

typedef struct QuantapPackedPipeRebuildMixLiveSampleIn {
    int32_t sourceToSinkLive;
    int32_t clockMatches;
    int32_t clientMatches;
    int32_t ringMatches;
    int32_t afterOffProgram;
} QuantapPackedPipeRebuildMixLiveSampleIn;

typedef struct QuantapPackedPipeRebuildSampleBindOut {
    int32_t reserved;
} QuantapPackedPipeRebuildSampleBindOut;

void quantap_packed_pipe_rebuild_sample_bind(
    const QuantapPackedPipeRebuildSampleBindIn* _Nullable in,
    QuantapPackedPipeRebuildSession* _Nullable session,
    QuantapPackedPipeRebuildSampleBindOut* _Nullable bindOut);

void quantap_packed_pipe_rebuild_mix_live_sample_bind(
    const QuantapPackedPipeRebuildMixLiveSampleIn* _Nullable in,
    QuantapPackedPipeRebuildSession* _Nullable session);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_packed_pipe_rebuild_perform_is_duty(int32_t op);

void quantap_packed_pipe_rebuild_perform(
    void* _Nullable ctx, int32_t op, const QuantapPackedPipeRebuildSession* _Nullable session);

void quantap_packed_pipe_rebuild_apply_effect(
    void* _Nullable ctx,
    uint32_t duties);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
