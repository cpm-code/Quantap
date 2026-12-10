#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `adoptDSPTapClockIfNeeded` order: wait, TAP L/ring adopt, and reconfigure; the host samples enable/in-flight/adopt facts and performs each yield.
enum {
    quantapDSPTapClockAdoptHostDone = 0,
    quantapDSPTapClockAdoptHostSample = 461,
    quantapDSPTapClockAdoptHostWait = 462,
    quantapDSPTapClockAdoptHostResolveTap = 463,
    quantapDSPTapClockAdoptHostComputeMultiplier = 464,
    quantapDSPTapClockAdoptHostSampleAdopt = 465,
    quantapDSPTapClockAdoptHostMarkInFlight = 466,
    quantapDSPTapClockAdoptHostLog = 467,
    quantapDSPTapClockAdoptHostReconfigure = 468,
    quantapDSPTapClockAdoptHostClearInFlight = 469
};

/// Host Sample writes `sessionOn`/`inFlight`/`cancelled`; SampleAdopt writes `mustAdopt`.
typedef struct QuantapDSPTapClockAdoptSession {
    int32_t sessionOn;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t inFlight;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t cancelled;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t mustAdopt;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;            // cppcheck-suppress uninitMemberVarNoCtor
    double tapHz;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t musicBits;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t musicChannels;    // cppcheck-suppress uninitMemberVarNoCtor
    double resolvedHz;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t resolvedBits;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t resolvedChannels; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t liveMultiplier;   // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPTapClockAdoptSession;

/// One-shot ingress for the reconfigure that follows the 20 ms wait.
void quantap_dsp_tap_clock_force_ingress(double hz);
int quantap_dsp_tap_clock_take_ingress(double* _Nullable hz);
int quantap_dsp_tap_clock_is_in_flight(void);

/// Store the caller's rate, then run the adopt flow on this thread.
void quantap_dsp_tap_clock_adopt_at(void* _Nullable ctx, double hz, int hasHz);
int quantap_dsp_tap_clock_take_request(double* _Nullable hz, int* _Nullable hasHz);

void quantap_dsp_tap_clock_adopt_flow(void* _Nullable ctx);

/// Next host op. A null session returns Done.
int32_t quantap_dsp_tap_clock_adopt_session_step(
    QuantapDSPTapClockAdoptSession* _Nullable session);

typedef struct QuantapDSPTapClockAdoptSampleLiveIn {
    int32_t op;
    int32_t cancelled;
    int32_t sessionOn;
    int32_t inFlight;
    double tapHz;
    int32_t musicBits;
    int32_t musicChannels;
    double ringHz;
    int32_t liveMultiplier;
    int32_t wantMultiplier;
} QuantapDSPTapClockAdoptSampleLiveIn;

typedef struct QuantapDSPTapClockAdoptSampleHostOut {
    int32_t hasRequest;
    double requestHz;
    int32_t requestHas;
    double tapHz;
} QuantapDSPTapClockAdoptSampleHostOut;

/// Drains a pending adopt request, then fills adopt facts for the current host op.
void quantap_dsp_tap_clock_adopt_sample_host(
    const QuantapDSPTapClockAdoptSampleLiveIn* in,
    QuantapDSPTapClockAdoptSession* out,
    QuantapDSPTapClockAdoptSampleHostOut* scratch);

QUANTAP_C_BRIDGE_END
