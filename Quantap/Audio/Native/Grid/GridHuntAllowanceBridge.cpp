#include "GridHuntAllowanceBridge.h"
#include "AlbumBadgeHuntHintBridge.h"
#include "GridHuntInternal.hpp"
#include "KeepLeaveBridge.h"
#include "GridHuntProveTick.h"
#include "QuantapRTLog.h"

#include <atomic>
#include <cmath>

namespace {
struct LossyIntroState {
    std::atomic<int> allowed{0};
    std::atomic<int> active{0};
};
LossyIntroState gLossyIntro;
} // namespace

extern "C" {

int quantap_grid_hunt_allowance_scrub_units(double hz) {
    return quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
}

int quantap_grid_hunt_allowance_early_release_units(double hz) {
    return quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
}

void quantap_grid_hunt_prove_allowance(double hz, QuantapGridHuntProveAllowance* out) {
    if (out == nullptr) return;
    out->scrubUnits = quantap_grid_hunt_allowance_scrub_units(hz);
    out->earlyReleaseUnits = quantap_grid_hunt_allowance_early_release_units(hz);
    out->scrubFrames = quantap_grid_hunt_allowance_scrub_frames(hz);
}

void quantap_grid_hunt_arm_post_lock_restart_grace_seconds(QuantapGridHunt* hunt, double hz, double seconds) {
    if (hunt == nullptr) return;
    if (!(hz > 0.0)) {
        hunt->postLockRestartGraceFrames.store(0, std::memory_order_relaxed);
        gLossyIntro.active.store(0, std::memory_order_relaxed);
        return;
    }
    const long long baseline = static_cast<long long>(quantap_grid_hunt_allowance_scrub_frames(hz)) * 12;
    double clamped = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 0.0;
    if (clamped > 25.0) clamped = 25.0;
    const long long want = static_cast<long long>(std::llround(clamped * hz));
    const long long frames = want > baseline ? want : baseline;
    const int capped = frames > quantap::pcm::kInt32Max ? quantap::pcm::kInt32Max : static_cast<int>(frames);
    hunt->postLockRestartGraceFrames.store(capped > 0 ? capped : 0, std::memory_order_relaxed);
}

void quantap_grid_hunt_arm_post_lock_restart_grace(QuantapGridHunt* hunt, double hz) {
    quantap_grid_hunt_arm_post_lock_restart_grace_seconds(hunt, hz, 0.0);
}

void quantap_grid_hunt_allow_lossy_intro_set(int allow) {
    const int on = allow != 0 ? 1 : 0;
    gLossyIntro.allowed.store(on, std::memory_order_relaxed);
    if (on == 0) {
        gLossyIntro.active.store(0, std::memory_order_relaxed);
    }
}

int quantap_grid_hunt_allow_lossy_intro_get(void) {
    return gLossyIntro.allowed.load(std::memory_order_relaxed);
}

int quantap_grid_hunt_lossy_intro_active(void) {
    return gLossyIntro.active.load(std::memory_order_relaxed);
}

int quantap_grid_hunt_allowance_scrub_frames(double hz) {
    const long long pin = quantapTapIOProcFrames;
    const long long n = (long long)quantap_grid_hunt_allowance_scrub_units(hz) * pin;
    if (n > quantap::pcm::kInt32Max) return quantap::pcm::kInt32Max;
    if (n < pin) return (int)pin;
    return (int)n;
}

int quantap_grid_hunt_allowance_locked_off_exhausted(int offUnits, double hz) {
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    if (scrub <= 0) return 0;
    return ((offUnits >= scrub) ? 1 : 0);
}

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
    QuantapGridHuntAllowanceHold* out) {
    if (out == nullptr) return;
    const int softRideRideAtLock = quantap_grid_hunt_soft_ride_ride_at_lock(
        keepSoftRide, packAtLock, wrongDepthPoison, cadenceInBand, preferredDisagrees);
    const int graceHoldAtLock =
        softRideRideAtLock || (packAtLock && !playReady && !wrongDepthPoison);
    const int shapeHoldAtLock =
        packReady && !cadenceOutside && !thisClean && playReady;
    out->softRideRideAtLock = softRideRideAtLock;
    out->graceHoldAtLock = graceHoldAtLock;
    out->shapeHoldAtLock = shapeHoldAtLock;
    out->sinceHoldAtLock = graceHoldAtLock || shapeHoldAtLock;
}

int quantap_grid_hunt_allowance_may_credit_off(int graceHoldAtLock) {
    return ((graceHoldAtLock == 0) ? 1 : 0);
}

int quantap_grid_hunt_allowance_may_credit_since(int sinceHoldAtLock) {
    return ((sinceHoldAtLock == 0) ? 1 : 0);
}

int quantap_grid_hunt_allowance_may_clear_off_on_clean(
    int packReady,
    int cadenceOutside,
    int thisClean,
    int playReady) {
    return ((packReady && !cadenceOutside && thisClean && playReady) ? 1 : 0);
}

int quantap_grid_hunt_allowance_verdict(
    int offUnits,
    int sinceUnits,
    int scrubUnits,
    int cleanUnits,
    int cleanNeed,
    int cadenceOutside,
    int* leaveWasWall) {
    if (leaveWasWall != nullptr) *leaveWasWall = 0;
    if (quantap_grid_hunt_keep_may_release_prove(cleanUnits, cleanNeed, cadenceOutside) != 0) {
        return quantapKeepProveRelease;
    }
    if (scrubUnits <= 0) {
        return quantapKeepProveHold;
    }
    if (offUnits >= scrubUnits || sinceUnits >= scrubUnits) {
        if (leaveWasWall != nullptr) {
            *leaveWasWall = ((sinceUnits >= scrubUnits && offUnits < scrubUnits) ? 1 : 0);
        }
        return quantapKeepProveLeave;
    }
    return quantapKeepProveHold;
}

int quantap_grid_hunt_disruption_locked_class(
    int packAtLock,
    int cadenceOutside,
    int playReady,
    int preferredDisagrees,
    int catalogWrongRatePunch) {
    if (catalogWrongRatePunch != 0) {
        return 1;
    }
    if (packAtLock == 0) {
        return 1;
    }
    if (preferredDisagrees != 0) {
        return 1;
    }
    if (cadenceOutside != 0 && playReady != 0) {
        return 1;
    }
    return 0;
}

int quantap_grid_hunt_soft_ride_ride_at_lock(
    int keepSoftRide,
    int packAtLock,
    int wrongDepthPoison,
    int cadenceInBand,
    int preferredDisagrees) {
    if (keepSoftRide == 0 || packAtLock == 0 || wrongDepthPoison != 0) {
        return 0;
    }
    if (cadenceInBand == 0 || preferredDisagrees != 0) {
        return 0;
    }
    return 1;
}

int quantap_grid_hunt_keep_may_release_prove(int cleanUnits, int cleanNeed, int cadenceOutside) {
    if (cleanNeed <= 0 || cadenceOutside != 0) {
        return 0;
    }
    return ((cleanUnits >= cleanNeed) ? 1 : 0);
}

} // extern "C"

static void logLockedLeave(QuantapGridHunt* hunt, const char* why) {
    if (hunt == nullptr) return;
    const double hz = hunt->candidateHz;
    const int allow = quantap_grid_hunt_allowance_scrub_units(hz);
    quantap_grid_hunt_prove_log_leave(hunt, hz, why, unitsOf(hunt->sourceDwellFrames), allow);
}

// Cap each TAP callback credit to one pin quantum so an oversized scrub splice buffer cannot exhaust the allowance in one callback.
static int callbackCredit(int frames) {
    const int pin = pinFrames();
    if (frames <= 0) return 0;
    if (pin > 0 && frames > pin) return pin;
    return frames;
}

static int consumePostLockRestartGrace(QuantapGridHunt* hunt, int rawFrames) {
    const int grace = hunt->postLockRestartGraceFrames.load(std::memory_order_relaxed);
    if (grace <= 0) return 0;
    const int used = callbackCredit(rawFrames);
    const int remain = grace > used ? grace - used : 0;
    hunt->postLockRestartGraceFrames.store(remain, std::memory_order_relaxed);
    return 1;
}

int quantap_grid_ioproc_locked_off(
    QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors,
    int lockedHere, int sawIoproc, int snappedFrames, int depthFrames) {
    if (hunt == nullptr || !lockedHere) {
        if (hunt != nullptr) {
            hunt->sourceOffRunFrames = 0;
            hunt->sourceDwellFrames = 0;
            hunt->postLockRestartGraceFrames.store(0, std::memory_order_relaxed);
            gLossyIntro.active.store(0, std::memory_order_relaxed);
        }
        return 0;
    }
    if (!sawIoproc || snappedFrames <= 0) return 0;
    // Music rate change shows up only as CoreAudio SRC residue on TAP with energy.
    if (sensors.silent || !quantap_grid_hunt_tap_has_energy(sensors.tapPeak)) {
        hunt->sourceOffRunFrames = 0;
        hunt->sourceDwellFrames = 0;
        return 0;
    }
    // Ignore sparse clip/nonfinite mixdown lanes; only dense hard residual forces immediate leave.
    const int frames = sensors.ioprocFrames > 0 ? sensors.ioprocFrames : snappedFrames;
    const int denseHard = quantap_grid_hunt_is_dense_hard(
        sensors.hardResidual,
        sensors.ioprocBadCount,
        frames);
    const int sourceOff = sensors.ioprocBadCount > 0 && (!sensors.hardResidual || denseHard);
    const uint64_t io = sensors.ioprocSeq;
    if (io != 0 && hunt->lastSourceOffIoprocSeq + 1 != io) {
        hunt->sourceOffRunFrames = 0;
        hunt->sourceDwellFrames = 0;
        hunt->io.logScrubUnits = -1;
    }
    hunt->lastSourceOffIoprocSeq = sourceOff ? io : 0;
    if (!sourceOff) {
        quantap_grid_hunt_prove_locked_off_recover_clean(hunt, hunt->candidateHz);
        (void)consumePostLockRestartGrace(hunt, frames);
        gLossyIntro.active.store(0, std::memory_order_relaxed);
        return 0;
    }
    // Same-rate soft Off (incl. 24-bit scrub splice) stays on allowance path; dense hard or pack mismatch leaves.
    const int immediate = denseHard || !quantap_grid_hunt_pack_at_candidate(sensors.packHz, hunt->candidateHz);
    const int scrubDwell = !immediate;
    if (scrubDwell) {
        const int same16 = sensors.ioprocOffSame16 > 0;
        const int material = sensors.ioprocOffMaterial > 0;
        if (same16 && !material && hunt->sourceDwellFrames == 0) {
            hunt->sourceOffRunFrames = 0;
            if (!hunt->io.hold00) {
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                        "grid-hunt hold00 hz=%d low=00",
                                        quantap_round_hz(hunt->candidateHz));
                hunt->io.hold00 = 1;
            }
            return 0;
        }
        hunt->sourceOffRunFrames = 0;
        hunt->io.hold00 = 0;
        const int raw = sensors.ioprocFrames > 0 ? sensors.ioprocFrames : snappedFrames;
        if (consumePostLockRestartGrace(hunt, raw) != 0) {
            hunt->sourceDwellFrames = 0;
            gLossyIntro.active.store(gLossyIntro.allowed.load(std::memory_order_relaxed) != 0 ? 1 : 0, std::memory_order_relaxed);
            return 0;
        }
        gLossyIntro.active.store(0, std::memory_order_relaxed);
        if (!quantap_grid_hunt_prove_locked_off_scrub_credit(
                hunt, hunt->candidateHz, callbackCredit(raw))) {
            return 0;
        }
        hunt->sourceOffRunFrames = hunt->sourceDwellFrames;
        logLockedLeave(hunt, "allowance");
        return 1;
    }
    int add = snappedFrames;
    if (hunt->sourceOffRunFrames == 0 && sensors.ioprocFirstOff >= 0 && sensors.ioprocFirstOff < snappedFrames) {
        add = snappedFrames - sensors.ioprocFirstOff;
    }
    // Dense hard credits whole callback; same-rate scrub splice is capped.
    if (!denseHard) add = callbackCredit(add);
    addFrames(&hunt->sourceOffRunFrames, add);
    if (hunt->sourceOffRunFrames >= depthFrames) {
        const char* why = denseHard ? "hard" : "immediate";
        logLockedLeave(hunt, why);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt bounce hz=%d why=locked-%s hard=%d dense=%d offRun=%d/%d",
                                quantap_round_hz(hunt->candidateHz),
                                why,
                                sensors.hardResidual ? 1 : 0,
                                denseHard ? 1 : 0,
                                hunt->sourceOffRunFrames,
                                depthFrames);
        return 1;
    }
    return 0;
}

int roundedHz(double hz) {
    if (!std::isfinite(hz)) return 0;
    const long long n = std::llround(hz);
    if (n > quantap::pcm::kInt32Max) return quantap::pcm::kInt32Max;
    if (n < 0) return 0;
    return (int)n;
}

static const char* whyName(int why) {
    switch (why) {
    case quantapGridHuntWhySilent:
        return "silent";
    case quantapGridHuntWhyDark:
        return "dark";
    case quantapGridHuntWhyWrongHz:
        return "wrongHz";
    case quantapGridHuntWhyHogPark:
        return "hogPark";
    case quantapGridHuntWhyGridOff:
        return "gridOff";
    case quantapGridHuntWhyMusicIdle:
        return "musicIdle";
    default:
        return "none";
    }
}

static const char* actionName(int action) {
    switch (action) {
    case quantapGridHuntActionPlay:
        return "play";
    case quantapGridHuntActionStep:
        return "step";
    case quantapGridHuntActionHeld:
        return "held";
    case quantapGridHuntActionPark:
        return "park";
    case quantapGridHuntActionRehunt:
        return "rehunt";
    case quantapGridHuntActionWait:
        return "wait";
    default:
        return "none";
    }
}

namespace {

void logDecisionStep(const QuantapGridHuntDecision& d, const char* why) {
    const double playerPos = quantap_music_player_position();
    if (std::isfinite(playerPos) && playerPos >= 0.0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt step reject=%d Hz why=%s cad=%d parkTo=%dms alive=%d/%d pos=%.3f",
                                quantap_round_hz(d.candidateHz), why, quantap_round_hz(d.cadenceHz),
                                d.parkToMs, d.aliveWindows, d.stepWindowBudget, playerPos);
    } else {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt step reject=%d Hz why=%s cad=%d parkTo=%dms alive=%d/%d pos=-",
                                quantap_round_hz(d.candidateHz), why, quantap_round_hz(d.cadenceHz),
                                d.parkToMs, d.aliveWindows, d.stepWindowBudget);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt park-to %d Hz outcome=step why=%s elapsed=%dms alive=%d/%d armSeq=%llu",
                            quantap_round_hz(d.candidateHz),
                            why,
                            d.parkToMs,
                            d.aliveWindows,
                            d.stepWindowBudget,
                            (unsigned long long)d.armCadenceSeq);
    if (quantap_grid_hunt_album_badge_hint() != quantapAlbumBadgeHintNone) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentHunt,
            "album-badge step hint=%s reject=%d Hz next=%d Hz",
            quantap_grid_hunt_album_badge_hint_label(),
            quantap_round_hz(d.candidateHz),
            quantap_round_hz(d.nextHz));
    }
    if (d.shouldReject) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentHunt,
            "grid-hunt reject %d Hz why=%s cad=%d peak=%.4g mean=%.4f messy=%.2f hard=%d bad=%d/%d lost=%d silent=%d mod=%d absorb=%d parkTo=%dms",
            quantap_round_hz(d.candidateHz),
            why,
            quantap_round_hz(d.cadenceHz),
            (double)d.tapPeak,
            (double)d.meanBest,
            (double)d.messyRate,
            d.hardResidual,
            d.ioprocBadCount,
            d.ioprocFrames,
            d.lost,
            d.silent,
            d.modified24,
            d.absorb,
            d.parkToMs);
    }
}

void logDecisionSkipPlay(const QuantapGridHuntDecision& d, const char* why) {
    if (quantap_grid_hunt_rate_mask_bit(d.candidateHz) < 0) {
        return;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt skip-play %d Hz reason=%s cad=%d lost=%d silent=%d peak=%.4g c16=%d c24=%d mod=%d absorb=%d pack=%d tapNative=%d parkTo=%dms",
                            quantap_round_hz(d.candidateHz),
                            why,
                            quantap_round_hz(d.cadenceHz),
                            d.lost,
                            d.silent,
                            (double)d.tapPeak,
                            d.confirm16,
                            d.confirm24,
                            d.modified24,
                            d.absorb,
                            quantap_round_hz(d.packHz),
                            quantap_round_hz(d.tapHz),
                            d.parkToMs);
}

} // namespace

void logDecision(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs) {
    if (h == nullptr) return;
    if (!quantap_grid_hunt_should_log_decision(
            &h->loggedProbe,
            &d,
            nowNs,
            h->lastProbeLogNs)) {
        return;
    }
    quantap_grid_hunt_log_fingerprint(&h->loggedProbe, &d);
    h->lastProbeLogNs = nowNs == 0 ? 1 : nowNs;

    const char* why = whyName(d.why);
    quantap_rt_log_notef_at(
        quantapLogAmountDebug,
        quantapLogComponentHunt,
        "grid-hunt tick cand=%d cad=%d lost=%d silent=%d c16=%d c24=%d mod=%d absorb=%d pack=%d tapNative=%d musicIO=%d mayPlay=%d reject=%d alive=%d/%d parkTo=%dms cadReady=%d cadTight=%d stepSupp=%d slide=%d dedup=%d why=%s action=%s",
        quantap_round_hz(d.candidateHz),
        quantap_round_hz(d.cadenceHz),
        d.lost,
        d.silent,
        d.confirm16,
        d.confirm24,
        d.modified24,
        d.absorb,
        quantap_round_hz(d.packHz),
        quantap_round_hz(d.tapHz),
        d.musicIO,
        d.mayPlay,
        d.shouldReject,
        d.aliveWindows,
        d.stepWindowBudget,
        d.parkToMs,
        h->cadenceReady,
        h->cadenceTightWindows,
        d.stepSuppressed,
        h->lastSlidingOn,
        h->dedupedSameRateRepark,
        why,
        actionName(d.action));
    if (d.action == quantapGridHuntActionPlay && d.bits > 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt play %d Hz %d-bit c16=%d c24=%d parkTo=%dms alive=%d/%d",
                                quantap_round_hz(d.candidateHz),
                                d.bits,
                                d.confirm16,
                                d.confirm24,
                                d.parkToMs,
                                d.aliveWindows,
                                d.stepWindowBudget);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt park-to %d Hz outcome=play elapsed=%dms alive=%d/%d armSeq=%llu",
                                quantap_round_hz(d.candidateHz),
                                d.parkToMs,
                                d.aliveWindows,
                                d.stepWindowBudget,
                                (unsigned long long)d.armCadenceSeq);
    } else if (d.action == quantapGridHuntActionStep) {
        logDecisionStep(d, why);
    } else if (
        !d.mayPlay && (d.state == quantapGridHuntStateHunting || d.state == quantapGridHuntStateHeld) &&
        d.action != quantapGridHuntActionNone) {
        logDecisionSkipPlay(d, why);
    }
}
