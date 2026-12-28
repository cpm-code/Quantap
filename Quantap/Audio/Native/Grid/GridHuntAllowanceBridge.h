#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

int quantap_grid_hunt_allowance_scrub_units(double hz);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_allowance_early_release_units(double hz);
#endif

typedef struct QuantapGridHuntProveAllowance {
    int scrubUnits;
    int earlyReleaseUnits;
    int scrubFrames;
} QuantapGridHuntProveAllowance;

void quantap_grid_hunt_prove_allowance(double hz, QuantapGridHuntProveAllowance* out);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_allowance_scrub_frames(double hz);

int quantap_grid_hunt_allowance_locked_off_exhausted(int offUnits, double hz);
#endif

typedef struct QuantapGridHuntAllowanceHold {
    int graceHoldAtLock;
    int shapeHoldAtLock;
    int sinceHoldAtLock;
    int softRideRideAtLock;
} QuantapGridHuntAllowanceHold;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_allowance_compute_holds(
    int keepSoftRide,
    int packAtLock,
    int wrongDepthPoison,
    int cadenceInBand,
    int preferredDisagrees,
    int playReady,
    int packReady,
    int cadenceOutside,
    int thisClean,
    QuantapGridHuntAllowanceHold* out);

int quantap_grid_hunt_allowance_may_credit_off(int graceHoldAtLock);
int quantap_grid_hunt_allowance_may_credit_since(int sinceHoldAtLock);

int quantap_grid_hunt_allowance_may_clear_off_on_clean(
    int packReady,
    int cadenceOutside,
    int thisClean,
    int playReady);

/// Returns Hold, Release (in-band clean >= cleanNeed), or Leave (off or since >= scrubUnits).
int quantap_grid_hunt_allowance_verdict(
    int offUnits,
    int sinceUnits,
    int scrubUnits,
    int cleanUnits,
    int cleanNeed,
    int cadenceOutside,
    int* leaveWasWall);
#endif

/// Returns 0 for transient same-rate splice, 1 for wrong clock.
int quantap_grid_hunt_disruption_locked_class(
    int packAtLock,
    int cadenceOutside,
    int playReady,
    int preferredDisagrees,
    int catalogWrongRatePunch);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_soft_ride_ride_at_lock(
    int keepSoftRide,
    int packAtLock,
    int wrongDepthPoison,
    int cadenceInBand,
    int preferredDisagrees);

int quantap_grid_hunt_keep_may_release_prove(int cleanUnits, int cleanNeed, int cadenceOutside);
#endif

QUANTAP_EXTERN_C_END
