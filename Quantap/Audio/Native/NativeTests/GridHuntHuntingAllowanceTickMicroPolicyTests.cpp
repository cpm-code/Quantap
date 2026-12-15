
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "TapGridBins.h"

#include <cstdint>
#include <utility>

namespace quantap::grid_hunt_test {

constexpr int kParkFeedPin = quantapTapIOProcFrames;

inline std::pair<uint64_t, QuantapGridHuntDecision> feedParkDirtyLiveWindows(
    QuantapGridHunt* hunt,
    double candidateHz,
    uint64_t startNs,
    uint64_t startSeq,
    int count,
    double measuredHz) {
    const double hz = measuredHz;
    uint64_t seq = startSeq;
    QuantapGridHuntDecision d{};
    if (count <= 0) {
        return {startSeq, d};
    }
    for (int w = 1; w <= count; ++w) {
        seq += 1;
        QuantapGridHuntSensors sensors{};
        sensors.measuredHz = hz;
        sensors.lost = 0;
        sensors.silent = 0;
        sensors.slidingOff = 1;
        sensors.slidingOn = 0;
        sensors.modified24 = 1;
        sensors.musicIO = 1;
        sensors.absorb = 1;
        sensors.packHz = candidateHz;
        sensors.packBits = 24;
        sensors.candidateBits = 24;
        sensors.tapHz = candidateHz;
        sensors.ioprocBudget = 32;
        sensors.ioprocBadCount = 1;
        sensors.ioprocFrames = kParkFeedPin;
        sensors.ioprocFirstOff = 0;
        sensors.tapPeak = 1.f;
        sensors.nowNs = startNs + (uint64_t)w * 10000000ull;
        sensors.cadenceSeq = seq;
        d = quantap_grid_hunt_on_window(hunt, sensors);
    }
    return {seq, d};
}

inline uint64_t burnHuntingOffGrace(
    QuantapGridHunt* hunt,
    double candidateHz,
    uint64_t startNs,
    uint64_t startSeq,
    double measuredHz) {
    // First-arm Off grace is lock-confirm depths of live frames, not huntWait alone.
    const int need =
        quantap_grid_hunt_lock_confirm_needed(candidateHz) *
        quantap_grid_depth_window_frames(candidateHz);
    const int pin = kParkFeedPin > 0 ? kParkFeedPin : 1;
    const int n = (need + pin - 1) / pin;
    const int feedCount = n > 0 ? n - 1 : 0;
    const auto out = feedParkDirtyLiveWindows(
        hunt, candidateHz, startNs, startSeq, feedCount, measuredHz);
    return out.first + 1;
}

inline void fillOffPin(QuantapGridHuntSensors& sensors) {
    sensors.ioprocBudget = 32;
    sensors.ioprocBadCount = 1;
    sensors.ioprocFrames = kParkFeedPin;
    sensors.ioprocFirstOff = 0;
    sensors.slidingOff = 1;
    sensors.slidingOn = 0;
    sensors.tapPeak = 1.f;
}

} // namespace quantap::grid_hunt_test

#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntAllowanceDoor.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "GridHuntProveTick.h"

#include <atomic>
#include <cmath>

namespace {

using namespace quantap::grid_hunt_test;

void testHuntingIOProcOffStepsOnFirstOff() {
    resetHarness();
    const double rates[] = {kPCMRate44100, kPCMRate96000};
    for (double hz : rates) {
        GridHuntScope hunt;
        if (!hunt) {
            return;
        }
        const uint64_t startNs = 12000000000ull;
        armHunting(hunt, hz, startNs);
        uint64_t seq = armHuntSettled(hunt, hz, startNs, 1, hz);
        uint64_t now = startNs;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
        const auto stepped = feedOffUntilStep(hunt, hz, seq, now, 24);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.shouldReject, 1);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.apply, 1);
    }
}

// Brief Music IO=0 right after lock is not a pause; long run or post-IO run closes.

void testLockedPauseGateGraceAfterLock() {
    constexpr double kLock = 96000.0;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    const int pauseNeed = quantap_grid_hunt_locked_pause_close_windows();
    QUANTAP_NATIVE_EXPECT(pauseNeed > 0);
    QuantapGridHuntSensors paused{};
    uint64_t seq = 1;
    const auto missRun = [&](int windows) {
        int closed = 0;
        for (int i = 0; i < windows; ++i) {
            paused.cadenceSeq = seq++;
            closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, paused, kLock);
        }
        return closed;
    };
    hunt->lockedPauseMusicSeen = 1;
    quantap_grid_hunt_set_proven_rate(hunt, kLock); // the lock re-arms the grace
    QUANTAP_NATIVE_EXPECT_EQ(hunt->lockedPauseMusicSeen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(missRun(pauseNeed - 1), 0); // brief gap does not close
    QUANTAP_NATIVE_EXPECT_EQ(missRun(1), 1);             // bounded: sustained pause at lock closes
    hunt->lockedPauseMissWindows = 0;
    QuantapGridHuntSensors playing{};
    playing.musicIO = 1;
    playing.measuredHz = kLock;
    playing.cadenceSeq = seq++;
    (void)quantap_grid_hunt_on_window(hunt, playing);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->lockedPauseMusicSeen, 1);
    hunt->lockedPauseMissWindows = 0;
    paused.silent = 1;
    QUANTAP_NATIVE_EXPECT_EQ(missRun(pauseNeed - 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(missRun(1), 1);
    storeAudioHuntUnproven(0);
    storeAudioHuntEgressOpened(0);
    storeAudioLockedHz(0);
    quantap_grid_hunt_destroy(hunt);
}

void testLockedCadenceHoldIsNotAPause() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_cadence_holds_dac(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_cadence_holds_dac(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_cadence_holds_dac(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_cadence_holds_dac(0, 1, 1), 0);
    constexpr double kLock = kPCMRate44100;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    const int pauseNeed = quantap_grid_hunt_locked_pause_close_windows();
    hunt->lockedPauseMusicSeen = 1;
    hunt->cadenceReady = 1;
    storeAudioHuntEgressOpened(1);
    QuantapGridHuntSensors dark{};
    dark.measuredHz = 0;
    dark.silent = 0;
    dark.musicIO = 0;
    uint64_t seq = 1;
    int closed = 0;
    for (int i = 0; i < pauseNeed * 2; ++i) {
        dark.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, dark, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(gAudioHuntEgressOpened.load(std::memory_order_relaxed), 1);
    hunt->cadenceReady = 0;
    closed = 0;
    for (int i = 0; i < pauseNeed; ++i) {
        dark.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, dark, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 1);
    hunt->lockedPauseMissWindows = 0;
    hunt->cadenceReady = 0;
    QuantapGridHuntSensors left = dark;
    left.measuredHz = kPCMRate48000;
    closed = 0;
    for (int i = 0; i < pauseNeed; ++i) {
        left.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, left, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 0);
    hunt->cadenceReady = 0;
    QuantapGridHuntSensors paused = dark;
    paused.silent = 1;
    closed = 0;
    for (int i = 0; i < pauseNeed; ++i) {
        paused.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, paused, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 1);
    storeAudioHuntUnproven(0);
    storeAudioHuntEgressOpened(0);
    storeAudioLockedHz(0);
    quantap_grid_hunt_destroy(hunt);
}

void testHoverDeliveringDoesNotClosePauseGate() {
    constexpr double kLock = kPCMRate44100;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    const int pauseNeed = quantap_grid_hunt_locked_pause_close_windows();
    hunt->lockedPauseMusicSeen = 1;
    storeAudioHuntEgressOpened(1);
    QuantapGridHuntSensors hover{};
    hover.measuredHz = kLock;
    hover.silent = 0;
    hover.lost = 0;
    hover.musicIO = 0;
    uint64_t seq = 1;
    int closed = 0;
    for (int i = 0; i < pauseNeed * 2; ++i) {
        hover.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, hover, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(gAudioHuntEgressOpened.load(std::memory_order_relaxed), 1);
    QuantapGridHuntSensors paused = hover;
    paused.measuredHz = 0;
    paused.silent = 1;
    closed = 0;
    for (int i = 0; i < pauseNeed; ++i) {
        paused.cadenceSeq = seq++;
        closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, paused, kLock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(closed, 1);
    storeAudioHuntUnproven(0);
    storeAudioHuntEgressOpened(0);
    storeAudioLockedHz(0);
    quantap_grid_hunt_destroy(hunt);
}

void testLockedPauseGateIgnoresBriefSilentGapsAcrossRates() {
    const double rates[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    for (double rate : rates) {
        QuantapGridHunt* hunt = quantap_grid_hunt_create();
        const int pauseNeed = quantap_grid_hunt_locked_pause_close_windows();
        const double winSec = quantap_grid_hunt_cadence_window_seconds(rate);
        QUANTAP_NATIVE_EXPECT(winSec > 0.0);
        const double closeSec = static_cast<double>(pauseNeed) * winSec;
        QUANTAP_NATIVE_EXPECT(closeSec >= 0.75 && closeSec < 1.0);
        const int halfSecWindows = std::max(1, static_cast<int>(std::floor(0.5 / winSec)));
        QUANTAP_NATIVE_EXPECT(halfSecWindows < pauseNeed);

        hunt->lockedPauseMusicSeen = 1;
        storeAudioHuntEgressOpened(1);
        QuantapGridHuntSensors gap{};
        gap.measuredHz = rate;
        gap.silent = 1;
        gap.musicIO = 0;
        QuantapGridHuntSensors live{};
        live.measuredHz = rate;
        live.silent = 0;
        live.musicIO = 1;

        uint64_t seq = 1;
        for (int rep = 0; rep < 5; ++rep) {
            for (int w = 0; w < halfSecWindows; ++w) {
                gap.cadenceSeq = seq++;
                QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_locked_pause_gate(hunt, gap, rate), 0);
            }
            live.cadenceSeq = seq++;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_locked_pause_gate(hunt, live, rate), 0);
            QUANTAP_NATIVE_EXPECT_EQ(gAudioHuntEgressOpened.load(std::memory_order_relaxed), 1);
        }

        int closed = 0;
        for (int w = 0; w < pauseNeed; ++w) {
            gap.cadenceSeq = seq++;
            closed |= quantap_grid_hunt_apply_locked_pause_gate(hunt, gap, rate);
        }
        QUANTAP_NATIVE_EXPECT_EQ(closed, 1);
        storeAudioHuntUnproven(0);
        storeAudioHuntEgressOpened(0);
        storeAudioLockedHz(0);
        quantap_grid_hunt_destroy(hunt);
    }
}

} // namespace

int runGridHuntHuntingAllowanceTickMicroPolicyTestsMore();

QUANTAP_NATIVE_BELT(GridHuntHuntingAllowanceTickMicroPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testHuntingIOProcOffStepsOnFirstOff();
    testLockedPauseGateGraceAfterLock();
    testLockedCadenceHoldIsNotAPause();
    testHoverDeliveringDoesNotClosePauseGate();
    testLockedPauseGateIgnoresBriefSilentGapsAcrossRates();
    if (runGridHuntHuntingAllowanceTickMicroPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace quantap::grid_hunt_test;

int expectNear(double actual, double expected) {
    return std::fabs(actual - expected) <= 0.5 ? 0 : 1;
}

void testDyadicCheckWithoutConfirmStepsAfterGridWindows() {
    resetHarness();
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 177000000000ull;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, startNs, 0, 24);
    uint64_t seq = armHuntSettled(hunt, hz, startNs, 1, hz);
    uint64_t now = startNs;
    const auto d = feedOffUntilStep(hunt, hz, seq, now, 24);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.mayPlay, 0);
    if (expectNear(d.nextHz, 176400.0) != 0) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "nextHz ~176400");
    }
}

void testScrubUnitsMatchesDial() {
    const int u = quantap_grid_hunt_allowance_scrub_units(kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(u > 0);
}

void testFlutterGraceHoldsOffCredit() {
    QuantapGridHuntAllowanceHold holds{};
    quantap_grid_hunt_allowance_compute_holds(
        0, 1, 0, 0, 0, 0, 0, 1, 0, &holds);
    QUANTAP_NATIVE_EXPECT_EQ(holds.graceHoldAtLock, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allowance_may_credit_off(holds.graceHoldAtLock), 0);
}

void testVerdictReleaseBeforeLeaveWall() {
    const int scrub = quantap_grid_hunt_allowance_scrub_units(kPCMRate44100);
    int wall = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_allowance_verdict(0, 0, scrub, scrub, scrub, 0, &wall),
        quantapKeepProveRelease);
}

void testVerdictLeaveOnAllowanceExhausted() {
    const int scrub = quantap_grid_hunt_allowance_scrub_units(kPCMRate44100);
    int wall = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allowance_verdict(scrub, 0, scrub, 0, scrub, 1, &wall), quantapKeepProveLeave);
    QUANTAP_NATIVE_EXPECT_EQ(wall, 0);
}

void testRecoveryClearsOffCreditPath() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_allowance_may_clear_off_on_clean(1, 0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_allowance_may_clear_off_on_clean(1, 1, 1, 1), 0);
}

void testScrubFramesMatchesUnitsTimesPin() {
    const double hz = kPCMRate44100;
    const int units = quantap_grid_hunt_allowance_scrub_units(hz);
    const int frames = quantap_grid_hunt_allowance_scrub_frames(hz);
    QUANTAP_NATIVE_EXPECT_EQ(frames, units * quantapTapIOProcFrames);
    QUANTAP_NATIVE_EXPECT_EQ(frames, quantap_grid_ioproc_scrub_frames(hz));
}

void testLockedOffExhaustedMatchesScrubUnits() {
    const int scrub = quantap_grid_hunt_allowance_scrub_units(kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allowance_locked_off_exhausted(scrub - 1, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allowance_locked_off_exhausted(scrub, kPCMRate44100), 1);
}

void testEarlyReleaseUnitsAtMostScrub() {
    const double hz = 96000.0;
    const int early = quantap_grid_hunt_allowance_early_release_units(hz);
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    QUANTAP_NATIVE_EXPECT(early <= scrub);
}

void testProveAllowanceSingleReadMatchesScalars() {
    constexpr double hz = kPCMRate44100;
    QuantapGridHuntProveAllowance dial{};
    quantap_grid_hunt_prove_allowance(hz, &dial);
    QUANTAP_NATIVE_EXPECT_EQ(dial.scrubUnits, quantap_grid_hunt_allowance_scrub_units(hz));
    QUANTAP_NATIVE_EXPECT_EQ(
        dial.earlyReleaseUnits, quantap_grid_hunt_allowance_early_release_units(hz));
    QUANTAP_NATIVE_EXPECT_EQ(dial.scrubFrames, quantap_grid_hunt_allowance_scrub_frames(hz));
    QUANTAP_NATIVE_EXPECT(dial.earlyReleaseUnits <= dial.scrubUnits);
}

void testLockedDisruptionClass() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(1, 0, 1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(0, 0, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(1, 1, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(1, 0, 1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(1, 0, 1, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_disruption_locked_class(1, 1, 0, 0, 0), 0);
}

void testSoftRideRideAtLock() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_soft_ride_ride_at_lock(1, 1, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_soft_ride_ride_at_lock(1, 1, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_soft_ride_ride_at_lock(1, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_soft_ride_ride_at_lock(0, 1, 0, 1, 0), 0);
}

void testKeepMayReleaseProve() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_may_release_prove(2, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_may_release_prove(2, 2, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_may_release_prove(1, 2, 0), 0);
}

void testKeepNoteHoldWhenNotWatching() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const int code = quantap_grid_hunt_keep_note(
        hunt, 2048, 24, kPCMRate44100, kPCMRate44100, 0, 0, 1, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
}

void testProveKeepTickArmedReturnsHoldOrRelease() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, kPCMRate44100, 16);
    const int code = quantap_grid_hunt_prove_keep_tick(
        hunt, 2048, 16, kPCMRate44100, kPCMRate44100, 0, 0, 1, 1, 1);
    QUANTAP_NATIVE_EXPECT(code != quantapKeepProveLeave);
    QUANTAP_NATIVE_EXPECT(code != quantapKeepProveDrop);
}

void testScrubNoteHoldWhenSeekNotPending() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_scrub_arm(hunt, kPCMRate44100, 16);
    quantap_grid_hunt_scrub_settle(hunt);
    const int code = quantap_grid_hunt_scrub_note(
        hunt, kPCMRate48000, 0);
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
}

void testProveScrubTickDropOnWrongRatePunch() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_scrub_arm(hunt, kPCMRate44100, 16);
    const int code = quantap_grid_hunt_prove_scrub_tick(hunt, kPCMRate48000, 0);
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveDrop);
}

void testProveLockedOffScrubCreditExhaustsAtAllowance() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    constexpr double hz = kPCMRate44100;
    hunt->candidateHz = hz;
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    const int pin = pinFrames();
    int exhausted = 0;
    for (int i = 0; i < scrub + 4 && !exhausted; i++) {
        exhausted = quantap_grid_hunt_prove_locked_off_scrub_credit(hunt, hz, pin);
    }
    QUANTAP_NATIVE_EXPECT_EQ(exhausted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(unitsOf(hunt->sourceDwellFrames), scrub);
}

void testProveLockedOffRecoverCleanResetsDwell() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    constexpr double hz = kPCMRate44100;
    hunt->candidateHz = hz;
    hunt->sourceDwellFrames = pinFrames();
    hunt->ioHold00 = 0;
    quantap_grid_hunt_prove_locked_off_recover_clean(hunt, hz);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceDwellFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->ioLogScrubUnits, -1);
}

void testProveDecideApplyReleaseOnce() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    QuantapKeepProveApply apply{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_prove_decide_apply(hunt, quantapKeepProveRelease, &apply), 1);
    QUANTAP_NATIVE_EXPECT_EQ(apply.kind, quantapKeepProveApplyRelease);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_prove_decide_apply(hunt, quantapKeepProveRelease, &apply), 0);
}

void testProveDecideApplySoftRideLeaveHoldSkipsArm() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm_command(hunt, kPCMRate44100, 16, 1, 0.0, 0, 0);
    hunt->keepLastLeaveWasWall = 1;
    QuantapKeepProveApply apply{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_prove_decide_apply(hunt, quantapKeepProveLeave, &apply), 0);
}

} // namespace

int runGridHuntHuntingAllowanceTickMicroPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testDyadicCheckWithoutConfirmStepsAfterGridWindows();
    testScrubUnitsMatchesDial();
    testFlutterGraceHoldsOffCredit();
    testVerdictReleaseBeforeLeaveWall();
    testVerdictLeaveOnAllowanceExhausted();
    testRecoveryClearsOffCreditPath();
    testScrubFramesMatchesUnitsTimesPin();
    testLockedOffExhaustedMatchesScrubUnits();
    testEarlyReleaseUnitsAtMostScrub();
    testProveAllowanceSingleReadMatchesScalars();
    testLockedDisruptionClass();
    testSoftRideRideAtLock();
    testKeepMayReleaseProve();
    testKeepNoteHoldWhenNotWatching();
    testProveKeepTickArmedReturnsHoldOrRelease();
    testScrubNoteHoldWhenSeekNotPending();
    testProveScrubTickDropOnWrongRatePunch();
    testProveLockedOffScrubCreditExhaustsAtAllowance();
    testProveLockedOffRecoverCleanResetsDwell();
    testProveDecideApplyReleaseOnce();
    testProveDecideApplySoftRideLeaveHoldSkipsArm();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runGridHuntHuntingAllowanceTickMicroPolicyTestsMore() { return more_section::runGridHuntHuntingAllowanceTickMicroPolicyTestsMore(); }
