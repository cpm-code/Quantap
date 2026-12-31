#pragma once

/// Reclock generation / phase POD (play-path deadline seam).

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapReclockMatching = 0,
    quantapReclockReclocking = 1,
    quantapReclockPipeRebuild = 2,
    quantapReclockReady = 3
};

typedef struct QuantapReclockState {
    int phase;
    uint64_t generation;
    double targetRate;
    int ingestEnabled;
    int streaming;
} QuantapReclockState;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_reclock_begin(QuantapReclockState* state, double targetRate, uint64_t expected);
uint64_t quantap_reclock_bump(QuantapReclockState* state);
uint64_t quantap_reclock_begin_pipe(QuantapReclockState* state, double tapRate, double minRate);
int quantap_reclock_mark_ready(
    QuantapReclockState* state,
    double observedRate,
    uint64_t expected,
    double minRate);
int quantap_reclock_mark_unchecked(QuantapReclockState* state, uint64_t expected);
int quantap_reclock_matches(const QuantapReclockState* state, double rate, double minRate);
void quantap_reclock_disable_ingest(QuantapReclockState* state);
void quantap_reclock_park(QuantapReclockState* state);
void quantap_reclock_set_streaming(QuantapReclockState* state, int streaming);
int quantap_reclock_ingest_on(const QuantapReclockState* state);
#endif

/// In-flight mix hunt stays hunting. Every other phase becomes pipe rebuild.
int quantap_reclock_begin_phase(int current);

int quantap_reclock_mutes_gain(int phase);

/// MixHuntPackedRebuild.mayRun: not switching, not holding, and phase is ready or pipeRebuild.
int quantap_mix_hunt_packed_rebuild_may_run(int phase, int sessionSwitching, int holding);

/// Live gate shared by the play path and the host.
typedef struct QuantapReclockBox QuantapReclockBox;
typedef void (*QuantapReclockIngestFn)(void* _Nullable ctx, int enabled);

QuantapReclockBox* quantap_reclock_box_create(
    QuantapReclockIngestFn _Nullable onIngest, void* _Nullable ctx);
void quantap_reclock_box_destroy(QuantapReclockBox* _Nullable box);
uint64_t quantap_reclock_box_bump(QuantapReclockBox* _Nullable box);
int quantap_reclock_box_begin(
    QuantapReclockBox* _Nullable box, double targetRate, uint64_t expected);
uint64_t quantap_reclock_box_begin_pipe(
    QuantapReclockBox* _Nullable box, double tapRate, double minRate);
int quantap_reclock_box_mark_ready(
    QuantapReclockBox* _Nullable box, double observedRate, uint64_t expected, double minRate);
int quantap_reclock_box_mark_unchecked(QuantapReclockBox* _Nullable box, uint64_t expected);
int quantap_reclock_box_matches(QuantapReclockBox* _Nullable box, double rate, double minRate);
void quantap_reclock_box_disable_ingest(QuantapReclockBox* _Nullable box);
void quantap_reclock_box_park(QuantapReclockBox* _Nullable box);
void quantap_reclock_box_set_streaming(QuantapReclockBox* _Nullable box, int streaming);
int quantap_reclock_box_ingest_on(QuantapReclockBox* _Nullable box);
int quantap_reclock_box_export(QuantapReclockBox* _Nullable box, QuantapReclockState* _Nullable out);
#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_reclock_box_generation(QuantapReclockBox* _Nullable box);
#endif

QUANTAP_C_BRIDGE_END
