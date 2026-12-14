#pragma once

#include <stdint.h>

#include "MixPlaybackDoor.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Integer codes match Swift CaseIterable declaration order. `quantap_egress_session_step` owns `requestEgress` order.
enum {
    quantapDACIOPhaseReady = 0,
    quantapDACIOPhaseReopening = 1,
    quantapDACIOPhaseSettling = 2
};

enum {
    quantapDACDownstreamAbsent = 0,
    quantapDACDownstreamPresent = 1
};

enum {
    quantapDACClockSkipReadyMatched = 0,
    quantapDACClockSkipSettlingSame = 1,
    quantapDACClockSkipMixPendingFinal = 2,
    quantapDACClockProgram = 3
};

enum {
    quantapReadyOutputIdleHint = 0,
    quantapReadyOutputPlaySoft = 1,
    quantapReadyOutputPlayForce = 2
};

/// Resolve egress rate: Mix when DSP off; coalesce Mix→Mix×L when DSP on + L>1. Below-floor returns unchanged with snapped=0.
void quantap_egress_resolve(
    double wantHz,
    int bitDepth,
    int channels,
    double mixHz,
    int dspOn,
    int multiplier,
    double* outHz,
    int* outBitDepth,
    int* outChannels,
    int* outSnapped);

void quantap_egress_resolve_ready(
    double wantHz,
    int bitDepth,
    int channels,
    double readyR,
    double mixHz,
    int dspOn,
    int pipeReady,
    int multiplier,
    double* outHz,
    int* outBitDepth,
    int* outChannels,
    int* outSnapped);

int quantap_egress_ready_output_action(
    int isLocalDACMode, int ioLive, int isExclusive);

int quantap_egress_want_already_matches_resolve(
    double wantHz,
    double mixHz,
    int dspOn,
    int multiplier,
    int followed,
    double gatedRate,
    int gatedBlocked,
    int clockDecision);

/// Forbid coldStart once huntPlay programmed Mix/Mix×L for the lock.
int quantap_egress_must_forbid_cold_start(
    int ownsLockRate, double finalEgressHz, double playHz);

int quantap_dacio_rates_match(double a, double b);

int quantap_dacio_already_settled(double targetHz, double wantHz, int downstream);

int quantap_dacio_should_park_silent_keep_auhal(
    int phase, double targetHz, int downstream, int hasUnit);

int quantap_dacio_should_skip_mix_pending_final(
    double wantHz, double mixHz, double finalHz);

int quantap_dacio_clock_decision(
    int phase,
    double targetHz,
    double wantHz,
    int alreadyMatched,
    int downstream,
    double mixHz,
    double finalHz);

int quantap_dacio_may_restart_auhal(
    int phase,
    double targetHz,
    double wantHz,
    int clientRateMatched,
    int clockMatched,
    int downstream,
    double mixHz,
    double finalHz);

int quantap_dacio_after_mute_stop(void);

void quantap_dacio_after_clock_program_began(
    double wantHz, int* outPhase, double* outTargetHz);

void quantap_dacio_after_settled(
    double rateHz, int* outPhase, double* outTargetHz);

void quantap_dacio_after_physical_settle(
    double wantHz, double physicalHz, int hasPhysical,
    int* outPhase, double* outTargetHz);

void quantap_dacio_after_downstream_lost(int* outPhase, double* outTargetHz);

int quantap_dacio_should_mute_fade_on_pipe_adopt(
    int rateOwned, int digitallySilent);

int quantap_dacio_should_fade_out_before_silent_hold(
    int egressAccepting, float gain);

int quantap_dacio_may_program_egress(
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz);

int quantap_egress_snap_is_coalesce(double wroteHz, double wantHz);

void quantap_egress_format_snap_line(
    double wantHz,
    int wantBits,
    int wantChannels,
    double wroteHz,
    int wroteBits,
    int wroteChannels,
    int reasonCode,
    char* buf,
    int32_t cap);
void quantap_egress_format_commit_line(
    double rateHz, int reasonCode, int silent, char* buf, int32_t cap);

enum {
    quantapEgressSessionPlay = 0,
    quantapEgressSessionCoalesce = 1
};

enum {
    quantapEgressCoalesceOwnedR = 0,
    quantapEgressCoalescePendingOS = 1
};

enum {
    quantapEgressForceReasonNone = 0,
    quantapEgressForceReasonClient = 1,
    quantapEgressForceReasonRendering = 2,
    quantapEgressForceReasonPhysical = 3
};

int quantap_egress_forces_program_when_ring_miss(int ringAtWant);

/// Want is Mix while `finalHz` is armed Mix×L — session may coalesce Mix USB.
int quantap_egress_pending_os_final(double wantHz, double mixHz, double finalHz);

int quantap_egress_may_program_egress_session(
    int ringAtWant,
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz);

int quantap_egress_session_play_when_may_program_denied(
    double wantHz,
    double mixHz,
    double finalHz,
    int clientOk,
    int renderingOk,
    int physicalOk,
    int* outCoalesceKind,
    int* outForceReason);

void quantap_egress_session_play_or_coalesce(
    int ringAtWant,
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz,
    int clientOk,
    int renderingOk,
    int physicalOk,
    int* outShouldPlay,
    int* outCoalescePendingOS,
    int* outForceReason);

enum {
    quantapEgressHostDone = 0,
    quantapEgressHostLog = 961,
    quantapEgressHostNoteFinal = 962,
    quantapEgressHostHold = 964,
    quantapEgressHostHint = 965,
    quantapEgressHostHog = 966,
    quantapEgressHostRefresh = 970,
    quantapEgressHostGate = 971
};

enum {
    quantapEgressLogSnap = 1,
    quantapEgressLogCommit = 2,
    quantapEgressLogPipeReadyOffHold = 3,
    quantapEgressLogPipeReadyOnHold = 4,
    quantapEgressLogVolumeWireHold = 5,
    quantapEgressLogReadyOutputHold = 6,
    quantapEgressLogReasonHold = 7,
    quantapEgressLogForce = 8,
    quantapEgressLogCoalesce = 9
};

enum {
    quantapEgressGateLabelPipeReadyOffStamp = 1,
    quantapEgressGateLabelColdStart = 2,
    quantapEgressGateLabelHuntPlay = 3,
    quantapEgressGateLabelPlayOrHog = 4
};

enum {
    quantapEgressPlayRingCold = 1,
    quantapEgressPlayRingSession = 2
};

/// Zero before first step; host fills sensor block after Refresh and `gateOpen` after Gate.
typedef struct QuantapEgressSession {
    int32_t reason;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t staySilent;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t clockOnly;           // cppcheck-suppress uninitMemberVarNoCtor
    double wantHz;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wantBits;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wantChannels;        // cppcheck-suppress uninitMemberVarNoCtor
    double readyR;               // cppcheck-suppress uninitMemberVarNoCtor
    double mixHz;                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t dspOn;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeReady;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t multiplier;          // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t device;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t monitorLive;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isLocalDACMode;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsPipeReady;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsUntilProven;    // cppcheck-suppress uninitMemberVarNoCtor
    double intendedFinalHz;      // cppcheck-suppress uninitMemberVarNoCtor
    uint64_t offEpoch;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorLive;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorExclusive;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorClientOK;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorRingAtWant;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorRenderingOK;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sensorPhysicalOK;    // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t sensorOutputDevice; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t ioPhase;             // cppcheck-suppress uninitMemberVarNoCtor
    double ioPhaseTargetHz;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t clockMatched;        // cppcheck-suppress uninitMemberVarNoCtor
    double finalHz;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateOpen;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t logKind;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t logSilent;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t forceReason;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t coalescePendingOS;   // cppcheck-suppress uninitMemberVarNoCtor
    double noteHz;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t hogPlayWillFollow;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playRingKind;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t wireRetry;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateLabel;           // cppcheck-suppress uninitMemberVarNoCtor
    double playHz;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playBits;            // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playChannels;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t snapped;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t forcePlay;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t postAwaitProven;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t savedIOLive;         // cppcheck-suppress uninitMemberVarNoCtor
} QuantapEgressSession;

void quantap_egress_flow(void* _Nullable ctx);
void quantap_egress_drive(void* _Nullable ctx, QuantapEgressSession* _Nullable session);
int quantap_egress_host_op(void* _Nullable ctx, QuantapEgressSession* _Nullable session, int32_t op);
int32_t quantap_egress_format_session_log(
    const QuantapEgressSession* _Nullable session, char* _Nullable buf, int32_t cap);
void quantap_egress_run(
    void* _Nullable ctx,
    int reason,
    double hz,
    int bits,
    int channels,
    uint64_t offEpoch);
void quantap_egress_run_presampled(
    void* _Nullable ctx,
    int reason,
    double hz,
    int bits,
    int channels,
    uint64_t offEpoch);

int quantap_egress_session_step(QuantapEgressSession* _Nullable session);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}

#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "GridHuntListen.h"

inline int on(bool value) noexcept { return value ? 1 : 0; }
inline int liveRate(double hz) noexcept { return on(pcmRateLive(hz)); }

inline int ratesMatch(double a, double b) noexcept {
    return on(pcmRateLive(a) && pcmRateLive(b) && pcmRatesMatch(a, b));
}

inline int isHuntRate(double hz) { return on(quantap_grid_hunt_rate_mask_bit(hz) >= 0); }

inline int clampBitDepth(int bitDepth) { return bitDepth == 0 ? 24 : bitDepth; }
inline int clampChannels(int channels) { return channels < 2 ? 2 : channels; }

inline void writeResolve(
    double hz,
    int bitDepth,
    int channels,
    int snapped,
    double* _Nullable outHz,
    int* _Nullable outBitDepth,
    int* _Nullable outChannels,
    int* _Nullable outSnapped) {
    if (outHz) *outHz = hz;
    if (outBitDepth) *outBitDepth = bitDepth;
    if (outChannels) *outChannels = channels;
    if (outSnapped) *outSnapped = snapped;
}
#endif
