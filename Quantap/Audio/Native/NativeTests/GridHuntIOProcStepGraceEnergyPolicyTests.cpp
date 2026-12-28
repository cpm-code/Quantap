#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntAllowanceBridge.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "LiveMeterPresentationBridge.h"
#include "StagePathPresentationBridge.h"

#include <cstring>

namespace {
using namespace quantap::grid_hunt_test;

QuantapGridHuntSensors offListen(double candHz, double measuredHz, uint64_t seq, uint64_t now, float peak) {
    QuantapGridHuntSensors s = baseSensors(candHz, seq, now);
    s.measuredHz = measuredHz;
    s.slidingOn = 0;
    s.slidingOff = 1;
    s.ioprocBadCount = 1;
    s.ioprocFirstOff = 0;
    s.depthFoldedBits = 0;
    s.confirm16 = 0;
    s.confirm24 = 0;
    s.tapPeak = peak;
    return s;
}

QuantapGridHuntDecision feedOff(
    QuantapGridHunt* hunt,
    double candHz,
    double measuredHz,
    uint64_t& seq,
    uint64_t& now,
    float peak) {
    seq += 1;
    now += (uint64_t)((double)kPin / candHz * 1e9);
    return quantap_grid_hunt_on_window(hunt, offListen(candHz, measuredHz, seq, now, peak));
}

void testHuntWaitHoldsOffGridEnergyUntilWaitIOProcs() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double cad = 44116.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 90000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    const int wait = huntWait(hz);
    QUANTAP_NATIVE_EXPECT_EQ(wait, 2);
    // Setup Wait is 2 IOProcs: the first must not Step.
    const auto d = feedOff(hunt, hz, cad, seq, now, 1.f);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
}

void testNoTapEnergyDoesNotGridOffStep() {
    resetHarness();
    const double hz = kPCMRate44100;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 91000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    const int cap = huntWait(hz) + 8;
    const float silence = quantap_live_meter_silence();
    QuantapGridHuntDecision d{};
    for (int n = 0; n < cap; ++n) {
        d = feedOff(hunt, hz, hz, seq, now, silence);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
}

void testSilenceDoesNotAccumulateWait() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double cad = 44116.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 91100000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    const int wait = huntWait(hz);
    const float silence = quantap_live_meter_silence();
    for (int n = 0; n < wait + 4; ++n) {
        const auto quiet = feedOff(hunt, hz, cad, seq, now, silence);
        QUANTAP_NATIVE_EXPECT(quiet.action != quantapGridHuntActionStep);
    }
    // Wait starts only once TAP has energy; one energy IOProc is not enough.
    const auto d = feedOff(hunt, hz, cad, seq, now, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
}

void testOffGridEnergyWalksAfterHuntWait() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double cad = 44116.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 92000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    const int wait = huntWait(hz);
    QUANTAP_NATIVE_EXPECT_EQ(wait, 2);
    QuantapGridHuntDecision d{};
    int steppedAt = 0;
    for (int n = 1; n <= wait + 2; ++n) {
        d = feedOff(hunt, hz, cad, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            steppedAt = n;
            break;
        }
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    }
    QUANTAP_NATIVE_EXPECT_EQ(steppedAt, wait);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(d.nextHz), 48000);
}

void testHuntingSilenceResetsWaitCount() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double cad = 44116.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 92100000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    const int wait = huntWait(hz);
    QUANTAP_NATIVE_EXPECT_EQ(wait, 2);
    auto d = feedOff(hunt, hz, cad, seq, now, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    d = feedOff(hunt, hz, cad, seq, now, 0.f);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    // After a silent dip the next energy IOProc starts Wait fresh; it must not Step.
    d = feedOff(hunt, hz, cad, seq, now, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    d = feedOff(hunt, hz, cad, seq, now, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
}

void testLockedSilentBurstStaysBitPerfectAndDoesNotStep() {
    resetHarness();
    const double hz = kPCMRate44100;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 93000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    auto locked = feedWindow(hunt, hz, seq, now, false, (cleanNeed(hz) + 1) * kPin, 16);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    const int cap = huntWait(hz) + 8;
    for (int n = 0; n < cap; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.f);
        // Mid-track silence is not Music SRC; stay locked.
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    // UI: locked + silent keeps the bit-perfect word (unlocked silent stays silent).
    QuantapTapHopChromeFacts lockedSilent{};
    lockedSilent.musicPlaying = 1;
    lockedSilent.silent = 1;
    lockedSilent.tapHasGridLock = 1;
    lockedSilent.slidingOn = 1;
    QuantapTapHopChromePresentation out{};
    quantap_tap_hop_chrome_presentation(&lockedSilent, "bit-perfect", &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "bit-perfect") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.showsBitPerfect, 1);
    QuantapTapHopChromeFacts huntingSilent{};
    huntingSilent.musicPlaying = 1;
    huntingSilent.huntActive = 1;
    huntingSilent.silent = 1;
    quantap_tap_hop_chrome_presentation(&huntingSilent, "bit-perfect", &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "silent") == 0);
}

void testLockedSrcResidueWithEnergyStillWalks() {
    resetHarness();
    const double hz = kPCMRate44100;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 94000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    auto locked = feedWindow(hunt, hz, seq, now, false, (cleanNeed(hz) + 1) * kPin, 16);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    seq = settleEmptyCadence(hunt, hz, now, seq + 1);
    const int cap = 64;
    QuantapGridHuntDecision d{};
    int stepped = 0;
    for (int n = 0; n < cap; ++n) {
        d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            stepped = 1;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(stepped, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
}

void testNoGapWaitDefaultsDoubleHuntWait() {
    resetHarness();
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate44100), 2);
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate48000), 2);
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate88200), 4);
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate96000), 4);
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate176400), 8);
    QUANTAP_NATIVE_EXPECT_EQ(huntWait(kPCMRate192000), 8);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate44100), 4);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate48000), 4);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate88200), 8);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate96000), 8);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate176400), 16);
    QUANTAP_NATIVE_EXPECT_EQ(noGapWait(kPCMRate192000), 16);
}

void testContinuousEnergyWalksAfterNoGapWait() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double cad = 44116.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 92200000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = 0;
    uint64_t now = startNs;
    openCadencePark(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    const int wait = huntWait(hz);
    const int noGap = noGapWait(hz);
    QUANTAP_NATIVE_EXPECT_EQ(wait, 2);
    QUANTAP_NATIVE_EXPECT_EQ(noGap, 4);
    QuantapGridHuntDecision d{};
    int steppedAt = 0;
    for (int n = 1; n <= noGap + 2; ++n) {
        d = feedOff(hunt, hz, cad, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            steppedAt = n;
            break;
        }
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        if (n == wait) {
            QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(steppedAt, noGap);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(d.nextHz), 48000);
}

void testTapEnergyPredicateMatchesMeterSilence() {
    const float bar = quantap_live_meter_silence();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_has_energy(0.f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_has_energy(bar), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_has_energy(bar * 0.5f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_has_energy(bar * 2.f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_has_energy(1.f), 1);
}

void testPostLockRestartGraceHoldsFadeInAndClearsOnClean() {
    resetHarness();
    const double hz = kPCMRate96000;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 94000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    auto locked = feedWindow(hunt, hz, seq, now, false, (cleanNeed(hz) + 1) * kPin, 24);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);

    quantap_grid_hunt_arm_post_lock_restart_grace(hunt, hz);
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    QUANTAP_NATIVE_EXPECT_EQ(scrub, 4);
    // Clean callbacks before Music's delayed seek splice decay the 12 * scrub shield without wiping it.
    for (int n = 0; n < scrub * 5; ++n) {
        (void)feedWindow(hunt, hz, seq, now, false, kPin, 24);
    }
    for (int n = 0; n < scrub; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    // Exhausting the remaining 12 * scrub shield restores normal scrub allowance.
    for (int n = 0; n < scrub * 7; ++n) {
        (void)feedWindow(hunt, hz, seq, now, false, kPin, 24);
    }
    int leftAt = 0;
    for (int n = 1; n <= scrub + 2; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            leftAt = n;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(leftAt, scrub);
}

void testPostLockRestartGraceStillLeavesOnSustainedOrHard() {
    resetHarness();
    const double hz = kPCMRate96000;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 94500000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    auto locked = feedWindow(hunt, hz, seq, now, false, (cleanNeed(hz) + 1) * kPin, 24);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);

    quantap_grid_hunt_arm_post_lock_restart_grace(hunt, hz);
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    // Sustained soft off-grid exhausts 12 * scrub grace + scrub allowance.
    int leftAt = 0;
    for (int n = 1; n <= scrub * 13 + 16; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            leftAt = n;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT(leftAt > scrub * 12);
    QUANTAP_NATIVE_EXPECT(leftAt <= scrub * 13 + 16);

    // Pack mismatch bypasses the 4 * scrub grace and leaves within normal depthFrames.
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    quantap_grid_hunt_arm_post_lock_restart_grace(hunt, hz);
    int mismatchLeftAt = 0;
    for (int n = 1; n <= scrub * 2; ++n) {
        auto mismatch = offListen(hz, hz, ++seq, now, 0.25f);
        mismatch.packHz = kPCMRate44100;
        const auto d = quantap_grid_hunt_on_window(hunt, mismatch);
        if (d.action == quantapGridHuntActionStep) {
            mismatchLeftAt = n;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT(mismatchLeftAt > 0 && mismatchLeftAt <= scrub * 2);
}

void testPostLockRestartGraceSecondsHoldsIntroAndResetsOnNewTrack() {
    resetHarness();
    constexpr double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 94500000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    auto locked = feedWindow(hunt, hz, seq, now, false, (cleanNeed(hz) + 1) * kPin, 24);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);

    quantap_grid_hunt_arm_post_lock_restart_grace_seconds(hunt, hz, 18.0);
    // Over 15 s of soft off-grid at 192 kHz (15 * 192000 / 2048 = 1406 callbacks) stays locked.
    for (int n = 1; n <= 1410; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }

    // New track clears grace so soft off-grid leaves within the normal scrub allowance.
    quantap_grid_hunt_arm_post_lock_restart_grace(hunt, 0.0);
    const int scrub = quantap_grid_hunt_allowance_scrub_units(hz);
    int leftAt = 0;
    for (int n = 1; n <= scrub + 4; ++n) {
        const auto d = feedOff(hunt, hz, hz, seq, now, 0.25f);
        if (d.action == quantapGridHuntActionStep) {
            leftAt = n;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT(leftAt > 0 && leftAt <= scrub + 4);

    // Clamp excessive durations to 25 s.
    quantap_grid_hunt_arm_post_lock_restart_grace_seconds(hunt, hz, 120.0);
    QUANTAP_NATIVE_EXPECT(hunt->postLockRestartGraceFrames.load(std::memory_order_relaxed) <= static_cast<int>(25.0 * hz));

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allow_lossy_intro_get(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lossy_intro_active(), 0);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    quantap_grid_hunt_allow_lossy_intro_set(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allow_lossy_intro_get(), 1);
    quantap_grid_hunt_arm_post_lock_restart_grace_seconds(hunt, hz, 5.0);
    (void)feedOff(hunt, hz, hz, seq, now, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lossy_intro_active(), 1);
    quantap_grid_hunt_allow_lossy_intro_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_allow_lossy_intro_get(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lossy_intro_active(), 0);
}

} // namespace

int runGridHuntIOProcStepGraceEnergyPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testTapEnergyPredicateMatchesMeterSilence();
    testNoGapWaitDefaultsDoubleHuntWait();
    testHuntWaitHoldsOffGridEnergyUntilWaitIOProcs();
    testContinuousEnergyWalksAfterNoGapWait();
    testNoTapEnergyDoesNotGridOffStep();
    testSilenceDoesNotAccumulateWait();
    testOffGridEnergyWalksAfterHuntWait();
    testHuntingSilenceResetsWaitCount();
    testLockedSilentBurstStaysBitPerfectAndDoesNotStep();
    testLockedSrcResidueWithEnergyStillWalks();
    testPostLockRestartGraceHoldsFadeInAndClearsOnClean();
    testPostLockRestartGraceStillLeavesOnSustainedOrHard();
    testPostLockRestartGraceSecondsHoldsIntroAndResetsOnNewTrack();
    return quantap::native_test::failureCount() - start;
}
