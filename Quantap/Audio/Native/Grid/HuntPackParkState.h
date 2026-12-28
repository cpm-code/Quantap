#pragma once

/// Off-main hunt-pack park scalars. Hooks read and write this instead of
/// hopping to the main actor for session chrome.

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapHuntPackParkState {
    int hasPendingLock;
    double pendingLockHz;
    int hasParkSeed;
    double parkSeedHz;
    double candidateHz;
    int32_t aliveWindows;
    int parkJobInFlight;
    int clearHuntTask;
    int32_t holdCause;
    int32_t reclockPhase;
    int32_t sessionPhase;
    int sourceRateOriginCleared;
    int historyEnabled;
    int hasIdentity;
    int identityTrusted;
    int hasDbLookup;
    double dbLookupHz;
    int hasMusicFileSeed;
    double musicFileSeedHz;
    double tapNativeHz;
    int adoptTrackSeedIdentity;
} QuantapHuntPackParkState;

void quantap_hunt_pack_park_state_init(QuantapHuntPackParkState* state);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_pack_park_state_clear_pending(QuantapHuntPackParkState* state);

int quantap_hunt_pack_park_state_has_seed(const QuantapHuntPackParkState* state);
#endif

void quantap_hunt_pack_park_state_resolve_seed(
    QuantapHuntPackParkState* state,
    int force_cold,
    double* out_hz,
    int32_t* out_seeded);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_hunt_pack_park_state_candidate(const QuantapHuntPackParkState* state);

void quantap_hunt_pack_park_state_apply_phase(
    QuantapHuntPackParkState* state,
    double hz);

void quantap_hunt_pack_park_state_set_in_flight(
    QuantapHuntPackParkState* state,
    int on);

int quantap_hunt_pack_park_state_park_job_in_flight(const QuantapHuntPackParkState* state);

void quantap_hunt_pack_park_state_note_clear_task(QuantapHuntPackParkState* state);

int quantap_hunt_pack_park_state_should_clear_task(const QuantapHuntPackParkState* state);

void quantap_hunt_pack_park_live_copy(QuantapHuntPackParkState* _Nullable out);
/// Lock and copy into `out`. Pair with `commit` or `abort`.
void quantap_hunt_pack_park_live_begin(QuantapHuntPackParkState* _Nullable out);
void quantap_hunt_pack_park_live_commit(const QuantapHuntPackParkState* _Nullable in);
#endif
void quantap_hunt_pack_park_live_set_in_flight(int on);
int quantap_hunt_pack_park_live_in_flight(void);

QUANTAP_C_BRIDGE_END
