#include "GridHuntProveTick.h"
#include "GridHuntAllowanceDoor.h"
#include "GridHuntInternal.hpp"
#include "KeepLeaveDoor.h"

void quantap_grid_hunt_prove_log_leave(
    QuantapGridHunt* hunt,
    double candidateHz,
    const char* why,
    int offUnits,
    int allowUnits) {
    if (hunt == nullptr) return;
    const double next = quantap_grid_hunt_next_candidate(candidateHz, hunt->triedMask);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt leave hz=%d why=%s off=%d/%d next=%d",
                            quantap_round_hz(candidateHz), why, offUnits, allowUnits, quantap_round_hz(next));
}

static void logKeepLeave(
    QuantapGridHunt* hunt, const char* why, int offUnits, int allow, int leaveWasWall) {
    hunt->keepLastLeaveWasWall = leaveWasWall;
    const double hz = (double)hunt->keepHzRounded.load(std::memory_order_relaxed);
    quantap_grid_hunt_prove_log_leave(hunt, hz, why, offUnits, allow);
}

void quantap_grid_hunt_prove_log_scrub(double candidateHz, int offUnits, int allowUnits) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt scrub hz=%d off=%d/%d", quantap_round_hz(candidateHz),
                            offUnits, allowUnits);
}

void quantap_grid_hunt_prove_log_scrub_clean(double candidateHz) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt scrub-clean hz=%d", quantap_round_hz(candidateHz));
}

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
    int gridMayAbsorb) {
    if (hunt == nullptr) return quantapKeepProveHold;
    const double hz = (double)hunt->keepHzRounded.load(std::memory_order_relaxed);
    const int wantBits = hunt->keepWantBits.load(std::memory_order_relaxed);
    const int cadenceOutside = quantap_grid_hunt_measured_outside_lock_band(
        measuredHz, lost ? 1 : 0, hz);
    if (quantap_grid_hunt_locked_rate_punch(measuredHz, hz, hardResidual)) {
        if (!hunt->keepLoggedLeave) {
            hunt->keepLoggedLeave = 1;
            logKeepLeave(
                hunt, "wrong-rate", unitsOf(hunt->keepOffFrames),
                quantap_grid_hunt_allowance_scrub_units(hz), 0);
        }
        return quantapKeepProveDrop;
    }
    const int packAtLock = quantap_grid_hunt_pack_at_candidate(packHz, hz);
    const int foldedBits = huntGridBits(packBits);
    const int wrongDepthPoison =
        foldedBits > 0 && foldedBits != wantBits && foldedBits < wantBits;
    const int packReady =
        packAtLock && foldedBits > 0 && foldedBits == wantBits;
    const int playReady = huntOn(slidingOn) && huntOn(gridMayAbsorb);
    const int cadenceInBand =
        huntMeasuredCadenceLive(measuredHz) != 0 && !cadenceOutside;
    const int preferredDisagrees =
        hunt->keepHasPreferred != 0 &&
        huntOn(quantap_hal_rate_matches(
                   (double)hunt->keepPreferredHzRounded, hz) == 0);
    QuantapGridHuntAllowanceHold allowanceHold{};
    quantap_grid_hunt_allowance_compute_holds(
        hunt->keepSoftRide,
        packAtLock,
        wrongDepthPoison,
        cadenceInBand,
        preferredDisagrees,
        playReady,
        packReady,
        cadenceOutside,
        thisClean,
        &allowanceHold);
    if (frames > 0) {
        if (quantap_grid_hunt_allowance_may_credit_since(allowanceHold.sinceHoldAtLock) != 0) {
            addFrames(&hunt->keepSinceFrames, frames);
        }
        if (packReady && !cadenceOutside) {
            if (quantap_grid_hunt_allowance_may_clear_off_on_clean(
                    packReady, cadenceOutside, thisClean, playReady) != 0) {
                addFrames(&hunt->keepCleanFrames, frames);
                hunt->keepOffFrames = 0;
            }
        } else {
            hunt->keepCleanFrames = 0;
            if (quantap_grid_hunt_allowance_may_credit_off(allowanceHold.graceHoldAtLock) != 0) {
                addFrames(&hunt->keepOffFrames, frames);
            }
        }
    }
    QuantapGridHuntProveAllowance proveDial{};
    quantap_grid_hunt_prove_allowance(hz, &proveDial);
    const int cleanNeed = proveDial.earlyReleaseUnits;
    const int scrub = proveDial.scrubUnits;
    const int cleanU = unitsOf(hunt->keepCleanFrames);
    const int offU = unitsOf(hunt->keepOffFrames);
    const int sinceU = unitsOf(hunt->keepSinceFrames);
    int leaveWasWall = 0;
    const int allowanceVerdict = quantap_grid_hunt_allowance_verdict(
        offU, sinceU, scrub, cleanU, cleanNeed, cadenceOutside, &leaveWasWall);
    if (allowanceVerdict == quantapKeepProveRelease) {
        hunt->keepSinceFrames = 0;
        return quantapKeepProveRelease;
    }
    if (allowanceVerdict == quantapKeepProveLeave) {
        if (!hunt->keepLoggedLeave) {
            hunt->keepLoggedLeave = 1;
            logKeepLeave(
                hunt,
                leaveWasWall ? "keep-wall" : "keep-unproven",
                leaveWasWall ? sinceU : offU,
                scrub,
                leaveWasWall);
        }
        return quantapKeepProveLeave;
    }
    return quantapKeepProveHold;
}

int quantap_grid_hunt_prove_scrub_tick(
    QuantapGridHunt* hunt, double measuredHz, int hardResidual) {
    if (hunt == nullptr) return quantapKeepProveHold;
    const double hz = (double)hunt->scrubHzRounded.load(std::memory_order_relaxed);
    if (!quantap_grid_hunt_locked_rate_punch(measuredHz, hz, hardResidual)) {
        return quantapKeepProveHold;
    }
    if (!hunt->scrubLoggedLeave) {
        hunt->scrubLoggedLeave = 1;
        quantap_grid_hunt_prove_log_leave(
            hunt, hz, "wrong-rate", 0, quantap_grid_hunt_allowance_scrub_units(hz));
    }
    return quantapKeepProveDrop;
}

void quantap_grid_hunt_prove_locked_off_recover_clean(
    QuantapGridHunt* hunt, double candidateHz) {
    if (hunt == nullptr) return;
    if (hunt->sourceDwellFrames > 0 || hunt->ioHold00) {
        quantap_grid_hunt_prove_log_scrub_clean(candidateHz);
    }
    hunt->sourceOffRunFrames = 0;
    hunt->sourceDwellFrames = 0;
    hunt->ioHold00 = 0;
    hunt->ioLogScrubUnits = -1;
    hunt->postLockRestartGraceFrames.store(0, std::memory_order_relaxed);
}

int quantap_grid_hunt_prove_locked_off_scrub_credit(
    QuantapGridHunt* hunt, double candidateHz, int frames) {
    if (hunt == nullptr || frames <= 0) return 0;
    addFrames(&hunt->sourceDwellFrames, frames);
    QuantapGridHuntProveAllowance proveDial{};
    quantap_grid_hunt_prove_allowance(candidateHz, &proveDial);
    const int allow = proveDial.scrubUnits;
    const int u = unitsOf(hunt->sourceDwellFrames);
    if (u != hunt->ioLogScrubUnits) {
        hunt->ioLogScrubUnits = u;
        quantap_grid_hunt_prove_log_scrub(candidateHz, u, allow);
        logIoproc(hunt, 1, proveDial.earlyReleaseUnits, allow, "locked");
    }
    return quantap_grid_hunt_allowance_locked_off_exhausted(u, candidateHz) ? 1 : 0;
}

int quantap_grid_hunt_prove_decide_apply(
    QuantapGridHunt* hunt, int proveCode, QuantapKeepProveApply* outApply) {
    if (hunt == nullptr || outApply == nullptr || proveCode == quantapKeepProveHold) {
        return 0;
    }
    if (proveCode == quantapKeepProveRelease) {
        if (hunt->keepProvePostedRelease) return 0;
        hunt->keepProvePostedRelease = 1;
        outApply->kind = quantapKeepProveApplyRelease;
        return 1;
    }
    const int verdict = proveCode == quantapKeepProveDrop ? quantapKeepProveVerdictDrop
                                                          : quantapKeepProveVerdictLeave;
    if (hunt->keepProvePostedLeave) return 0;
    hunt->keepProvePostedLeave = 1;
    QuantapKeepProveLeaveTickPlan plan{};
    const double preferred =
        hunt->keepHasPreferred != 0 ? (double)hunt->keepPreferredHzRounded : 0.0;
    quantap_keep_prove_plan_leave_tick(
        (int32_t)verdict,
        hunt->keepSoftRide,
        hunt->keepModifiedAtArm,
        hunt->keepLastLeaveWasWall,
        (double)hunt->keepHzRounded.load(std::memory_order_relaxed),
        preferred,
        hunt->keepHasPreferred,
        &plan);
    if (plan.action == quantapKeepProveLeaveTickHold) {
        return 0;
    }
    outApply->kind = quantapKeepProveApplyArmHardLeave;
    outApply->logWhy = plan.logWhy;
    outApply->dirtyCold = plan.dirtyCold;
    outApply->hasPreselectedHz = plan.hasPreselectedHz;
    outApply->preselectedHz = plan.preselectedHz;
    return 1;
}
