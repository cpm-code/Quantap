#include "GridHuntAllowanceDoor.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"

extern "C" {

QuantapGridHuntDecision quantap_grid_hunt_on_window(
    QuantapGridHunt* hunt,
    QuantapGridHuntSensors sensors) {
    if (hunt == nullptr) return blankDecision(nullptr);
    HuntPackWindowGate held(hunt);
    QuantapGridHuntDecision d = blankDecision(hunt);
    if (!hunt->armed) return d;

    d.cadenceHz = sensors.measuredHz;
    d.lost = huntOn(sensors.lost);
    d.silent = huntOn(sensors.silent);
    d.tapPeak = sensors.tapPeak;
    d.meanBest = std::isfinite(sensors.meanBest) ? sensors.meanBest : 0.f;
    d.messyRate = std::isfinite(sensors.messyRate) ? sensors.messyRate : 0.f;
    d.hardResidual = huntOn(sensors.hardResidual);
    d.ioprocBadCount = sensors.ioprocBadCount;
    d.ioprocFrames = sensors.ioprocFrames;
    d.confirm16 = sensors.confirm16;
    d.confirm24 = sensors.confirm24;
    d.modified24 = huntOn(sensors.modified24);
    d.musicIO = huntOn(sensors.musicIO);
    d.absorb = huntOn(sensors.absorb);
    d.packHz = huntSanitizeOrZero(sensors.packHz);
    if (d.packHz >= huntPCMMin())
        hunt->packHz = d.packHz;
    else
        d.packHz = hunt->packHz;
    d.tapHz = huntSanitizeOrZero(sensors.tapHz);
    hunt->lastSlidingOn = huntOn(sensors.slidingOn);

    if (hunt->state == quantapGridHuntStateIdle) {
        return huntVoteIdle(hunt, sensors, d);
    }
    if (hunt->state == quantapGridHuntStateHeld) {
        return huntVoteHeld(hunt, sensors, d);
    }

    if (hunt->state != quantapGridHuntStateHunting) {
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }

    // Gap marker for probe/confirm only; lock never requires a gap.
    if (sensors.lost) {
        hunt->seenCadenceGap = 1;
    }
    d.seenCadenceGap = hunt->seenCadenceGap;

    // One pending apply in flight; avoid double-firing lock/step.
    if (quantap_atomic_load32(&hunt->applyPending) != 0) {
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }

    double candidate = hunt->candidateHz;
    d.candidateHz = candidate;
    if (sensors.musicIO && alreadyLockedAtCandidate(hunt, candidate)) {
        hunt->lockedPauseMusicSeen = 1; // ends the locked pause grace
    }
    d.armCadenceSeq = hunt->armCadenceSeq;
    d.parkToMs = -1;
    // Step on if Music plays unlocked here for kHuntStallNs.
    if (sensors.musicIO && !alreadyLockedAtCandidate(hunt, candidate)) {
        if (huntStalled(hunt, candidate, sensors.nowNs)) {
            applyHuntStep(hunt, &d, candidate, hunt->lastCadenceSeq);
            d.why = quantap_grid_hunt_skip_why(
                sensors.measuredHz, sensors.silent, candidate,
                sensors.absorb, sensors.musicIO, huntOffGrid(sensors));
            publishApply(hunt, d, sensors.nowNs);
            return d;
        }
    } else {
        hunt->stallSinceNs = 0;
    }

    QuantapGridHuntAliveAdvance adv = quantap_grid_hunt_advance_alive_window(
        hunt->aliveWindows,
        hunt->lastCadenceSeq,
        sensors.cadenceSeq,
        sensors.measuredHz,
        sensors.lost,
        sensors.silent,
        candidate);
    hunt->aliveWindows = adv.count;
    hunt->lastCadenceSeq = adv.seenSeq;

    d.aliveWindows = hunt->aliveWindows;

    const int cadenceAtCandidate = quantap_grid_hunt_is_alive_at_candidate(
        sensors.measuredHz,
        sensors.lost,
        candidate);
    if (!cadenceAtCandidate) {
        const int lockedHereMiss = alreadyLockedAtCandidate(hunt, candidate);
        const int holdLock = quantap_grid_hunt_lock_hold_blocks_step(
            hunt->lockHold.load(std::memory_order_acquire), lockedHereMiss);
        const int denseHardMiss = quantap_grid_hunt_is_dense_hard(
            sensors.hardResidual,
            sensors.ioprocBadCount,
            sensors.ioprocFrames);
        // Keep/scrub-seek/prove own Leave while soft; dense hard residual punches.
        const int graceOwnsLeave = lockedHereMiss && !denseHardMiss && (sensors.prove || hunt->keepWatch.load(std::memory_order_acquire) != 0 || (hunt->scrubWatch.load(std::memory_order_acquire) != 0 && hunt->scrubSeekPending.load(std::memory_order_acquire) != 0));
        // Punch on dense hard residual or catalog rate; meter soft blips against scrub allowance.
        int lockedCadenceMeterOnly = 0;
        double lockedFileJumpHz = 0;
        if (lockedHereMiss && !denseHardMiss) {
            lockedFileJumpHz = quantap_grid_hunt_tap_native_file_hz(
                sensors.measuredHz, candidate);
            if (quantap_grid_hunt_locked_rate_punch(
                    sensors.measuredHz, candidate, 0)) {
                hunt->lockedCadenceMissWindows = 0;
                hunt->lastLockedCadenceMissSeq = 0;
            } else {
                // Soft blip: meter unless grace owns Leave.
                if (!graceOwnsLeave && holdLock == 0 && sensors.cadenceSeq != hunt->lastLockedCadenceMissSeq) {
                    hunt->lastLockedCadenceMissSeq = sensors.cadenceSeq;
                    if (hunt->lockedCadenceMissWindows < INT_MAX) {
                        hunt->lockedCadenceMissWindows += 1;
                    }
                }
                const int scrubNeed = quantap_grid_hunt_allowance_scrub_units(candidate);
                lockedCadenceMeterOnly = huntOn(
                    graceOwnsLeave || holdLock != 0 || scrubNeed <= 0 ||
                    hunt->lockedCadenceMissWindows < scrubNeed);
            }
        } else {
            hunt->lockedCadenceMissWindows = 0;
            hunt->lastLockedCadenceMissSeq = 0;
        }
        if (holdLock == 0 && !sensors.lost && sensors.musicIO && !graceOwnsLeave && !lockedCadenceMeterOnly) {
            const double jumpHz = lockedHereMiss
                                      ? (lockedFileJumpHz > 0
                                             ? lockedFileJumpHz
                                             : quantap_grid_hunt_tap_native_file_hz(
                                                   sensors.measuredHz, candidate))
                                      : quantap_grid_hunt_tap_native_jump_hz(
                                            sensors.measuredHz,
                                            candidate,
                                            hunt->triedMask);
            if (jumpHz >= huntPCMMin()) {
                applyHuntStep(hunt, &d, candidate, adv.seenSeq);
                d.nextHz = jumpHz;
                d.why = quantapGridHuntWhyWrongHz;
                publishApply(hunt, d, sensors.nowNs);
                return d;
            }
            // Meter exhausted and grace doesn't own Leave: hard exit Step.
            if (lockedHereMiss && quantap_grid_hunt_measured_outside_lock_band(
                                      sensors.measuredHz, sensors.lost, candidate)) {
                applyHuntStep(hunt, &d, candidate, adv.seenSeq);
                d.why = quantapGridHuntWhyWrongHz;
                publishApply(hunt, d, sensors.nowNs);
                return d;
            }
        }
        resetCadenceTight(hunt);
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }
    hunt->lockedCadenceMissWindows = 0;
    hunt->lastLockedCadenceMissSeq = 0;

    // Hold true Music pause; mid-track silence is neither pause nor SRC.
    const int lockedHereEarly = alreadyLockedAtCandidate(hunt, candidate);
    const int delivering = quantap_grid_hunt_is_delivering(
        sensors.measuredHz, sensors.lost, sensors.silent);
    const int pauseHold = huntOn(
        lockedHereEarly && !sensors.musicIO && !delivering);
    if (pauseHold) {
        if (lockedHereEarly) {
            quantap_grid_hunt_apply_locked_pause_gate(hunt, sensors, candidate);
        } else {
            hunt->lockedPauseMissWindows = 0;
            hunt->lastLockedPauseMissSeq = 0;
        }
        hunt->sourceOffRunFrames = 0;
        hunt->sourceDwellFrames = 0;
        resetCadenceTight(hunt);
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }
    hunt->lockedPauseMissWindows = 0;
    hunt->lastLockedPauseMissSeq = 0;
    // Soft-ride Hold: keepWatch/softFeed/scrubSeekPending own Leave; prove soft Off dwells in LockedOff.
    const int softRideHold =
        lockedHereEarly && quantap_grid_hunt_soft_riding(hunt, sensors.softFeed);
    const int scrubSeekHold = lockedHereEarly && hunt->scrubWatch.load(std::memory_order_acquire) != 0 && hunt->scrubSeekPending.load(std::memory_order_acquire) != 0;
    if (softRideHold || scrubSeekHold) {
        hunt->sourceOffRunFrames = 0;
        hunt->sourceDwellFrames = 0;
        resetCadenceTight(hunt);
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        // mayPlay during soft-ride Hold is chrome only.
        if (softRideHold) {
            d.mayPlay = quantap_grid_hunt_may_play(
                candidate,
                sensors.measuredHz,
                sensors.lost,
                1,
                sensors.silent,
                sensors.absorb,
                sensors.depthFoldedBits);
        }
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }
    // PauseHold sticky-closes egress until Source->Sink reopens; scrub false-Off only clears while egressOpened.
    const int readyBefore = hunt->cadenceReady;
    QuantapGridHuntCadenceTightAdvance cadenceAdv =
        quantap_grid_hunt_advance_cadence_tight(
            hunt->cadenceTightWindows,
            hunt->lastCadenceTightSeq,
            sensors.cadenceSeq,
            sensors.measuredHz,
            sensors.lost,
            candidate);
    hunt->cadenceTightWindows = cadenceAdv.tightWindows;
    hunt->cadenceReady = cadenceAdv.ready;
    hunt->lastCadenceTightSeq = cadenceAdv.seenSeq;
    // Step-bound proveWindows starts after cadence tight; early BP credit survives.
    const int cadenceJustOpened = huntOn(!readyBefore && hunt->cadenceReady);
    if (cadenceJustOpened) {
        hunt->huntingOffGraceArmed = huntOn(!alreadyLockedAtCandidate(hunt, candidate));
        hunt->liveAfterCadenceFrames = 0;
        hunt->lastLiveAfterCadenceSeq = 0;
        hunt->parkLiveWindows = 0;
        hunt->parkLivePartialFrames = 0;
        hunt->parkFramesSinceClose = 0;
    }

    // Positive prove credit during cadence phase.
    const int bitsNow = quantap_grid_hunt_bit_perfect_bits(
        sensors.confirm16,
        sensors.confirm24,
        sensors.depthFoldedBits);
    const int bitPerfectNow = huntOn(bitsNow == 16 || bitsNow == 24);
    if (bitPerfectNow && sensors.cadenceSeq != hunt->lastEarlyProveSeq) {
        hunt->lastEarlyProveSeq = sensors.cadenceSeq;
        if (hunt->earlyProveWindows < INT_MAX) hunt->earlyProveWindows += 1;
    }

    // Credit clean cadence IOProcs toward pre-roll; Off/Step stay gated on cadenceReady.
    const int sawIoproc = huntOn(sensors.ioprocBudget > 0);
    const int ioprocClean = sawIoproc && sensors.ioprocBadCount == 0;
    const int frames = snappedIoprocFrames(
        sensors.ioprocFrames > 0 ? sensors.ioprocFrames : 0);
    if (ioprocClean && frames > 0 && (!hunt->cadenceReady || hunt->srcBlock)) {
        creditCleanGoodSamples(hunt, frames);
    }

    quantap_grid_ioproc_note(hunt, sensors, cadenceJustOpened);
    if (!hunt->cadenceReady) {
        d.why = quantap_grid_hunt_skip_why(
            sensors.measuredHz,
            sensors.silent,
            candidate,
            sensors.absorb,
            sensors.musicIO,
            huntOffGrid(sensors));
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }

    if (!sensors.musicIO) {
        d.why = quantapGridHuntWhyMusicIdle;
        d.action = quantapGridHuntActionWait;
        d.aliveWindows = hunt->aliveWindows;
        publishLast(hunt, d, sensors.nowNs);
        return d;
    }
    return huntVoteAfterCadence(
        hunt, sensors, d, candidate, sawIoproc, frames, bitsNow, cadenceJustOpened);
}
}
