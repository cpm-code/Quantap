#pragma once

#include <stdint.h>

struct QuantapGridHunt;

struct QuantapKeepProveApply;

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// Locked PROVE IOProc slice for keepWatch; returns quantapKeepProveHold|Release|Leave|Drop.
int quantap_grid_hunt_prove_keep_tick(
    QuantapGridHunt* hunt,
    int frames,
    int packBits,
    double packHz,
    double measuredHz,
    int lost,
    int hardResidual,
    int thisClean,
    int slidingOn,
    int gridMayAbsorb);

void quantap_grid_hunt_prove_log_scrub(double candidateHz, int offUnits, int allowUnits);

void quantap_grid_hunt_prove_log_scrub_clean(double candidateHz);

void quantap_grid_hunt_prove_log_leave(
    QuantapGridHunt* hunt,
    double candidateHz,
    const char* why,
    int offUnits,
    int allowUnits);

void quantap_grid_hunt_prove_locked_off_recover_clean(
    QuantapGridHunt* hunt, double candidateHz);

/// Returns 1 when locked-off scrub allowance exhausted.
int quantap_grid_hunt_prove_locked_off_scrub_credit(
    QuantapGridHunt* hunt, double candidateHz, int frames);

/// Post-lock scrub seek-hold — Drop-only when locked wrong-rate punches during seek pending.
int quantap_grid_hunt_prove_scrub_tick(
    QuantapGridHunt* hunt,
    double measuredHz,
    int hardResidual);

/// Returns 1 when `outApply` should be queued.
int quantap_grid_hunt_prove_decide_apply(
    QuantapGridHunt* hunt,
    int proveCode,
    QuantapKeepProveApply* outApply);

QUANTAP_EXTERN_C_END
