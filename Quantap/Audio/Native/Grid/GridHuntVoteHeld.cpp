#include "GridHuntAllowanceDoor.h"
#include "GridHuntInternal.hpp"
#include "MusicPostLockDoor.h"
#include "GridHuntKeep.h"
#include "GridHuntListen.h"
#include "GridHuntProveTick.h"
#include "KeepLeaveDoor.h"
#include <climits>

// True once Music has played at an unlocked candidate for kHuntStallNs without a step or lock.
bool huntStalled(QuantapGridHunt* h, double candidate, uint64_t nowNs) {
    if (h->stallSinceNs == 0 || h->stallCandidateHz != candidate || nowNs < h->stallSinceNs) {
        h->stallCandidateHz = candidate;
        h->stallSinceNs = nowNs == 0 ? 1 : nowNs;
        return false;
    }
    if (nowNs - h->stallSinceNs < kHuntStallNs) return false;
    h->stallSinceNs = nowNs == 0 ? 1 : nowNs;
    return true;
}

QuantapGridHuntDecision huntVoteIdle(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d) {
    int hasData = huntOn(huntLiveRate(sensors.measuredHz) || sensors.lost);
    d.action = quantapGridHuntActionWait;
    if (hasData) {
        d.action = quantapGridHuntActionPark;
        d.apply = 1;
        publishApply(hunt, d, sensors.nowNs);
        return d;
    }
    publishLast(hunt, d, sensors.nowNs);
    return d;
}

QuantapGridHuntDecision huntVoteHeld(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d) {
    d.action = quantapGridHuntActionHeld;
    d.state = quantapGridHuntStateHeld;
    d.aliveWindows = hunt->aliveWindows;
    d.seenCadenceGap = hunt->seenCadenceGap;
    d.mayPlay = quantap_grid_hunt_may_play(
        hunt->candidateHz,
        sensors.measuredHz,
        sensors.lost,
        sensors.slidingOn,
        sensors.silent,
        sensors.absorb,
        sensors.depthFoldedBits);
    d.why = quantap_grid_hunt_skip_why(
        sensors.measuredHz,
        sensors.silent,
        hunt->candidateHz,
        sensors.absorb,
        sensors.musicIO,
        huntOffGrid(sensors));
    int heldBits = 0;
    const int heldClean = heldCleanWindowAtCandidate(hunt, sensors, &heldBits);
    if (quantap_grid_hunt_is_delivering(
            sensors.measuredHz, sensors.lost, sensors.silent)) {
        if (quantap_atomic_load32(&hunt->applyPending) != 0) {
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
        // Fresh clean window at parked rate plays (data only, no Set/reseed).
        if (heldClean > 0) {
            d.action = quantapGridHuntActionPlay;
            d.why = quantapGridHuntWhyNone;
            d.apply = 1;
            d.mayPlay = 1;
            d.bits = heldBits;
            d.candidateHz = hunt->candidateHz;
            publishApply(hunt, d, sensors.nowNs);
            return d;
        }
        if (heldClean == 0 && !(sensors.musicIO && huntStalled(hunt, hunt->candidateHz, sensors.nowNs))) {
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
        d.action = quantapGridHuntActionPark;
        d.apply = 1;
        publishApply(hunt, d, sensors.nowNs);
        return d;
    }
    publishLast(hunt, d, sensors.nowNs);
    return d;
}

void publishLast(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs) {
    h->last.write(d);
    logDecision(h, d, nowNs);
}

void publishApply(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs) {
    h->applySlot.write(d);
    quantap_atomic_store32(&h->applyPending, 1);
    h->last.write(d);
    logDecision(h, d, nowNs);
}

QuantapGridHuntDecision blankDecision(const QuantapGridHunt* h) {
    QuantapGridHuntDecision d{};
    d.action = quantapGridHuntActionNone;
    d.state = h == nullptr ? quantapGridHuntStateIdle : h->state;
    d.candidateHz = h == nullptr ? kColdStartHz : h->candidateHz;
    d.why = quantapGridHuntWhyNone;
    d.parkToMs = -1;
    d.armCadenceSeq = h == nullptr ? 0 : h->armCadenceSeq;
    return d;
}

namespace {
constexpr int kLockGraceScale = 4;
}

/// Sticky-closes egress on sustained locked pause; softFeed keeps egress open across gapless splices.
int quantap_grid_hunt_apply_locked_pause_gate(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    double candidate) {
    if (quantap_music_post_lock_restart_paused() != 0) {
        hunt->lockedPauseMissWindows = 0;
        hunt->lastLockedPauseMissSeq = 0;
        return 0;
    }
    if (sensors.softFeed) {
        hunt->lockedPauseMissWindows = 0;
        hunt->lastLockedPauseMissSeq = 0;
        return 0;
    }
    if (sensors.musicIO) {
        hunt->lockedPauseMissWindows = 0;
        hunt->lastLockedPauseMissSeq = 0;
        return 0;
    }
    if (quantap_grid_hunt_locked_cadence_holds_dac(
            sensors.silent,
            hunt->cadenceReady,
            quantap_grid_hunt_measured_outside_lock_band(
                sensors.measuredHz, sensors.lost, candidate)) != 0) {
        hunt->lockedPauseMissWindows = 0;
        hunt->lastLockedPauseMissSeq = 0;
        return 0;
    }
    // Hover can drop Music's output flag while tap still delivers lock.
    if (quantap_grid_hunt_is_delivering(sensors.measuredHz, sensors.lost, sensors.silent) != 0) {
        hunt->lockedPauseMissWindows = 0;
        hunt->lastLockedPauseMissSeq = 0;
        return 0;
    }
    if (sensors.cadenceSeq != hunt->lastLockedPauseMissSeq) {
        hunt->lastLockedPauseMissSeq = sensors.cadenceSeq;
        if (hunt->lockedPauseMissWindows < INT_MAX) {
            hunt->lockedPauseMissWindows += 1;
        }
    }
    const int scrubNeed = quantap_grid_ioproc_count(
        candidate, quantapIOProcDialScrub);
    // Until musicIO reads 1 once after lock, use kLockGraceScale*scrubNeed so re-prepare isn't misread as pause.
    const int need = hunt->lockedPauseMusicSeen != 0 ? scrubNeed : scrubNeed * kLockGraceScale;
    if (scrubNeed > 0 && hunt->lockedPauseMissWindows >= need) {
        if (gAudioHuntEgressOpened.load(std::memory_order_relaxed) != 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                    "grid-hunt pause-gate close hz=%.0f miss=%d", candidate, hunt->lockedPauseMissWindows);
        }
        storeAudioHuntUnproven(1);
        storeAudioHuntEgressOpened(0);
        return 1;
    }
    return 0;
}

extern "C" {

QuantapGridHuntDecision quantap_grid_hunt_last_decision(
    const QuantapGridHunt* hunt) {
    QuantapGridHuntDecision empty{};
    if (hunt == nullptr) return empty;
    return hunt->last.read();
}

QuantapGridHuntDecision quantap_grid_hunt_take_apply(QuantapGridHunt* hunt) {
    QuantapGridHuntDecision empty{};
    if (hunt == nullptr) return empty;
    if (hunt->requeuedApply.apply != 0) {
        const QuantapGridHuntDecision d = hunt->requeuedApply;
        hunt->requeuedApply = QuantapGridHuntDecision{};
        return d;
    }
    if (quantap_atomic_exchange32(&hunt->applyPending, 0) == 0) return empty;
    return hunt->applySlot.read();
}

void quantap_grid_hunt_chrome(const QuantapGridHunt* hunt, QuantapGridHuntChrome* out) {
    if (out == nullptr) return;
    *out = QuantapGridHuntChrome{};
    if (hunt == nullptr) {
        out->candidateHz = quantap_grid_hunt_candidate_hz(nullptr);
        return;
    }
    out->armed = quantap_grid_hunt_is_armed(hunt);
    out->preRollOpen = quantap_grid_hunt_pre_roll_open(hunt);
    out->cadenceReady = quantap_grid_hunt_cadence_ready(hunt);
    out->candidateHz = quantap_grid_hunt_candidate_hz(hunt);
    out->candidateBits = quantap_grid_hunt_candidate_bits(hunt);
    out->triedMask = quantap_grid_hunt_tried_mask(hunt);
    out->lastDecision = quantap_grid_hunt_last_decision(hunt);
}

} // extern "C"

extern "C" {

void quantap_grid_hunt_apply_arm_listen(
    QuantapGridHunt* hunt,
    int state,
    double candidateHz,
    double packHz,
    uint32_t triedMask,
    uint64_t candidateStartNs,
    uint64_t armCadenceSeq,
    int candidateBits) {
    quantap_grid_hunt_arm(
        hunt,
        state,
        candidateHz,
        packHz,
        triedMask,
        candidateStartNs,
        armCadenceSeq,
        candidateBits);
}

void quantap_grid_hunt_apply_set_proven_rate(QuantapGridHunt* hunt, double lockedHz) {
    quantap_grid_hunt_set_proven_rate(hunt, lockedHz);
}

void quantap_grid_hunt_apply_set_held(QuantapGridHunt* hunt) {
    quantap_grid_hunt_set_held(hunt);
}

void quantap_grid_hunt_apply_disarm(QuantapGridHunt* hunt) {
    quantap_grid_hunt_disarm(hunt);
}

void quantap_grid_hunt_apply_open_egress(QuantapGridHunt* hunt) {
    quantap_grid_hunt_open_egress(hunt);
}

void quantap_grid_hunt_set_lock_hold(QuantapGridHunt* hunt, int hold) {
    if (hunt == nullptr) return;
    hunt->lockHold.store(hold != 0 ? 1 : 0, std::memory_order_release);
}

int quantap_grid_hunt_lock_hold(const QuantapGridHunt* hunt) {
    if (hunt == nullptr) return 0;
    return hunt->lockHold.load(std::memory_order_acquire);
}

} // extern "C"

int heldCleanWindowAtCandidate(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    int* bitsOut) {
    if (!sensors.musicIO || sensors.silent || sensors.lost || sensors.windowSparse) return 0;
    const double candidate = hunt->candidateHz;
    // Cadence-measured rate change: exit now, not a window verdict.
    if (!quantap_grid_hunt_is_alive_at_candidate(sensors.measuredHz, sensors.lost, candidate)) {
        hunt->parkLivePartialFrames = 0;
        hunt->parkLiveWindows = 0;
        return -1;
    }
    const int bits = quantap_grid_hunt_bit_perfect_bits(
        sensors.confirm16, sensors.confirm24, sensors.depthFoldedBits);
    const int clean = huntOn(
        !sensors.windowSparse && sensors.slidingOn && !sensors.slidingOff && (bits == 16 || bits == 24) && (sensors.ioprocBudget <= 0 || sensors.ioprocBadCount <= 0) && quantap_grid_hunt_is_alive_at_candidate(sensors.measuredHz, sensors.lost, candidate) && quantap_grid_hunt_pack_at_candidate(sensors.packHz, candidate));
    const int windowSamples = quantap_grid_depth_window_frames(candidate);
    const int frames = snappedIoprocFrames(sensors.ioprocFrames > 0 ? sensors.ioprocFrames : 0);
    int add = 0;
    if (frames > 0) {
        add = frames;
        hunt->parkFramesSinceClose += frames;
        if (hunt->lastParkLiveSeq == 0) hunt->lastParkLiveSeq = sensors.cadenceSeq;
    } else if (hunt->lastParkLiveSeq == 0) {
        hunt->lastParkLiveSeq = sensors.cadenceSeq;
    } else if (sensors.cadenceSeq != hunt->lastParkLiveSeq) {
        hunt->lastParkLiveSeq = sensors.cadenceSeq;
        const int since = hunt->parkFramesSinceClose;
        hunt->parkFramesSinceClose = 0;
        add = since > 0 ? (windowSamples - since % windowSamples) % windowSamples : windowSamples;
    }
    if (!clean) hunt->parkLiveWindows = 1;
    const int sum = hunt->parkLivePartialFrames;
    hunt->parkLivePartialFrames = sum > INT_MAX - add ? INT_MAX : sum + add;
    if (hunt->parkLivePartialFrames < windowSamples) return 0;
    hunt->parkLivePartialFrames = 0;
    const int dirty = hunt->parkLiveWindows;
    hunt->parkLiveWindows = 0;
    if (dirty) return -1;
    *bitsOut = bits;
    return 1;
}

static void postKeepProveApply(QuantapGridHunt* hunt, const QuantapKeepProveApply& apply) {
    hunt->keepProveApplySlot = apply;
    quantap_atomic_store32(&hunt->keepProveApplyPending, 1);
}

void quantap_grid_hunt_keep_post_apply_from_note(QuantapGridHunt* hunt, int code) {
    if (hunt == nullptr) return;
    QuantapKeepProveApply apply{};
    if (quantap_grid_hunt_prove_decide_apply(hunt, code, &apply) == 0) return;
    postKeepProveApply(hunt, apply);
}

void quantap_grid_hunt_keep_arm_command(
    QuantapGridHunt* hunt,
    double hz,
    int wantBits,
    int softRide,
    double preferredHz,
    int hasPreferred,
    int modified24) {
    if (softRide != 0) {
        quantap_grid_hunt_keep_arm_ride(hunt, hz, wantBits, 1, preferredHz, hasPreferred);
    } else {
        quantap_grid_hunt_keep_arm_ride(hunt, hz, wantBits, 0, 0.0, 0);
    }
    quantap_grid_hunt_keep_sync_modified(hunt, modified24);
    hunt->keepModifiedAtArm = hunt->keepModified24;
}

void quantap_grid_hunt_keep_sync_modified(QuantapGridHunt* hunt, int modified24) {
    if (hunt == nullptr) return;
    hunt->keepModified24 = modified24 != 0 ? 1 : 0;
}

void quantap_grid_hunt_requeue_apply(QuantapGridHunt* hunt, QuantapGridHuntDecision decision) { // cppcheck-suppress passedByValue
    if (hunt == nullptr || !decision.apply) return;
    if (hunt->requeuedApply.apply != 0 || quantap_atomic_load32(&hunt->applyPending) != 0) return;
    hunt->requeuedApply = decision;
}

QuantapGridHuntDecision huntVoteAfterCadence(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d,
    double candidate,
    int sawIoproc,
    int frames,
    int bitsNow,
    int cadenceJustOpened) {
    const uint64_t seenSeq = hunt->lastCadenceSeq;
    const int preroll = quantap_hunt_preroll_samples(candidate);
    const int bitPerfectNow = huntOn(bitsNow == 16 || bitsNow == 24);

    const int depthFrames = quantap_grid_depth_window_frames(candidate);
    const int cadenceFrames = depthFrames;
    // Start counting Off-grace frames strictly after Cadence-open window.
    const int framesBeforeGrace = hunt->liveAfterCadenceFrames;
    if (hunt->huntingOffGraceArmed && !cadenceJustOpened) {
        int add = 0;
        if (frames > 0) {
            add = frames;
        } else if (
            cadenceFrames > 0 && sensors.cadenceSeq != hunt->lastLiveAfterCadenceSeq) {
            hunt->lastLiveAfterCadenceSeq = sensors.cadenceSeq;
            add = cadenceFrames;
        }
        if (add > 0) {
            if (hunt->liveAfterCadenceFrames > INT_MAX - add) {
                hunt->liveAfterCadenceFrames = INT_MAX;
            } else {
                hunt->liveAfterCadenceFrames += add;
            }
        }
    }
    const int lockedHere = alreadyLockedAtCandidate(hunt, candidate);
    // Locked same-rate soft Off uses allowance path; dense hard or mismatch uses Source-depth leave.
    const int sourceLeaveCommit = noteLockedSourceOff(
        hunt, sensors, lockedHere, sawIoproc, frames, depthFrames);
    // Hunting Off->Step waits lock-confirm depths so hop residue doesn't Step past a true rate.
    const int graceDepths = quantap_grid_hunt_lock_confirm_needed(
        candidate);
    const int graceNeedFrames = (depthFrames > 0 && graceDepths > 0)
                                    ? depthFrames * graceDepths
                                    : depthFrames;
    const int huntingOffGrace = huntOn(
        !lockedHere && hunt->huntingOffGraceArmed && (graceNeedFrames <= 0 || framesBeforeGrace < graceNeedFrames));

    // Require pack match for Play, not Off->Step.
    const int packAtCandidate = quantap_grid_hunt_pack_at_candidate(
        sensors.packHz,
        candidate);

    const int ioprocVotesStep = huntOffGrid(sensors);
    const int q = quantapTapIOProcFrames;
    if (sourceLeaveCommit) {
        // Source committed leave-lock: hard-gate DAC, drop keep/scrub watch, then Step.
        if (hunt->keepWatch.load(std::memory_order_acquire) != 0) {
            quantap_grid_hunt_keep_clear(hunt);
        }
        if (hunt->scrubWatch.load(std::memory_order_acquire) != 0) {
            quantap_grid_hunt_scrub_clear(hunt);
        }
        storeAudioHuntUnproven(1);
        storeAudioHuntEgressOpened(0);
        // Don't stick srcBlock on leave-lock (would wait for clean pre-roll and block gridOff Step).
        hunt->srcBlock = 0;
        d.cutFrames = hunt->sourceOffRunFrames;
        hunt->sourceOffRunFrames = 0;
        applyHuntStep(hunt, &d, candidate, seenSeq);
        // Drop lock identity after Step so open cannot reopen old lock before park arm.
        hunt->lockedHz = 0;
        hunt->lockedBits = 0;
        storeAudioLockedHz(0);
        d.why = quantapGridHuntWhyGridOff;
        publishApply(hunt, d, sensors.nowNs);
        return d;
    }
    if (ioprocVotesStep && sawIoproc && huntingOffGrace) {
        // First-arm hop residue: don't Step/burn prove; still count diagnostic IOProcs.
        if (frames > 0 && q > 0) {
            int procs = frames / q;
            if (procs < 1) procs = 1;
            if (hunt->budgetIoprocUsed > 1000000000 - procs)
                hunt->budgetIoprocUsed = 1000000000;
            else
                hunt->budgetIoprocUsed += procs;
        }
        hunt->badSamples = 0;
        hunt->cutFrames = 0;
    } else if (ioprocVotesStep && sawIoproc) {
        // Off rejects: restart dyadic-check count.
        hunt->earlyProveWindows = 0;
        hunt->lastEarlyProveSeq = sensors.cadenceSeq;
        if (frames > 0 && q > 0) {
            int procs = frames / q;
            if (procs < 1) procs = 1;
            if (hunt->budgetIoprocUsed > 1000000000 - procs)
                hunt->budgetIoprocUsed = 1000000000;
            else
                hunt->budgetIoprocUsed += procs;
        }
        hunt->goodSamples = 0;
        if (frames > 0) {
            const int opening = hunt->badSamples == 0;
            if (hunt->badSamples > INT_MAX - frames)
                hunt->badSamples = INT_MAX;
            else
                hunt->badSamples += frames;
            int tail = frames;
            if (opening && sensors.ioprocFirstOff >= 0 && sensors.ioprocFirstOff < frames) {
                tail = frames - sensors.ioprocFirstOff;
            }
            if (opening) {
                // Locked: gate/Step only on Source commit above.
                hunt->cutFrames = tail;
            } else if (hunt->cutFrames > INT_MAX - frames) {
                hunt->cutFrames = INT_MAX;
            } else {
                hunt->cutFrames += frames;
            }
        }
        if (lockedHere) {
            d.why = quantap_grid_hunt_skip_why(
                sensors.measuredHz, sensors.silent, candidate,
                sensors.absorb, sensors.musicIO, ioprocVotesStep);
            d.action = quantapGridHuntActionWait;
            d.aliveWindows = hunt->aliveWindows;
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
    }
    if (!ioprocVotesStep && hunt->badSamples != 0) {
        if (sawIoproc) {
            hunt->badSamples = 0;
            hunt->cutFrames = 0;
            // Scrub false-Off reopens while egressOpened; sticky pauseHold stays gated until wipe+open_egress.
            if (lockedHere && hunt->lockedHz >= huntPCMMin() &&
                gAudioHuntEgressOpened.load(std::memory_order_relaxed) != 0) {
                storeAudioHuntUnproven(0);
            }
        } else {
            d.action = quantapGridHuntActionWait;
            d.aliveWindows = hunt->aliveWindows;
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
    } else if (ioprocVotesStep) {
        if (lockedHere) {
            d.why = quantap_grid_hunt_skip_why(
                sensors.measuredHz, sensors.silent, candidate,
                sensors.absorb, sensors.musicIO, ioprocVotesStep);
            d.action = quantapGridHuntActionWait;
            d.aliveWindows = hunt->aliveWindows;
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
    }
    if (hunt->srcBlock) {
        if (!sawIoproc) {
            d.action = quantapGridHuntActionWait;
            d.aliveWindows = hunt->aliveWindows;
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
        if (hunt->goodSamples < preroll) {
            d.action = quantapGridHuntActionWait;
            d.aliveWindows = hunt->aliveWindows;
            publishLast(hunt, d, sensors.nowNs);
            return d;
        }
    }

    // Pack is pre-DSP Mix-side pipe; require pack==candidate for Play without resetting Cadence on lag.
    if (!alreadyLockedAtCandidate(hunt, candidate)) {
        int bits = bitsNow;
        if (bits != 16 && bits != 24 && (sensors.depthFoldedBits == 16 || sensors.depthFoldedBits == 24)) {
            bits = sensors.depthFoldedBits;
        }
        const int kind = quantap_grid_ioproc_decide(
            hunt,
            bits,
            packAtCandidate,
            ioprocVotesStep,
            sensors.tapPeak);
        if (kind == 2) {
            applyHuntStep(hunt, &d, candidate, seenSeq);
            d.why = quantapGridHuntWhyGridOff;
            publishApply(hunt, d, sensors.nowNs);
            return d;
        }
        if (kind == 1) {
            d.action = quantapGridHuntActionPlay;
            d.why = quantapGridHuntWhyNone;
            d.apply = 1;
            d.bits = bits;
            d.mayPlay = 1;
            hunt->lockedBits = bits;
            storeAudioLockedBits(bits);
            storeAudioLockedChannels(sensors.packChannels);
            hunt->state = quantapGridHuntStateHunting;
            hunt->dedupedSameRateRepark = 0;
            hunt->srcBlock = 0;
            hunt->goodSamples = 0;
            hunt->earlyProveWindows = 0;
            hunt->lastEarlyProveSeq = 0;
            publishApply(hunt, d, sensors.nowNs);
            return d;
        }
    }

    d.why = quantap_grid_hunt_skip_why(
        sensors.measuredHz,
        sensors.silent,
        candidate,
        sensors.absorb,
        sensors.musicIO,
        ioprocVotesStep);

    d.bits = bitsNow;
    const int bitPerfect = bitPerfectNow;

    if (alreadyLockedAtCandidate(hunt, candidate)) {
        d.mayPlay = huntOn(
            quantap_grid_hunt_may_play(
                candidate,
                sensors.measuredHz,
                sensors.lost,
                sensors.slidingOn,
                sensors.silent,
                sensors.absorb,
                sensors.depthFoldedBits) &&
            bitPerfect);
        d.action = quantapGridHuntActionWait;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }

    const int playable = huntOn(bitPerfect && !ioprocVotesStep);
    d.mayPlay = playable;

    d.action = quantapGridHuntActionWait;
    d.aliveWindows = hunt->aliveWindows;
    publishLast(hunt, d, sensors.nowNs);
    return d;
}
