#pragma once

#include <stdint.h>

#include "GridHuntMixExecutionBridge.h"
#include "GridHuntPlayExecutionBridge.h"
#include "HardLeaveBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunContext.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QuantapSessionExecutionRunHandle QuantapSessionExecutionRunHandle;
typedef struct QuantapSessionExecutionRunShared QuantapSessionExecutionRunShared;

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapSessionExecutionGridHuntMixRunSeed {
    double mixWriteRate;
    int32_t dedupedSameRateRepark;
    int32_t mixWriteAuthorityCode;
    char mixWriteReason[128];
    char mixWriteMixClockReason[128];
    char packRebuildReason[128];
} QuantapSessionExecutionGridHuntMixRunSeed;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_grid_hunt_mix_run_seed(
    double planHz,
    int32_t dedupedSameRateRepark,
    const char* requestMixClockReason,
    const char* packReason,
    QuantapSessionExecutionGridHuntMixRunSeed* outSeed);
#endif

/// Live sensors for hunt-pack rebuild (`SessionExecutionHuntPackRebuildPolicyTests`).
typedef struct QuantapSessionExecutionHuntPackSensorInputs {
    double huntPackHz;
    double mixNativeHz;
    double targetRate;
    int32_t targetDepth;
    int32_t targetChannels;
    int32_t targetFloat;
    double bufferRate;
    int32_t bufferDepth;
    int32_t bufferChannels;
    int32_t bufferFloat;
    int32_t dspLoopLive;
    int32_t lockOwnsEgress;
    int32_t dspUpsampling;
} QuantapSessionExecutionHuntPackSensorInputs;

void quantap_session_execution_refresh_hunt_pack_run_context(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionHuntPackSensorInputs* inputs);

typedef struct QuantapSessionExecutionMixClockRunSeed {
    double mixWriteRate;
    int32_t mixWriteAuthorityCode;
    char mixWriteReason[128];
} QuantapSessionExecutionMixClockRunSeed;

/// Host-filled session scalars for `makeSessionExecutionRunContext` (no string ptrs).
typedef struct QuantapSessionExecutionRunContextSessionScalars {
    uint64_t parkEpoch;
    uint64_t jobEpoch;
    int32_t taskCancelled;
    int32_t isStreaming;
    int32_t tapIOArmed;
    uint32_t mixDumpDevice;
    double mixWriteRate;
    int32_t mixWriteAuthorityCode;
    int32_t mixWriteHasPath;
    int32_t mixWritePath;
    int32_t dedupedSameRateRepark;
    int32_t playCandidateBits;
    double playLockedHz;
    double loopbackRate;
    int32_t dspUpsampling;
    int32_t lockOwnsEgress;
    int32_t dspLoopLive;
    int32_t gridHuntParkJobInFlight;
} QuantapSessionExecutionRunContextSessionScalars;

typedef struct QuantapSessionExecutionMixClockOpenSensorScalars {
    double cadenceHz;
    int32_t cadenceLost;
    int32_t abnormalStops;
    int32_t tapOverloads;
} QuantapSessionExecutionMixClockOpenSensorScalars;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_run_context_bind_mix_clock_open_sensors(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionMixClockOpenSensorScalars* sensors);

void quantap_session_execution_run_context_bind_session_scalars(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionRunContextSessionScalars* scalars);

/// Points mix-write / pack reason fields at host scratch C strings (not copied).
void quantap_session_execution_run_context_wire_host_mix_strings(
    QuantapSessionExecutionRunContext* ctx,
    const char* mixWriteReason,
    const char* mixWriteMixClockReason,
    const char* packRebuildReason);
#endif

void quantap_session_execution_run_context_bind_host_session(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionRunContextSessionScalars* scalars,
    const char* mixWriteReason,
    const char* mixWriteMixClockReason,
    const char* packRebuildReason);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_hal_grid_hunt_apply_wake(
    int32_t op,
    const QuantapSessionExecutionRunContext* _Nonnull run_ctx);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
