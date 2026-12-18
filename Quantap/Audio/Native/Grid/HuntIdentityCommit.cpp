#include "TrackRateNotify.h"

#include "AudioDeadlinePolicy.h"
#include "GridSessionDoor.h"
#include "KeepLeaveDoor.h"
#include "MusicRateSeedDoor.h"

extern "C" int quantap_same_clock_join_may_reset_grid_ramp(void);
extern "C" int quantap_grid_hunt_is_alive_at_candidate(double measuredHz, int lost, double candidateHz);

namespace {

void zeroPlan(QuantapHuntIdentityPlan* plan) {
    if (plan == nullptr) {
        return;
    }
    *plan = QuantapHuntIdentityPlan{};
}

void pushOp(QuantapHuntIdentityPlan* plan, int32_t op) {
    if (plan == nullptr || plan->opCount >= quantapHuntIdentityOpMax) {
        return;
    }
    plan->ops[plan->opCount++] = op;
}

int ratePresent(double hz) {
    return hz >= quantap_pcm_min_rate() ? 1 : 0;
}

void rememberOrDrop(QuantapHuntIdentityPlan* plan,
                    int flush,
                    int historyEnabled,
                    int hasMusicFile,
                    int bitPerfectStore,
                    int hasPending,
                    double pendingHz,
                    int32_t logOp,
                    int alreadyCleared) {
    if (flush != 0 && quantap_music_may_write_store(historyEnabled, hasMusicFile) != 0 &&
        bitPerfectStore != 0 && hasPending != 0) {
        plan->rememberHz = pendingHz;
        pushOp(plan, quantapHuntIdentityOpRememberPending);
        pushOp(plan, logOp);
        return;
    }
    if (alreadyCleared == 0 && hasPending != 0) {
        pushOp(plan, quantapHuntIdentityOpClearPending);
    }
}

void pushSeed(QuantapHuntIdentityPlan* plan, int hasNextSeed, double nextSeed, int hasFile, double fileHz) {
    double seed = 0.0;
    int hasSeed = 0;
    if (quantap_music_file_play_seed_hz(hasNextSeed, nextSeed, &seed) != 0) {
        hasSeed = 1;
    } else if (quantap_music_file_play_seed_hz(hasFile, fileHz, &seed) != 0) {
        hasSeed = 1;
    }
    if (hasSeed != 0) {
        plan->parkSeedHz = seed;
        plan->submitParkHz = seed;
        plan->submitParkHasHz = 1;
        pushOp(plan, quantapHuntIdentityOpSetParkSeed);
        pushOp(plan, quantapHuntIdentityOpAssignSeedIdentity);
    } else {
        pushOp(plan, quantapHuntIdentityOpClearParkSeed);
        pushOp(plan, quantapHuntIdentityOpClearSeedIdentity);
    }
}

QuantapTrackRateSoftKeepPlan computeSoftKeepPlan(const QuantapHuntIdentityKeepInput* in) {
    const int owns = quantap_grid_session_owns_lock_rate(in->sessionPhase);
    int cadenceAlive = 0;
    if (in->hasLockedHz != 0) {
        cadenceAlive = quantap_grid_hunt_is_alive_at_candidate(in->measuredHz, in->cadenceLost, in->lockedHz);
    }
    QuantapTrackRateSoftKeepInput softIn{};
    softIn.bitPerfectAtNotify = in->bitPerfectAtNotify;
    softIn.gridCleanAtNotify = in->gridCleanAtNotify;
    softIn.cadenceAliveAtLock = cadenceAlive;
    softIn.sessionOwnsLockRate = owns;
    softIn.hasLockedHz = in->hasLockedHz;
    softIn.lockedHz = in->lockedHz;
    softIn.hasNextSeedHz = in->hasNextSeedHz;
    softIn.nextSeedHz = in->nextSeedHz;
    softIn.previousKeyKind = in->previousKeyKind;
    softIn.nextKeyKind = in->nextKeyKind;
    softIn.identitiesDistinct = in->identitiesDistinct;
    softIn.albumUnchanged = in->albumUnchanged;
    QuantapTrackRateSoftKeepPlan soft{};
    quantap_track_rate_soft_keep_plan(&softIn, &soft);
    return soft;
}

void pushKeep(const QuantapHuntIdentityKeepInput* in, QuantapHuntIdentityPlan* plan) {
    plan->identityTrusted = quantap_music_trust_after_notify_bind();
    plan->flushPending = in->flushPending;
    if (in->hardLeaveCommitted != 0) {
        pushOp(plan, quantapHuntIdentityOpClearPending);
        pushOp(plan, quantapHuntIdentityOpAssignIdentity);
        pushOp(plan, quantapHuntIdentityOpAssignSeedIdentity);
        pushOp(plan, quantapHuntIdentityOpClearGapless);
        pushOp(plan, quantapHuntIdentityOpWipe);
        pushOp(plan, quantapHuntIdentityOpLogAdoptAfterHardLeave);
        return;
    }

    int hasFile = 0;
    double fileHz = 0.0;
    if (in->hasTrack != 0) {
        hasFile = quantap_music_file_seed_hz(
            in->kind, in->hasSampleRate, in->sampleRate, in->hasBitRate, in->bitRate,
            in->hasProbedDepth, in->probedDepth, in->hasProbedRate, in->probedRate, &fileHz);
    }

    const QuantapTrackRateSoftKeepPlan soft = computeSoftKeepPlan(in);
    plan->softCrossTrackKeep = soft.softCrossTrackKeep;
    plan->gaplessPreFence = soft.softCrossTrackKeep;
    plan->gaplessAlbumKeep = soft.gaplessAlbumKeep;

    const int bitPerfectStore = quantap_track_rate_grid_bit_perfect_for_store(
        in->confirm16, in->confirm24, in->modified24);

    pushOp(plan, quantapHuntIdentityOpClearPending);
    pushOp(plan, quantapHuntIdentityOpAssignIdentity);
    rememberOrDrop(
        plan, in->flushPending, in->historyEnabled, hasFile, bitPerfectStore,
        in->hasPending, in->pendingHz, quantapHuntIdentityOpLogKeepFlush, 1);
    pushOp(plan, quantapHuntIdentityOpAssignSeedIdentity);
    if (in->hasLockedHz != 0) {
        double stash = 0.0;
        if (quantap_music_soft_keep_stash_park_seed_hz(
                in->hasNextSeedHz, in->nextSeedHz, in->lockedHz, hasFile, fileHz, &stash) != 0) {
            plan->parkSeedHz = stash;
            pushOp(plan, quantapHuntIdentityOpSetParkSeed);
        }
    }

    int outPhase = 0;
    int outMode = 0;
    int effects[quantapGridSessionMaxEffects] = {};
    (void)quantap_grid_session_transition(
        in->sessionPhase, quantapGridSessionEventTrackKeep, quantapGridPlayingModeProven,
        1, 0, 0, 1, 1, &outPhase, &outMode, effects);
    plan->setPhase = 1;
    plan->phaseCode = outPhase;
    pushOp(plan, quantapHuntIdentityOpTrackKeep);
    pushOp(plan, quantapHuntIdentityOpProveKeep);
    if (in->egressGated != 0) {
        pushOp(plan, quantapHuntIdentityOpKeepEgress);
    } else if (quantap_keep_notify_wipes_ring(soft.softCrossTrackKeep) != 0) {
        pushOp(plan, quantapHuntIdentityOpWipe);
        pushOp(plan, quantapHuntIdentityOpLogWipeRings);
    }
    if (soft.softCrossTrackKeep != 0) {
        pushOp(
            plan,
            soft.gaplessAlbumKeep != 0 ? quantapHuntIdentityOpLogKeepAlbum
                                       : quantapHuntIdentityOpLogKeepSoft);
    } else {
        pushOp(plan, quantapHuntIdentityOpLogKeepGrace);
    }
}

QuantapHuntIdentityKeepInput keepFromCommit(const QuantapHuntIdentityCommitInput* in,
                                            int hasLocked,
                                            double lockedHz,
                                            int hasNextSeed,
                                            double nextSeed,
                                            int gridClean,
                                            int bitPerfect) {
    QuantapHuntIdentityKeepInput keep{};
    keep.hardLeaveCommitted = in->hardLeaveCommitted;
    keep.flushPending = 0;
    keep.historyEnabled = in->historyEnabled;
    keep.bitPerfectAtNotify = bitPerfect;
    keep.gridCleanAtNotify = gridClean;
    keep.hasPending = in->hasPendingLockHz;
    keep.pendingHz = in->pendingLockHz;
    keep.hasLockedHz = hasLocked;
    keep.lockedHz = lockedHz;
    keep.hasNextSeedHz = hasNextSeed;
    keep.nextSeedHz = nextSeed;
    keep.sessionPhase = in->sessionPhase;
    keep.albumUnchanged = in->albumUnchanged;
    keep.previousKeyKind = in->previousKeyKind;
    keep.nextKeyKind = in->nextKeyKind;
    keep.identitiesDistinct =
        (in->hasPreviousIdentity != 0 && in->identitiesEqual == 0) ? 1 : 0;
    keep.egressGated = in->egressGated;
    keep.confirm16 = in->confirm16;
    keep.confirm24 = in->confirm24;
    keep.modified24 = in->modified24;
    keep.measuredHz = in->measuredHz;
    keep.cadenceLost = in->cadenceLost;
    keep.hasTrack = in->hasTrack;
    keep.kind = in->kind;
    keep.hasSampleRate = in->hasSampleRate;
    keep.sampleRate = in->sampleRate;
    keep.hasBitRate = in->hasBitRate;
    keep.bitRate = in->bitRate;
    keep.hasProbedDepth = in->hasProbedDepth;
    keep.probedDepth = in->probedDepth;
    keep.hasProbedRate = in->hasProbedRate;
    keep.probedRate = in->probedRate;
    return keep;
}

void resolveCommitSeeds(
    const QuantapHuntIdentityCommitInput* input,
    int owns,
    int* outHasFile,
    double* outFileHz,
    int* outHasNextSeed,
    double* outNextSeed) {
    int hasFile = 0;
    double fileHz = 0.0;
    if (input->hasTrack != 0) {
        hasFile = quantap_music_file_seed_hz(
            input->kind,
            input->hasSampleRate,
            input->sampleRate,
            input->hasBitRate,
            input->bitRate,
            input->hasProbedDepth,
            input->probedDepth,
            input->hasProbedRate,
            input->probedRate,
            &fileHz);
    }
    double normalized = 0.0;
    double content = 0.0;
    int hasContent = 0;
    if (quantap_music_normalize_rate(input->hasProbedRate, input->probedRate, &normalized) != 0) {
        hasContent = quantap_music_file_play_seed_hz(1, normalized, &content);
    }
    double nextSeed = 0.0;
    const int hasNextSeed = quantap_music_notify_seed_hz(
        input->hasStored,
        input->storedHz,
        hasFile,
        fileHz,
        owns,
        hasContent,
        content,
        &nextSeed);
    *outHasFile = hasFile;
    *outFileHz = fileHz;
    *outHasNextSeed = hasNextSeed;
    *outNextSeed = nextSeed;
}

void decideCommitNotify(
    const QuantapHuntIdentityCommitInput* input,
    int hasLocked,
    int hasCandidate,
    int gridClean,
    int hasNextSeed,
    double nextSeed,
    QuantapTrackRateNotifyDecision* outDecision) {
    QuantapTrackRateNotifyInput notify{};
    notify.hasNextIdentity = 1;
    notify.hasPreviousIdentity = input->hasPreviousIdentity;
    notify.identitiesEqual = input->identitiesEqual;
    notify.sessionPhase = input->sessionPhase;
    notify.gridClean = gridClean;
    notify.hasPendingLockHz = input->hasPendingLockHz;
    notify.pendingLockHz = input->pendingLockHz;
    notify.hasPendingAge = input->hasPendingAge;
    notify.pendingAgeSeconds = input->pendingAgeSeconds;
    notify.hasLockedHz = hasLocked;
    notify.lockedHz = input->lockedHz;
    notify.hasNextSeedHz = hasNextSeed;
    notify.nextSeedHz = nextSeed;
    notify.hasCandidateHz = hasCandidate;
    notify.candidateHz = input->candidateHz;
    quantap_track_rate_notify_decide(&notify, outDecision);
}

} // namespace

extern "C" {

void quantap_hunt_identity_keep_plan(
    const QuantapHuntIdentityKeepInput* input,
    QuantapHuntIdentityPlan* out) {
    zeroPlan(out);
    if (input == nullptr || out == nullptr) {
        return;
    }
    pushKeep(input, out);
}

void quantap_hunt_identity_commit(
    const QuantapHuntIdentityCommitInput* input,
    QuantapHuntIdentityPlan* out) {
    zeroPlan(out);
    if (input == nullptr || out == nullptr) {
        return;
    }
    if (input->hasNextIdentity == 0) {
        out->action = quantapTrackRateNotifyIgnore;
        pushOp(out, quantapHuntIdentityOpClearGapless);
        return;
    }

    const int hasLocked = ratePresent(input->lockedHz);
    const int hasCandidate = ratePresent(input->candidateHz);
    const int gridClean = quantap_track_rate_grid_clean_for_pending_flush(
        input->confirm16, input->confirm24, input->modified24);
    const int bitPerfect = quantap_track_rate_grid_bit_perfect_for_store(
        input->confirm16, input->confirm24, input->modified24);
    const int owns = quantap_grid_session_owns_lock_rate(input->sessionPhase);

    int hasFile = 0;
    double fileHz = 0.0;
    int hasNextSeed = 0;
    double nextSeed = 0.0;
    resolveCommitSeeds(input, owns, &hasFile, &fileHz, &hasNextSeed, &nextSeed);

    QuantapTrackRateNotifyDecision decision{};
    decideCommitNotify(input, hasLocked, hasCandidate, gridClean, hasNextSeed, nextSeed, &decision);
    out->action = decision.action;
    out->flushPending = decision.flushPendingToNew;

    // Repark clears the gapless pack. Keep-lock leaves that pack up until the keep body decides.
    if (decision.action != quantapTrackRateNotifySwitchTrackKeepLock) {
        pushOp(out, quantapHuntIdentityOpClearGapless);
    }
    if (decision.action == quantapTrackRateNotifyIgnore) {
        return;
    }

    if (decision.action == quantapTrackRateNotifySwitchTrackKeepLock) {
        QuantapHuntIdentityKeepInput keep =
            keepFromCommit(input, hasLocked, input->lockedHz, hasNextSeed, nextSeed, gridClean, bitPerfect);
        keep.flushPending = decision.flushPendingToNew;
        pushKeep(&keep, out);
        return;
    }

    out->identityTrusted = quantap_music_trust_after_notify_bind();
    if (decision.action == quantapTrackRateNotifyAdopt) {
        if (input->identitiesEqual == 0 && quantap_same_clock_join_may_reset_grid_ramp() != 0) {
            pushOp(out, quantapHuntIdentityOpResetGridRamp);
        }
        pushOp(out, quantapHuntIdentityOpAssignIdentity);
        rememberOrDrop(
            out,
            decision.flushPendingToNew,
            input->historyEnabled,
            hasFile,
            bitPerfect,
            input->hasPendingLockHz,
            input->pendingLockHz,
            quantapHuntIdentityOpLogFlushPending,
            0);
        return;
    }

    if (decision.action == quantapTrackRateNotifySwitchTrackRepark) {
        pushOp(out, quantapHuntIdentityOpHardLeave);
        pushOp(out, quantapHuntIdentityOpProveClear);
    }
    pushOp(out, quantapHuntIdentityOpClearPending);
    pushOp(out, quantapHuntIdentityOpAssignIdentity);
    pushSeed(out, hasNextSeed, nextSeed, hasFile, fileHz);
    pushOp(out, quantapHuntIdentityOpClearSourceOrigin);
    if (decision.action == quantapTrackRateNotifySwitchTrackRepark) {
        rememberOrDrop(
            out,
            decision.flushPendingToNew,
            input->historyEnabled,
            hasFile,
            bitPerfect,
            input->hasPendingLockHz,
            input->pendingLockHz,
            quantapHuntIdentityOpLogSwitchFlush,
            1);
    }
    if (quantap_grid_hunt_may_park_from_tap(input->streaming, input->tapIOArmed) != 0 &&
        quantap_grid_hunt_may_drive_hunt(input->followsMusic) != 0) {
        pushOp(out, quantapHuntIdentityOpSubmitPark);
    }
}

} // extern "C"
