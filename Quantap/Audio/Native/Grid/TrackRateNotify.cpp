#include "TrackRateNotify.h"

#include <cmath>
#include <atomic>

#include "GridHuntListen.h"
#include "GridSessionBridge.h"
#include "MixPlaybackBridge.h"
#include "MusicRateSeedBridge.h"
#include "TapGridBins.h"

namespace {

constexpr double kUnboundPendingFlushMaxAgeSeconds = 8.0;

int ownsLockRate(int phase) {
    return phase == quantapTrackRatePhaseHandingOff || phase == quantapTrackRatePhasePlaying;
}

int inFlight(int phase) {
    return phase == quantapTrackRatePhaseHunting || phase == quantapTrackRatePhaseHeld || ownsLockRate(phase);
}

double trustedWalkSeedHz(double hz, int hasHz) {
    if (!hasHz) return 0.0;
    return quantap_play_rate_keep_hz(hz);
}

int pendingIsHuntRate(double hz, int hasHz) {
    if (!hasHz) return 0;
    return quantap_play_rate_keep_hz(hz) > 0.0 ? 1 : 0;
}

int ratesEqual(double a, int hasA, double b, int hasB) {
    if (!hasA || !hasB) return 0;
    const double keptA = quantap_play_rate_keep_hz(a);
    const double keptB = quantap_play_rate_keep_hz(b);
    return keptA > 0.0 && keptB > 0.0 && quantap_hal_rate_matches(keptA, keptB) != 0 ? 1 : 0;
}

int pendingMatchesSeed(double pendingHz, int hasPending, double seedHz) {
    return ratesEqual(pendingHz, hasPending, seedHz, 1);
}

int lockedSeedDisagrees(double lockedHz, int hasLocked, double seedHz, int hasSeed) {
    if (!hasLocked || !hasSeed) return 0;
    const double keptLocked = quantap_play_rate_keep_hz(lockedHz);
    const double keptSeed = quantap_play_rate_keep_hz(seedHz);
    if (!(keptLocked > 0.0) || !(keptSeed > 0.0)) return 0;
    return quantap_hal_rate_matches(keptLocked, keptSeed) != 0 ? 0 : 1;
}

int inFlightRateMatchesSeed(
    int phase,
    double candidateHz,
    int hasCandidate,
    double lockedHz,
    int hasLocked,
    double seedHz) {
    if (!(quantap_play_rate_keep_hz(seedHz) > 0.0)) return 0;
    double activeHz = 0.0;
    int hasActive = 0;
    if (ownsLockRate(phase)) {
        activeHz = lockedHz;
        hasActive = hasLocked;
    } else {
        if (hasCandidate) {
            activeHz = candidateHz;
            hasActive = 1;
        } else {
            activeHz = lockedHz;
            hasActive = hasLocked;
        }
    }
    return ratesEqual(activeHz, hasActive, seedHz, 1);
}

int mayKeepLockAcrossTrack(int phase, double lockedHz, int hasLocked) {
    if (!ownsLockRate(phase) || !hasLocked) return 0;
    return quantap_play_rate_keep_hz(lockedHz) > 0.0 ? 1 : 0;
}

void setDecision(QuantapTrackRateNotifyDecision* out, int action, int flush) {
    out->action = action;
    out->flushPendingToNew = flush ? 1 : 0;
}

void firstIdentityWhileActive(
    const QuantapTrackRateNotifyInput* in,
    QuantapTrackRateNotifyDecision* out) {
    const int pendingValid = pendingIsHuntRate(in->pendingLockHz, in->hasPendingLockHz);
    const double age = in->hasPendingAge ? in->pendingAgeSeconds : 0.0;
    const int stale = pendingValid && age > kUnboundPendingFlushMaxAgeSeconds;
    if (in->gridClean) {
        setDecision(out, quantapTrackRateNotifyAdopt, pendingValid);
        return;
    }
    if (stale) {
        setDecision(out, quantapTrackRateNotifySwitchTrackRepark, 0);
        return;
    }
    setDecision(out, quantapTrackRateNotifyAdopt, 0);
}

int mayGaplessAlbumKeepLock(
    int gridTrusted,
    int albumUnchanged,
    int identitiesDistinct) {
    return gridTrusted && albumUnchanged && identitiesDistinct ? 1 : 0;
}

} // namespace

int quantap_track_rate_grid_clean_for_pending_flush(
    int confirm16,
    int confirm24,
    int modified24) {
    return !modified24 && (confirm16 > 0 || confirm24 > 0) ? 1 : 0;
}

int quantap_track_rate_grid_bit_perfect_for_store(
    int confirm16,
    int confirm24,
    int modified24) {
    if (modified24) return 0;
    const int need = quantap_grid_thresholds().confirmWindows;
    const int maxConfirm = confirm16 > confirm24 ? confirm16 : confirm24;
    return maxConfirm >= need ? 1 : 0;
}

int quantap_track_rate_locked_seed_disagrees(
    double lockedHz,
    int hasLocked,
    double seedHz,
    int hasSeed) {
    return lockedSeedDisagrees(lockedHz, hasLocked, seedHz, hasSeed);
}

int quantap_track_rate_may_keep_lock_across_track(
    int sessionPhase,
    double lockedHz,
    int hasLockedHz) {
    return mayKeepLockAcrossTrack(sessionPhase, lockedHz, hasLockedHz);
}

int quantap_track_rate_may_remember_lock(
    double lockHz,
    int confirm16,
    int confirm24,
    int modified24) {
    if (quantap_grid_hunt_rate_mask_bit(lockHz) < 0) return 0;
    return quantap_track_rate_grid_bit_perfect_for_store(confirm16, confirm24, modified24);
}

int quantap_track_rate_may_snap_cross_track_notify(int action) {
    return action == quantapTrackRateNotifySwitchTrackRepark ? 1 : 0;
}

void quantap_track_rate_soft_keep_plan(
    const QuantapTrackRateSoftKeepInput* input,
    QuantapTrackRateSoftKeepPlan* out) {
    if (out == nullptr) return;
    out->softCrossTrackKeep = 0;
    out->gaplessAlbumKeep = 0;
    if (input == nullptr) return;

    const int identitiesDistinct = input->identitiesDistinct;
    if (!identitiesDistinct) return;

    if (input->sessionOwnsLockRate) {
        out->softCrossTrackKeep = 1;
        // Playing already kept the lock; still flag an album continuum so
        // play-kick can continue the FIR like a same-rate scrub.
        const int playingTrusted =
            input->bitPerfectAtNotify || input->gridCleanAtNotify || input->cadenceAliveAtLock;
        out->gaplessAlbumKeep = mayGaplessAlbumKeepLock(playingTrusted, input->albumUnchanged, 1);
        return;
    }

    if (input->hasLockedHz && lockedSeedDisagrees(input->lockedHz, 1, input->nextSeedHz, input->hasNextSeedHz))
        return;

    const int gridTrusted =
        input->bitPerfectAtNotify || input->gridCleanAtNotify || input->cadenceAliveAtLock;

    if (mayGaplessAlbumKeepLock(gridTrusted, input->albumUnchanged, 1)) {
        out->gaplessAlbumKeep = 1;
        out->softCrossTrackKeep = 1;
        return;
    }

    if (!input->bitPerfectAtNotify) return;

    if (input->previousKeyKind == quantapTrackRateKeyPid && input->nextKeyKind == quantapTrackRateKeyPid) {
        out->softCrossTrackKeep = 1;
        return;
    }
    const int pidTkCross = (input->previousKeyKind == quantapTrackRateKeyPid && input->nextKeyKind == quantapTrackRateKeyTk) || (input->previousKeyKind == quantapTrackRateKeyTk && input->nextKeyKind == quantapTrackRateKeyPid);
    if (pidTkCross) {
        out->softCrossTrackKeep = 1;
        return;
    }
    if (input->hasLockedHz && input->hasNextSeedHz && trustedWalkSeedHz(input->nextSeedHz, 1) != 0.0 && !lockedSeedDisagrees(input->lockedHz, 1, input->nextSeedHz, 1))
        out->softCrossTrackKeep = 1;
}

double quantap_track_rate_unbound_pending_flush_max_age_seconds(void) {
    return kUnboundPendingFlushMaxAgeSeconds;
}

void quantap_track_rate_first_identity_while_active(
    const QuantapTrackRateNotifyInput* input,
    QuantapTrackRateNotifyDecision* out) {
    if (input == nullptr || out == nullptr) return;
    firstIdentityWhileActive(input, out);
}

void quantap_track_rate_notify_decide(
    const QuantapTrackRateNotifyInput* input,
    QuantapTrackRateNotifyDecision* out) {
    if (out == nullptr) return;
    setDecision(out, quantapTrackRateNotifyIgnore, 0);
    if (input == nullptr || !input->hasNextIdentity) return;

    const int sameIdentity = input->hasPreviousIdentity && input->identitiesEqual;
    const double seedHz = trustedWalkSeedHz(input->nextSeedHz, input->hasNextSeedHz);
    const int hasSeed = seedHz != 0.0 ? 1 : 0;

    const int seedMatches = inFlightRateMatchesSeed(
        input->sessionPhase, input->candidateHz, input->hasCandidateHz, input->lockedHz, input->hasLockedHz, seedHz);
    if (inFlight(input->sessionPhase) && !sameIdentity && hasSeed && !seedMatches) {
        // HandingOff may keep the lock on a seed mismatch; Playing must repark.
        if (input->sessionPhase == quantapTrackRatePhaseHandingOff &&
            input->hasLockedHz && quantap_play_rate_keep_hz(input->lockedHz) > 0.0) {
            const int flush = pendingIsHuntRate(input->pendingLockHz, input->hasPendingLockHz);
            setDecision(out, quantapTrackRateNotifySwitchTrackKeepLock, flush);
            return;
        }
        const int flush = pendingMatchesSeed(input->pendingLockHz, input->hasPendingLockHz, seedHz);
        setDecision(out, quantapTrackRateNotifySwitchTrackRepark, flush);
        return;
    }

    const int same = !input->hasPreviousIdentity || input->identitiesEqual;
    if (same) {
        if (!input->hasPreviousIdentity && inFlight(input->sessionPhase)) {
            if (hasSeed) {
                const int flush =
                    input->gridClean && pendingIsHuntRate(input->pendingLockHz, input->hasPendingLockHz);
                setDecision(out, quantapTrackRateNotifyAdopt, flush);
                return;
            }
            firstIdentityWhileActive(input, out);
            return;
        }
        const int midHuntPivot =
            (input->sessionPhase == quantapTrackRatePhaseHunting || input->sessionPhase == quantapTrackRatePhaseHeld) && hasSeed && !seedMatches;
        if (midHuntPivot) {
            const int flush = pendingMatchesSeed(input->pendingLockHz, input->hasPendingLockHz, seedHz);
            setDecision(out, quantapTrackRateNotifySwitchTrackRepark, flush);
            return;
        }
        const int flush = pendingIsHuntRate(input->pendingLockHz, input->hasPendingLockHz);
        setDecision(out, quantapTrackRateNotifyAdopt, flush);
        return;
    }

    switch (input->sessionPhase) {
    case quantapTrackRatePhaseIdle:
        setDecision(out, quantapTrackRateNotifyAdoptNewTrackIdle, 0);
        return;
    case quantapTrackRatePhaseHunting:
    case quantapTrackRatePhaseHeld:
    case quantapTrackRatePhaseHandingOff:
    case quantapTrackRatePhasePlaying: {
        const int flush = pendingIsHuntRate(input->pendingLockHz, input->hasPendingLockHz);
        if (mayKeepLockAcrossTrack(input->sessionPhase, input->lockedHz, input->hasLockedHz)) {
            // Missing seed is not a rate change. Playing Reparks only on a
            // confirmed seed mismatch; HandingOff may keep even then.
            if (input->sessionPhase == quantapTrackRatePhaseHandingOff || !hasSeed ||
                seedMatches) {
                setDecision(out, quantapTrackRateNotifySwitchTrackKeepLock, flush);
                return;
            }
            setDecision(out, quantapTrackRateNotifySwitchTrackRepark, flush);
            return;
        }
        if (hasSeed && seedMatches) {
            setDecision(out, quantapTrackRateNotifyAdopt, flush);
            return;
        }
        setDecision(out, quantapTrackRateNotifySwitchTrackRepark, flush);
        return;
    }
    default:
        setDecision(out, quantapTrackRateNotifyIgnore, 0);
        return;
    }
}

namespace {
struct TrackRateNotifyMailbox {
    static constexpr uint64_t kHasBit = 1ULL;
    static constexpr uint64_t kGaplessBit = 2ULL;
    std::atomic<uint64_t> pending{0};
    std::atomic<uint64_t> taken{0};

    static uint64_t pack(bool has, int32_t action, int gaplessAlbumKeep) {
        return (has ? kHasBit : 0ULL) |
               (gaplessAlbumKeep != 0 ? kGaplessBit : 0ULL) |
               (static_cast<uint64_t>(static_cast<uint32_t>(action)) << 32);
    }
};
TrackRateNotifyMailbox gNotifyMailbox;
} // namespace

extern "C" {

void quantap_hunt_identity_note_notify_action(int32_t action, int gaplessAlbumKeep) {
    gNotifyMailbox.pending.store(
        TrackRateNotifyMailbox::pack(true, action, gaplessAlbumKeep),
        std::memory_order_release);
}

int quantap_hunt_identity_take_notify_action(int32_t* out) {
    const uint64_t word = gNotifyMailbox.pending.exchange(0, std::memory_order_acq_rel);
    if ((word & TrackRateNotifyMailbox::kHasBit) == 0) {
        return 0;
    }
    const int32_t action = static_cast<int32_t>(word >> 32);
    const int gapless = (word & TrackRateNotifyMailbox::kGaplessBit) != 0 ? 1 : 0;
    if (out != nullptr) {
        *out = action;
    }
    gNotifyMailbox.taken.store(
        TrackRateNotifyMailbox::pack(false, action, gapless),
        std::memory_order_release);
    return 1;
}

int quantap_hunt_identity_taken_gapless_album_keep(void) {
    return (gNotifyMailbox.taken.load(std::memory_order_acquire) &
            TrackRateNotifyMailbox::kGaplessBit) != 0
               ? 1
               : 0;
}

int32_t quantap_hunt_identity_taken_notify_action(void) {
    return static_cast<int32_t>(gNotifyMailbox.taken.load(std::memory_order_acquire) >> 32);
}

void quantap_hunt_identity_clear_notify_action(void) {
    gNotifyMailbox.pending.store(0, std::memory_order_release);
    gNotifyMailbox.taken.store(0, std::memory_order_release);
}

int quantap_hunt_identity_adjust_play_kick_may_mix_park(int mayMixPark, int32_t action) {
    if (action == quantapTrackRateNotifySwitchTrackKeepLock) {
        return 0;
    }
    if (action == quantapTrackRateNotifySwitchTrackRepark) {
        return 1;
    }
    return mayMixPark;
}

int quantap_hunt_identity_play_kick_may_reset_fir(int32_t action, int gaplessAlbumKeep) {
    if (action == quantapTrackRateNotifySwitchTrackKeepLock && gaplessAlbumKeep != 0) {
        return 0;
    }
    return 1;
}

int quantap_music_notify_hold_while_delivering(
    int sessionPhase,
    int identitiesDistinct,
    int albumUnchanged,
    double measuredHz,
    int cadenceLost,
    double lockedHz) {
    if (quantap_grid_session_owns_lock_rate(sessionPhase) == 0) return 0;
    if (identitiesDistinct == 0 || albumUnchanged != 0) return 0;
    if (quantap_grid_hunt_is_delivering(measuredHz, cadenceLost, 0) == 0) return 0;
    if (!(quantap_play_rate_keep_hz(lockedHz) > 0.0)) return 0;
    return quantap_hal_rate_matches(measuredHz, lockedHz) != 0 ? 1 : 0;
}

} // extern "C"
