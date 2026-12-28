#pragma once

#include <stdint.h>
#include "QuantapCBridge.h"
#include "TapGridBins.h"
#include "GridHuntKeep.h"

#ifdef __cplusplus
extern "C" {
#endif

#include "GridHuntListenX.h"
#include "GridHuntListenState.h"

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

QuantapGridHuntAliveAdvance quantap_grid_hunt_advance_alive_window(
    int previous,
    uint64_t lastSeenSeq,
    uint64_t cadenceSeq,
    double measuredHz,
    int lost,
    int silent,
    double candidateHz);

int quantap_grid_hunt_may_play(
    double candidateHz,
    double measuredHz,
    int lost,
    int slidingOn,
    int silent,
    int gridMayAbsorb,
    int depthFoldedBits);

int quantap_grid_hunt_play_windows(int bits);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns proven grid depth (16 or 24) when confirm counts reach the play bar, else 0.
int quantap_grid_hunt_bit_perfect_bits(
    int confirm16,
    int confirm24,
    int depthFoldedBits);
#endif

/// Allows grid absorption when cadence matches candidate, or during pack lag when cadence matches neither pack nor candidate.
int quantap_grid_hunt_may_absorb(
    double measuredHz,
    int lost,
    double candidateHz,
    double packHz);

int quantap_grid_hunt_sliding_off_dwell_windows(double candidateHz);

int quantap_grid_hunt_should_reject_after_alive(
    double measuredHz,
    int lost,
    double candidateHz,
    int silent,
    int gridMayAbsorb);

/// Next untried canonical rate after rejectedHz, or 0 when triedMask is exhausted.
double quantap_grid_hunt_next_candidate(double rejectedHz, uint32_t triedMask);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Fills `out` (up to `maxOut`) with untried canonical rates: ascending above `currentHz`, then wrap ascending below (or descending from top).
int quantap_grid_hunt_fill_candidate_queue(
    double currentHz,
    uint32_t triedMask,
    double* _Nonnull out,
    int maxOut);
#endif

int quantap_grid_hunt_rate_mask_bit(double hz);
uint32_t quantap_grid_hunt_mask_insert(uint32_t mask, double hz);

int quantap_tap_hunt_is_behind(double hz, double candidateHz);

int quantap_tap_hunt_is_ahead(double hz, double candidateHz);

/// Prefers live physical Hz, else live ASBD Hz, else finite sub-floor Hz, else 0.
double quantap_tap_hunt_hz(double physHz, double asbdHz);

double quantap_tap_hunt_hz_keeping_unset_until_match(
    double physHz, double asbdHz, double candidateHz);

/// Priority: silent, no rate, wrong rate, hog, idle, off-grid.
int quantap_grid_hunt_skip_why(
    double measuredHz,
    int silent,
    double candidateHz,
    int gridMayAbsorb,
    int musicIO,
    int offGrid);

int quantap_grid_hunt_is_pause_or_silent(int silent, int musicIO);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Locked and still in cadence, tap not silent -> not a pause.
int quantap_grid_hunt_locked_cadence_holds_dac(int silent, int cadenceReady, int measuredOutsideLock);
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_locked_may_rehunt(
    double candidateHz,
    double packHz,
    int packBits,
    int candidateBits);
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_lock_hold_blocks_step(int lockHold, int alreadyLockedAtCandidate);
#endif

uint64_t quantap_grid_hunt_probe_throttle_ns(void);

typedef struct QuantapGridHunt QuantapGridHunt;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_set_lock_hold(QuantapGridHunt* _Nullable hunt, int hold);
int quantap_grid_hunt_lock_hold(const QuantapGridHunt* _Nullable hunt);
#endif

void quantap_grid_hunt_scrub_arm(
    QuantapGridHunt* _Nullable hunt, double hz, int wantBits);
void quantap_grid_hunt_scrub_settle(QuantapGridHunt* _Nullable hunt);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_scrub_clear(QuantapGridHunt* _Nullable hunt);
#endif
int quantap_grid_hunt_scrub_note(
    QuantapGridHunt* _Nullable hunt,
    double measuredHz,
    int hardResidual);
int quantap_grid_hunt_scrub_peek(const QuantapGridHunt* _Nullable hunt);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_add_callback_frames(
    QuantapGridHunt* _Nullable hunt,
    int frames,
    uint64_t* _Nullable previousUnits,
    uint64_t* _Nullable nowUnits);
#endif

/// Returns 1 when hunting with cadence ready; resets tight cadence if cadenceGood is 0.
int quantap_grid_hunt_ioproc_vote_open(
    QuantapGridHunt* _Nullable hunt,
    int cadenceGood) QUANTAP_RT;

int quantap_grid_hunt_cadence_ready(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;

int quantap_grid_hunt_hunting_off_grace_remaining(
    const QuantapGridHunt* _Nullable hunt,
    double candidateHz) QUANTAP_RT;

int quantap_grid_hunt_budget_ioproc_used(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;

void quantap_grid_hunt_set_deduped_same_rate_repark(
    QuantapGridHunt* _Nullable hunt,
    int on);

QuantapGridHunt* _Nullable quantap_grid_hunt_create(void);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_lease(QuantapGridHunt* _Nullable hunt, int on);
#endif
void quantap_grid_hunt_destroy(QuantapGridHunt* _Nullable hunt);

void quantap_grid_hunt_arm(
    QuantapGridHunt* _Nullable hunt,
    int state,
    double candidateHz,
    double packHz,
    uint32_t triedMask,
    uint64_t candidateStartNs,
    uint64_t armCadenceSeq,
    int candidateBits);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_candidate_bits(const QuantapGridHunt* _Nullable hunt);
#endif

void quantap_grid_hunt_set_proven_rate(QuantapGridHunt* _Nullable hunt, double lockedHz);
/// Gates egress while preserving lockedHz for open_egress.
void quantap_grid_hunt_silence_egress(QuantapGridHunt* _Nullable hunt);
void quantap_grid_hunt_open_egress(QuantapGridHunt* _Nullable hunt);
void quantap_grid_hunt_set_held(QuantapGridHunt* _Nullable hunt);
void quantap_grid_hunt_disarm(QuantapGridHunt* _Nullable hunt);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_is_armed(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
#endif

int quantap_grid_hunt_pre_roll_open(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_cut_frames(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
#endif

void quantap_grid_hunt_credit_clean_ioproc(
    QuantapGridHunt* _Nullable hunt,
    int frames) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_arm_post_lock_restart_grace(
    QuantapGridHunt* _Nullable hunt,
    double hz);
void quantap_grid_hunt_arm_post_lock_restart_grace_seconds(
    QuantapGridHunt* _Nullable hunt,
    double hz,
    double seconds);
#endif
void quantap_grid_hunt_allow_lossy_intro_set(int allow);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_allow_lossy_intro_get(void);
#endif
int quantap_grid_hunt_lossy_intro_active(void);

int quantap_grid_hunt_apply_pending(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
int quantap_grid_hunt_state(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
double quantap_grid_hunt_candidate_hz(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
double quantap_audio_locked_hz(void) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_audio_locked_bits(void) QUANTAP_RT;
void quantap_audio_locked_format(double* _Nonnull hz, int* _Nonnull bits) QUANTAP_RT;
int quantap_audio_locked_channels(void) QUANTAP_RT;
#endif
void quantap_audio_locked_seed(double* _Nonnull hz, int* _Nonnull bits, int* _Nonnull channels) QUANTAP_RT;
int quantap_audio_hunt_egress_gated(void) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_audio_publish_direct_lock(double hz, int bits, int channels, int active) QUANTAP_RT;
#endif
int quantap_grid_hunt_locked_pause_close_windows(void);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_alive_windows(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
#endif
uint32_t quantap_grid_hunt_tried_mask(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;

void quantap_grid_hunt_set_tried_mask(QuantapGridHunt* _Nullable hunt, uint32_t mask);

int quantap_grid_hunt_seen_cadence_gap(const QuantapGridHunt* _Nullable hunt);

struct QuantapSlidingGrid;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_on_tap(
    QuantapGridHunt* _Nullable hunt,
    const struct QuantapSlidingGrid* _Nullable grid,
    int frames,
    int packBits,
    double packHz,
    const uint64_t* _Nullable cadenceWord);
#endif

QuantapGridHuntDecision quantap_grid_hunt_on_window(
    QuantapGridHunt* _Nullable hunt,
    QuantapGridHuntSensors sensors);

QuantapGridHuntDecision quantap_grid_hunt_last_decision(
    const QuantapGridHunt* _Nullable hunt);

typedef struct QuantapGridHuntChrome {
    int armed;                            // cppcheck-suppress uninitMemberVarNoCtor
    int preRollOpen;                      // cppcheck-suppress uninitMemberVarNoCtor
    int cadenceReady;                     // cppcheck-suppress uninitMemberVarNoCtor
    double candidateHz;                   // cppcheck-suppress uninitMemberVarNoCtor
    int candidateBits;                    // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t triedMask;                   // cppcheck-suppress uninitMemberVarNoCtor
    QuantapGridHuntDecision lastDecision; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapGridHuntChrome;

void quantap_grid_hunt_chrome(
    const QuantapGridHunt* _Nullable hunt,
    QuantapGridHuntChrome* _Nullable out);

QuantapGridHuntDecision quantap_grid_hunt_take_apply(QuantapGridHunt* _Nullable hunt);

void quantap_grid_hunt_requeue_apply(
    QuantapGridHunt* _Nullable hunt,
    QuantapGridHuntDecision decision);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_hunt_apply_arm_listen(
    QuantapGridHunt* _Nullable hunt,
    int state,
    double candidateHz,
    double packHz,
    uint32_t triedMask,
    uint64_t candidateStartNs,
    uint64_t armCadenceSeq,
    int candidateBits);
void quantap_grid_hunt_apply_set_proven_rate(QuantapGridHunt* _Nullable hunt, double lockedHz);
void quantap_grid_hunt_apply_set_held(QuantapGridHunt* _Nullable hunt);
void quantap_grid_hunt_apply_disarm(QuantapGridHunt* _Nullable hunt);
void quantap_grid_hunt_set_session_phase(QuantapGridHunt* _Nullable hunt, int phase) QUANTAP_RT;
int quantap_grid_hunt_session_phase(const QuantapGridHunt* _Nullable hunt) QUANTAP_RT;
void quantap_grid_hunt_apply_open_egress(QuantapGridHunt* _Nullable hunt);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
