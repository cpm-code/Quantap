#pragma once

#include "DACControl.h"
#include "PolicyTables.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// `restorePlaybackAfterPipeModeReady` yield opcodes (host performs each yield).
enum {
    quantapPipeReadyHandoffHostDone = 0,
    quantapPipeReadyHandoffHostLog = 651,
    quantapPipeReadyHandoffHostHold = 652,
    quantapPipeReadyHandoffHostSetMixHuntWait = 653,
    quantapPipeReadyHandoffHostSetHuntCause = 654,
    quantapPipeReadyHandoffHostMonitoring = 655,
    quantapPipeReadyHandoffHostClearHold = 656,
    quantapPipeReadyHandoffHostWaitDAC = 657,
    quantapPipeReadyHandoffHostRetryEgress = 658,
    quantapPipeReadyHandoffHostReenter = 659,
    quantapPipeReadyHandoffHostPlayZero = 660,
    quantapPipeReadyHandoffHostUnmuteApply = 661,
    quantapPipeReadyHandoffHostUnmuteSide = 662,
    quantapPipeReadyHandoffHostRestore = 663
};

enum {
    quantapPipeReadyHandoffLogDeferred = 1,
    quantapPipeReadyHandoffLogDACNotRendering = 2,
    quantapPipeReadyHandoffLogPlayZeroHeld = 3,
    quantapPipeReadyHandoffLogFlushIncomplete = 4,
    quantapPipeReadyHandoffLogUnmuteHeld = 5
};

enum {
    quantapPipeReadyHandoffReenterPlayZero = 1,
    quantapPipeReadyHandoffReenterUnmute = 2
};

/// Host fills input facts (`present`..`targetHz`) before step 1; step ops populate state fields.
typedef struct QuantapPipeReadyHandoffSession {
    int32_t present;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsReadyUnmute; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t scrubPending;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t localDACMode;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dacLive;          // cppcheck-suppress uninitMemberVarNoCtor
    double targetHz;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wasHeld;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dacReady;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateOpen;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsUntilLock;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntPhase;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playZeroDone;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t restored;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t logKind;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t reenterKind;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetBits;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t targetChannels;   // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPipeReadyHandoffSession;

/// Next host op. A null session returns Done.
void quantap_pipe_ready_handoff_flow(void* _Nullable ctx);

typedef struct QuantapRestoreFacts {
    int32_t huntPhase;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t held;                   // cppcheck-suppress uninitMemberVarNoCtor
    float gain;                     // cppcheck-suppress uninitMemberVarNoCtor
    QuantapDACVolumeRequest volume; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapRestoreFacts;

void quantap_pipe_ready_handoff_flow_presampled(
    void* _Nullable ctx,
    QuantapPipeReadyHandoffSession* _Nullable session,
    const QuantapRestoreFacts* _Nullable restore,
    int32_t* _Nullable outRestored);

int quantap_play_path_finish_restore(int held);
/// 0/1 when C++ finished restore. -1 when the host perform wrote the session.
int quantap_restore_run(void* _Nullable ctx, int32_t op);
int quantap_restore_run_held(void* _Nullable ctx, int32_t op, int32_t held);

int32_t quantap_pipe_ready_handoff_session_step(
    QuantapPipeReadyHandoffSession* _Nullable session);

/// 1 when this op is the DAC-not-rendering close and go-live already owns the DAC.
int quantap_pipe_ready_handoff_skip_dac_fail_close(
    const QuantapPipeReadyHandoffSession* _Nullable session, int32_t op);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

/// Refreshes session facts; `firstFill` samples initial policy when session was nil.
void quantap_pipe_ready_handoff_sample_fill(
    void* _Nullable ctx,
    QuantapPipeReadyHandoffSession* _Nonnull session,
    int32_t firstFill);

/// Runs a host-ready perform op. Returns 1 when handled here.
int quantap_pipe_ready_handoff_perform(
    void* _Nullable ctx,
    QuantapPipeReadyHandoffSession* _Nullable session,
    int32_t op);

#ifdef __cplusplus
}
#endif
