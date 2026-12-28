#include "GridHuntInternal.hpp"
#include "LiveMeterPresentationBridge.h"

extern "C" {

double quantap_grid_hunt_cadence_window_seconds(double candidateHz) {
    // Live off-walk Hz keeps its own window — only below-minRate floors.
    double hz = huntLiveRate(candidateHz) ? candidateHz : huntPCMMin();
    if (!(hz > 0) || !std::isfinite(hz)) hz = huntPCMMin();
    return (double)quantap_grid_depth_window_frames(hz) / hz;
}

int quantap_grid_hunt_lock_confirm_needed(
    double candidateHz) {
    double want = huntLiveRate(candidateHz) ? huntSanitize(candidateHz) : huntPCMMin();
    if (!(want >= huntPCMMin())) want = huntPCMMin();
    // Post-Cadence off allowance in 2048-frame IOProcs (hunt-wait dial).
    return quantap_grid_hunt_src_clear_out_windows(want);
}

int quantap_grid_hunt_pack_matches_candidate(
    double packHz,
    int packBits,
    double candidateHz,
    int candidateBits) {
    if (huntSubFloorClock(packHz)) return 0;
    double want = huntLiveRate(candidateHz) ? huntSanitize(candidateHz) : huntPCMMin();
    const double pack = huntSanitizeOrZero(packHz);
    if (!(pack >= huntPCMMin())) return 1;
    if (quantap_hal_rate_matches(pack, want) == 0) return 0;
    const int pb = huntGridBits(packBits);
    const int cb = huntGridBits(candidateBits);
    if (pb != 0 && cb != 0 && pb != cb) return 0;
    return 1;
}

int quantap_grid_hunt_tap_native_at_candidate(double tapHz, double candidateHz) {
    return huntRateAtCandidate(tapHz, candidateHz);
}

int quantap_grid_hunt_pack_at_candidate(double packHz, double candidateHz) {
    return huntRateAtCandidate(packHz, candidateHz);
}

int quantap_grid_hunt_park_to_ms(void) {
    // Park verdict is live windows only — no wall-clock elapsed.
    return -1;
}

int quantap_grid_hunt_is_delivering(double measuredHz, int lost, int silent) {
    return huntOn(!silent && !lost && huntMeasuredCadenceLive(measuredHz));
}

int quantap_grid_hunt_tap_has_energy(float tapPeak) {
    return huntOn(std::isfinite(tapPeak) && tapPeak > quantap_live_meter_silence());
}

int quantap_grid_hunt_is_alive_at_candidate(
    double measuredHz,
    int lost,
    double candidateHz) {
    return huntCadenceAllows(measuredHz, huntSanitize(candidateHz), lost);
}

int quantap_grid_hunt_is_alive_window(
    double measuredHz,
    int lost,
    int silent,
    double candidateHz) {
    return huntOn(
        quantap_grid_hunt_is_delivering(measuredHz, lost, silent) && quantap_grid_hunt_is_alive_at_candidate(measuredHz, lost, candidateHz));
}

QuantapGridHuntAliveAdvance quantap_grid_hunt_advance_alive_window(
    int previous,
    uint64_t lastSeenSeq,
    uint64_t cadenceSeq,
    double measuredHz,
    int lost,
    int silent,
    double candidateHz) {
    QuantapGridHuntAliveAdvance out{};
    out.count = previous;
    out.seenSeq = lastSeenSeq;
    if (cadenceSeq == lastSeenSeq) return out;
    out.seenSeq = cadenceSeq;
    if (quantap_grid_hunt_is_alive_window(measuredHz, lost, silent, candidateHz)) {
        out.count = previous + 1;
    }
    return out;
}

int quantap_grid_hunt_play_windows(int bits) {
    int need = bits == 24
                   ? quantapGridHuntPlayWindows24
                   : quantapGridHuntPlayWindows16;
    const int cap = quantap_grid_thresholds().confirmWindows;
    if (cap >= 1 && need > cap) need = cap;
    if (need < 1) need = 1;
    return need;
}

int quantap_grid_hunt_bit_perfect_bits(
    int confirm16,
    int confirm24,
    int depthFoldedBits) {
    const int ok16 = huntOn(confirm16 >= quantap_grid_hunt_play_windows(16));
    const int ok24 = huntOn(confirm24 >= quantap_grid_hunt_play_windows(24));
    if (!ok16 && !ok24) return 0;
    if (ok16 && !ok24) return 16;
    if (ok24 && !ok16) return 24;
    const int folded = huntGridBits(depthFoldedBits);
    if (folded == 16 || folded == 24) return folded;
    return 16;
}

int quantap_grid_hunt_may_play(
    double candidateHz,
    double measuredHz,
    int lost,
    int slidingOn,
    int silent,
    int gridMayAbsorb,
    int depthFoldedBits) {
    double want = huntSanitize(candidateHz);
    if (!(want >= huntPCMMin())) return 0;
    if (!slidingOn) return 0;
    const int depthBits = depthFoldedBits;
    if (depthBits != 16 && depthBits != 24) return 0;
    if (lost) return 0;
    if (!gridMayAbsorb) return 0;
    if (silent) return 0;
    return huntCadenceAllows(measuredHz, want, lost);
}

int quantap_grid_hunt_may_absorb(
    double measuredHz,
    int lost,
    double candidateHz,
    double packHz) {
    double want = huntSanitize(candidateHz);
    double pack = huntSanitizeOrZero(packHz);
    if (huntCadenceAllows(measuredHz, want, lost)) {
        return quantap_tap_grid_may_absorb(1, measuredHz);
    }
    // Pack at candidate or unset: no pack-lag absorb.
    if (!(pack >= huntPCMMin()) || quantap_hal_rate_matches(pack, want) != 0) return 0;
    // Leftover TAP at old pack Hz is mute/drop, not pack-lag absorb.
    if (huntCadenceAllows(measuredHz, pack, lost)) return 0;
    if (!quantap_grid_hunt_is_delivering(measuredHz, lost, 0)) return 0;
    return quantap_tap_grid_may_absorb(1, measuredHz);
}

int quantap_grid_hunt_sliding_off_dwell_windows(double candidateHz) {
    double hz = huntLiveRate(candidateHz) ? candidateHz : huntPCMMin();
    if (!(hz > 0) || !std::isfinite(hz)) hz = huntPCMMin();
    if (hz <= kPackMatchConfirmLowBandMaxHz + 1.0) {
        return quantapGridHuntSlidingOffDwellLow;
    }
    if (hz <= kPackMatchConfirmMidBandMaxHz + 1.0) {
        return quantapGridHuntSlidingOffDwellMid;
    }
    return quantapGridHuntSlidingOffDwellHigh;
}

int quantap_grid_hunt_should_reject_after_alive(
    double measuredHz,
    int lost,
    double candidateHz,
    int silent,
    int gridMayAbsorb) {
    if (silent) return 0;
    if (!quantap_grid_hunt_is_alive_at_candidate(measuredHz, lost, candidateHz)) {
        return 0;
    }
    // Hunt step is step-off strict bad — hog park still rejects.
    if (!gridMayAbsorb) return 1;
    return 0;
}

int quantap_grid_hunt_skip_why(
    double measuredHz,
    int silent,
    double candidateHz,
    int gridMayAbsorb,
    int musicIO,
    int offGrid) {
    if (silent) return quantapGridHuntWhySilent;
    if (!huntMeasuredCadenceLive(measuredHz)) return quantapGridHuntWhyDark;
    if (!quantap_grid_hunt_is_alive_at_candidate(measuredHz, 0, candidateHz)) {
        return quantapGridHuntWhyWrongHz;
    }
    if (!gridMayAbsorb) return quantapGridHuntWhyHogPark;
    if (!musicIO) return quantapGridHuntWhyMusicIdle;
    if (offGrid) return quantapGridHuntWhyGridOff;
    return quantapGridHuntWhyNone;
}

double quantap_grid_hunt_cadence_tight_tol(void) {
    return kPCMCadenceTolerance;
}

int quantap_grid_hunt_cadence_tight_windows(void) {
    return quantapGridHuntCadenceTightWindows;
}

int quantap_grid_hunt_cadence_tight_allows(
    double measuredHz,
    double wantHz,
    int lost) {
    return huntCadenceAllows(measuredHz, huntSanitize(wantHz), lost);
}

int quantap_grid_hunt_measured_outside_lock_band(
    double measuredHz,
    int lost,
    double lockedHz) {
    if (lost || !huntMeasuredCadenceLive(measuredHz) || !huntLiveRate(lockedHz)) return 0;
    return huntCadenceAllows(measuredHz, huntSanitize(lockedHz), 0) ? 0 : 1;
}

QuantapGridHuntCadenceTightAdvance quantap_grid_hunt_advance_cadence_tight(
    int previousTightWindows,
    uint64_t lastSeenSeq,
    uint64_t cadenceSeq,
    double measuredHz,
    int lost,
    double candidateHz) {
    QuantapGridHuntCadenceTightAdvance out{};
    out.tightWindows = previousTightWindows;
    out.seenSeq = lastSeenSeq;
    if (cadenceSeq == lastSeenSeq) {
        out.ready = huntOn(
            previousTightWindows >= quantapGridHuntCadenceTightWindows);
        return out;
    }
    out.seenSeq = cadenceSeq;
    const double want = huntSanitize(candidateHz);
    if (huntCadenceAllows(measuredHz, want, lost)) {
        out.tightWindows = previousTightWindows + 1;
    } else {
        out.tightWindows = 0;
    }
    out.ready = huntOn(
        out.tightWindows >= quantapGridHuntCadenceTightWindows);
    return out;
}

int quantap_grid_hunt_sliding_dwell_expired(
    uint64_t offStartNs,
    uint64_t nowNs,
    double candidateHz) {
    if (offStartNs == 0 || nowNs < offStartNs) return 0;
    const uint64_t budget = slidingBudgetNs(
        candidateHz,
        quantap_grid_hunt_sliding_off_dwell_windows(candidateHz));
    if (budget == 0) return 0;
    return huntOn(nowNs - offStartNs >= budget);
}

int quantap_grid_hunt_is_pause_or_silent(int silent, int musicIO) {
    return huntOn(silent || !musicIO);
}

int quantap_grid_hunt_locked_cadence_holds_dac(int silent, int cadenceReady, int measuredOutsideLock) {
    if (silent || cadenceReady == 0 || measuredOutsideLock) return 0;
    return 1;
}

int quantap_grid_hunt_locked_may_rehunt(
    double candidateHz,
    double packHz,
    int packBits,
    int candidateBits) {
    if (!quantap_grid_hunt_pack_matches_candidate(
            packHz, packBits, candidateHz, candidateBits)) {
        return 1;
    }
    return 0;
}

int quantap_grid_hunt_lock_hold_blocks_step(int lockHold, int alreadyLockedAtCandidate) {
    return (lockHold != 0 && alreadyLockedAtCandidate != 0) ? 1 : 0;
}

uint64_t quantap_grid_hunt_probe_throttle_ns(void) {
    return kProbeThrottleNs;
}

void quantap_grid_hunt_log_fingerprint(
    QuantapGridHuntLogFingerprint* out,
    const QuantapGridHuntDecision* decision) {
    if (out == nullptr) return;
    QuantapGridHuntLogFingerprint blank{};
    *out = blank;
    if (decision == nullptr) return;
    out->valid = 1;
    out->action = decision->action;
    out->state = decision->state;
    out->why = decision->why;
    out->musicIO = huntOn(decision->musicIO);
    out->mayPlay = huntOn(decision->mayPlay);
    out->shouldReject = huntOn(decision->shouldReject);
    out->silent = huntOn(decision->silent);
    out->lost = huntOn(decision->lost);
    out->modified24 = huntOn(decision->modified24);
    out->absorb = huntOn(decision->absorb);
    out->confirm16 = decision->confirm16;
    out->confirm24 = decision->confirm24;
    out->seenCadenceGap = huntOn(decision->seenCadenceGap);
    out->candidateHz = hzInt(decision->candidateHz);
    out->packHz = hzInt(decision->packHz);
    out->tapHz = hzInt(decision->tapHz);
}

int quantap_grid_hunt_should_log_decision(
    const QuantapGridHuntLogFingerprint* _Nullable previous,
    const QuantapGridHuntDecision* current,
    uint64_t nowNs,
    uint64_t lastLogNs) {
    if (current == nullptr) return 0;
    if (current->apply) return 1;
    QuantapGridHuntLogFingerprint cur{};
    quantap_grid_hunt_log_fingerprint(&cur, current);
    if (previous == nullptr || !previous->valid) return 1;
    if (!fingerprintEqual(*previous, cur)) return 1;
    // Suppress periodic heartbeat logs while locked and playing; log only transitions and fingerprint changes.
    if (huntOn(current->mayPlay) && current->action != quantapGridHuntActionStep && current->action != quantapGridHuntActionPlay && current->action != quantapGridHuntActionPark && current->action != quantapGridHuntActionRehunt) {
        return 0;
    }
    if (lastLogNs == 0) return 1;
    if (nowNs < lastLogNs) return 1;
    return huntOn(nowNs - lastLogNs >= kProbeThrottleNs);
}
}

/// Held after walk exhausted: counts complete live windows at parked rate (1 = clean, 0 = pending, -1 = dirty/wrong rate).
