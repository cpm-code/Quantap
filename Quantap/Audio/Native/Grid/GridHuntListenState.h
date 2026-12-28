#pragma once

#include "TapGridBins.h"

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Fixed ABI values (0/1/2); state remains Hunting while locked so the same listen loop runs during playback.
enum {
    quantapGridHuntStateIdle = 0,
    quantapGridHuntStateHunting = 1,
    quantapGridHuntStateHeld = 2
};

enum {
    quantapGridHuntActionNone = 0,
    quantapGridHuntActionWait = 1,
    quantapGridHuntActionPlay = 2,
    quantapGridHuntActionStep = 3,
    quantapGridHuntActionHeld = 4,
    quantapGridHuntActionPark = 5,
    quantapGridHuntActionRehunt = 6
};

enum {
    quantapGridHuntWhyNone = -1,
    quantapGridHuntWhySilent = 0,
    quantapGridHuntWhyDark = 1,
    quantapGridHuntWhyWrongHz = 2,
    quantapGridHuntWhyHogPark = 3,
    quantapGridHuntWhyGridOff = 5,
    quantapGridHuntWhyMusicIdle = 6
};

enum {
    quantapGridHuntRateCount = 6,
    quantapGridHuntCadenceHopsPerWindow = quantapDepthWindowIOProcs,
    quantapGridHuntPinFrames = quantapTapIOProcFrames,
    quantapGridHuntCadenceWindowSamples =
            quantapGridHuntPinFrames *
        quantapGridHuntCadenceHopsPerWindow,
    /// 24-bit locks in 1 clean window (positive low-byte evidence); 16-bit requires 2 to avoid premature 16-bit truncation.
    quantapGridHuntPlayWindows24 = 1,
    quantapGridHuntPlayWindows16 = 2,
    quantapGridHuntPackMatchLockConfirmLow = 2,
    quantapGridHuntPackMatchLockConfirmMid = 3,
    quantapGridHuntPackMatchLockConfirmHigh = 4,
    quantapGridHuntParkLiveWindows = 4,
    quantapGridHuntSlidingOffDwellLow = 2,
    quantapGridHuntSlidingOffDwellMid = 3,
    quantapGridHuntSlidingOffDwellHigh = 4,
    quantapGridHuntCadenceTightWindows = 1
};

#ifdef __cplusplus
extern "C" {
#endif

double quantap_grid_hunt_cold_start_hz(void);
double quantap_grid_hunt_order_first_hz(void);
int quantap_grid_hunt_order_count(void);
double quantap_grid_hunt_order_hz(int index);
/// Sets the walk order to a full permutation of the 6 canonical rates; returns 0 if invalid.
int quantap_grid_hunt_set_order(const double* rates, int count);
void quantap_grid_hunt_reset_order(void);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_grid_hunt_start_hz(double dbHz, int hasDb);
#endif

double quantap_grid_hunt_park_start_hz(
    double dbHz, int hasDb, double lastLockedHz, int hasLastLocked);

double quantap_grid_hunt_park_candidate_hz(
    double preselectedHz, int hasPreselected,
    int forceColdStart,
    double dbSeedHz, int hasDbSeed);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_park_was_seeded(
    int hasDbSeed);
double quantap_grid_hunt_park_from_tap_rearm_hz(double candidateHz);
#endif
double quantap_grid_hunt_cadence_window_seconds(double candidateHz);
/// Post-cadence off allowance in IOProc units (reads the hunt-wait dial for candidateHz).
int quantap_grid_hunt_lock_confirm_needed(
    double candidateHz);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_src_clear_out_windows(double hz);
#endif
void quantap_grid_hunt_reset_src_clear_out_windows(void);

/// Per-rate-family IOProc dials (2048-frame units, clamped to [family default, 64]; clean <= scrub).
enum {
    quantapIOProcDialHuntWait = 0,
    quantapIOProcDialClean = 1,
    quantapIOProcDialScrub = 2,
    quantapIOProcDialNoGapWait = 3,
    quantapIOProcOpCount = 0,
    quantapIOProcOpSet = 1,
    quantapIOProcOpReset = 2,
    quantapIOProcOpMin = 3,
    quantapIOProcOpMax = 4,
    quantapIOProcOpDefault = 5,
    /// Duration in hundredths of a millisecond (value <= 0 uses the live dial count).
    quantapIOProcOpMsCenti = 6,
    quantapIOProcOpPin = 7,
    quantapIOProcOpScrubFrames = 8
};
int quantap_grid_ioproc_count(double hz, int dial);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_ioproc_set(double hz, int dial, int count);
void quantap_grid_ioproc_reset_dials(void);
int quantap_grid_ioproc_min(void);
int quantap_grid_ioproc_max(void);
int quantap_grid_ioproc_scrub_frames(double hz);
#endif
int quantap_grid_ioproc_dial(int op, double hz, int dial, int value);

enum {
    quantapKeepProveHold = 0,
    quantapKeepProveRelease = 1,
    quantapKeepProveLeave = 2,
    quantapKeepProveDrop = 3
};
#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 1 when pack rate/depth match candidate (unset packHz or 0 depth counts as matching).
int quantap_grid_hunt_pack_matches_candidate(
    double packHz,
    int packBits,
    double candidateHz,
    int candidateBits);

/// Exact 1 Hz match; unset tapHz (< PCM min) counts as matching.
int quantap_grid_hunt_tap_native_at_candidate(double tapHz, double candidateHz);

/// Untried canonical rate matching tapHz when it differs from candidateHz (or next untried if behind), else 0.
double quantap_grid_hunt_tap_native_jump_hz(
    double tapHz,
    double candidateHz,
    uint32_t triedMask);

/// Canonical rate matching tapHz when it differs from candidateHz, else 0.
double quantap_grid_hunt_tap_native_file_hz(double tapHz, double candidateHz);
#endif

/// Returns 1 on hard residual or a canonical file-rate change from lockHz; soft cadence blips return 0.
int quantap_grid_hunt_locked_rate_punch(
    double measuredHz,
    double lockHz,
    int hardResidual);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 1 when hardResidual is set and ioprocBadCount covers at least 1/8 of ioprocFrames (or frames <= 0).
int quantap_grid_hunt_is_dense_hard(
    int hardResidual,
    int ioprocBadCount,
    int ioprocFrames);

/// Exact 1 Hz rate match on pre-DSP packHz (unset packHz counts as matching).
int quantap_grid_hunt_pack_at_candidate(double packHz, double candidateHz);
#endif

/// Sentinel (-1); park verdicts depend on live windows rather than elapsed wall time.
int quantap_grid_hunt_park_to_ms(void);

int quantap_grid_hunt_is_delivering(double measuredHz, int lost, int silent);
#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when `tapPeak` is finite and above live-meter silence (real TAP energy).
int quantap_grid_hunt_tap_has_energy(float tapPeak);
#endif
int quantap_grid_hunt_is_alive_at_candidate(
    double measuredHz,
    int lost,
    double candidateHz);
int quantap_grid_hunt_is_alive_window(
    double measuredHz,
    int lost,
    int silent,
    double candidateHz);

typedef struct QuantapGridHuntAliveAdvance {
    int count;
    uint64_t seenSeq;
} QuantapGridHuntAliveAdvance;

#ifdef __cplusplus
}
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
