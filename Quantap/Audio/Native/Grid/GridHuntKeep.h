#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapGridHunt QuantapGridHunt;
typedef struct QuantapKeepProveApply QuantapKeepProveApply;

void quantap_grid_hunt_keep_arm(
    QuantapGridHunt* _Nullable hunt, double hz, int wantBits);
void quantap_grid_hunt_keep_arm_ride(
    QuantapGridHunt* _Nullable hunt,
    double hz,
    int wantBits,
    int softRide,
    double preferredHz,
    int hasPreferred);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_keep_arm_command(
    QuantapGridHunt* _Nullable hunt,
    double hz,
    int wantBits,
    int softRide,
    double preferredHz,
    int hasPreferred,
    int modified24);
void quantap_grid_hunt_keep_clear(QuantapGridHunt* _Nullable hunt);
#endif
void quantap_grid_hunt_keep_sync_modified(QuantapGridHunt* _Nullable hunt, int modified24);
int quantap_grid_hunt_keep_note(
    QuantapGridHunt* _Nullable hunt,
    int frames,
    int packBits,
    double packHz,
    double measuredHz,
    int lost,
    int hardResidual,
    int thisClean,
    int slidingOn,
    int gridMayAbsorb);
int quantap_grid_hunt_keep_peek(const QuantapGridHunt* _Nullable hunt);
int quantap_grid_hunt_keep_last_leave_was_wall(const QuantapGridHunt* _Nullable hunt);
int quantap_grid_hunt_keep_watching(const QuantapGridHunt* _Nullable hunt);
int quantap_grid_hunt_soft_riding(
    const QuantapGridHunt* _Nullable hunt, int softFeed);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_keep_post_apply_from_note(
    QuantapGridHunt* _Nullable hunt, int code);
#endif

QUANTAP_C_BRIDGE_END
