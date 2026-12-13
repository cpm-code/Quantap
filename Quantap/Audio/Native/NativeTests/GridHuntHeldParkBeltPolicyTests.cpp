#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "TapGridBins.h"
#include "GridHuntKeep.h"

namespace sub_0 {
namespace {
using namespace quantap::grid_hunt_test;

void assertHeldAfterWalk(QuantapGridHunt* hunt, double hz, uint64_t startNs, uint64_t& now, uint64_t& seq) {
    const auto d = walkEndToHeld(hunt, hz, startNs, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT(d.nextHz < 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_state(hunt), quantapGridHuntStateHeld);
}

constexpr double kFieldHz = 176400.0;
constexpr uint64_t kStartNs = 1000000000000ull;
void testBeltHeldPartialSilentLostSparseNoParkCompleteDirtyWindowParks() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    assertHeldAfterWalk(hunt, hz, kStartNs, now, seq);
    const int procs = depthWindowProcs(hz);
    for (int p = 0; p < procs - 1; ++p) {
        auto d = dirtyParkListen(hunt, hz, now, seq, 1);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        if (p == procs / 2) {
            QUANTAP_NATIVE_EXPECT_EQ(dirtyParkListen(hunt, hz, now, seq, 0).apply, 0);
            seq += 1;
            now += (uint64_t)((double)kPin / hz * 1e9);
            QuantapGridHuntSensors lost = parkSensors(hz, now, seq, 1);
            lost.lost = 1;
            lost.measuredHz = 0;
            lost.ioprocFrames = 0;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_on_window(hunt, lost).apply, 0);
            seq += 1;
            now += (uint64_t)((double)kPin / hz * 1e9);
            QuantapGridHuntSensors sparse = parkSensors(hz, now, seq, 1);
            stampDirtyParkListen(sparse);
            sparse.windowSparse = 1;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_on_window(hunt, sparse).apply, 0);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).apply, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_state(hunt), quantapGridHuntStateHeld);
    auto park = dirtyParkListen(hunt, hz, now, seq, 1);
    QUANTAP_NATIVE_EXPECT_EQ(park.action, quantapGridHuntActionPark);
}

void testBeltWalkEndHeldThenCleanWindowAtParkedRatePlays() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    assertHeldAfterWalk(hunt, hz, kStartNs, now, seq);
    auto d = cleanParkWindow(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.bits, 24);
    if (std::fabs(d.candidateHz - hz) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "candidateHz");
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).action, quantapGridHuntActionPlay);
    if (std::fabs(quantap_grid_hunt_candidate_hz(hunt) - hz) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "no reseed");
    }
}

void testBeltWalkEndHeldDirtyListenParks() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    assertHeldAfterWalk(hunt, hz, kStartNs, now, seq);
    auto d = dirtyParkWindow(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).action, quantapGridHuntActionPark);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionPlay);
}

void testBeltParkLiveWindowsSilenceThenNDirtyStepsCleanPlays() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    QuantapGridHuntDecision d{};
    for (int i = 0; i < 2000; ++i) {
        seq += 1;
        now += 50000000ull;
        d = quantap_grid_hunt_on_window(hunt, parkSensors(hz, now, seq, 0));
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d.why, 6);
        QUANTAP_NATIVE_EXPECT_EQ(d.parkToMs, -1);
    }
    openCadencePark(hunt, hz, now, seq);
    d = feedOffUntilStep(hunt, hz, seq, now, 24);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);

    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
    now += 1000000000ull;
    seq = 0;
    openCadencePark(hunt, hz, now, seq);
    d = cleanParkWindow(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
    if (std::fabs(d.candidateHz - hz) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "candidateHz");
    }
}

void testBelt203ReWalkFSMMidWalkCleanPlays() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const int rates = quantap_grid_hunt_order_count();
    QUANTAP_NATIVE_EXPECT(rates >= 4);
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    double hz = kFieldHz;
    assertHeldAfterWalk(hunt, hz, kStartNs, now, seq);
    const int reWalks = 3;
    const int upgradeStep = 2;
    int walks = 0;
    double playedHz = 0.0;
    while (playedHz == 0.0 && walks < reWalks + 1) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_state(hunt), quantapGridHuntStateHeld);
        dirtyParkWindow(hunt, hz, now, seq);
        auto park = quantap_grid_hunt_take_apply(hunt);
        QUANTAP_NATIVE_EXPECT_EQ(park.action, quantapGridHuntActionPark);
        if (park.action != quantapGridHuntActionPark) {
            break;
        }
        walks += 1;
        hz = quantap_grid_hunt_order_first_hz();
        uint32_t mask = 0;
        int step = 0;
        while (true) {
            quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, mask, now, 0, 24);
            openCadencePark(hunt, hz, now, seq);
            if (walks == reWalks && step == upgradeStep) {
                auto d = cleanParkWindow(hunt, hz, now, seq);
                QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
                if (std::fabs(d.candidateHz - hz) > 0.5) {
                    quantap::native_test::expectFailed(__FILE__, __LINE__, "mid-hunt-order rate");
                }
                playedHz = hz;
                break;
            }
            QuantapGridHuntDecision d = feedOffUntilStep(hunt, hz, seq, now, 24);
            QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
            QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).action, quantapGridHuntActionStep);
            if (d.action != quantapGridHuntActionStep) {
                break;
            }
            if (d.nextHz < 1.0) {
                QUANTAP_NATIVE_EXPECT_EQ(step + 1, rates);
                quantap_grid_hunt_set_held(hunt);
                break;
            }
            mask = quantap_grid_hunt_tried_mask(hunt);
            hz = d.nextHz;
            step += 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(walks, reWalks);
    QUANTAP_NATIVE_EXPECT(playedHz > 0.0);
}

void testBeltWalkReWalkKeepsEgressGatedUntilPlay() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    double hz = kFieldHz;
    assertHeldAfterWalk(hunt, hz, kStartNs, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    dirtyParkWindow(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).action, quantapGridHuntActionPark);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    hz = quantap_grid_hunt_order_first_hz();
    uint32_t mask = 0;
    QuantapGridHuntDecision d{};
    while (true) {
        quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, mask, now, 0, 24);
        openCadencePark(hunt, hz, now, seq);
        d = feedOffUntilStep(hunt, hz, seq, now, 24);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
        auto taken = quantap_grid_hunt_take_apply(hunt);
        QUANTAP_NATIVE_EXPECT_EQ(taken.action, quantapGridHuntActionStep);
        if (taken.action != quantapGridHuntActionStep) {
            break;
        }
        if (d.nextHz < 1.0) {
            quantap_grid_hunt_set_held(hunt);
            break;
        }
        mask = quantap_grid_hunt_tried_mask(hunt);
        hz = d.nextHz;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    hz = 96000.0;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, now, 0, 24);
    openCadencePark(hunt, hz, now, seq);
    auto play = cleanParkWindow(hunt, hz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(play.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, play.candidateHz);
    quantap_grid_hunt_open_egress(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntHeldParkBeltPolicyTests) {
    testBeltHeldPartialSilentLostSparseNoParkCompleteDirtyWindowParks();
    testBeltWalkEndHeldThenCleanWindowAtParkedRatePlays();
    testBeltWalkEndHeldDirtyListenParks();
    testBeltParkLiveWindowsSilenceThenNDirtyStepsCleanPlays();
    testBelt203ReWalkFSMMidWalkCleanPlays();
    testBeltWalkReWalkKeepsEgressGatedUntilPlay();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::grid_hunt_test;

void testOffDoesNotZeroCleanCountBeforeLockAtEveryRate() {
    resetHarness();
    for (double hz : kWalkRates) {
        const int need = cleanNeed(hz);
        GridHuntScope hunt;
        if (!hunt) {
            return;
        }
        const uint64_t startNs = 70000000000ull;
        armHunting(hunt, hz, startNs);
        uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
        uint64_t now = startNs;
        QuantapGridHuntDecision d{};
        for (int n = 1; n < need; ++n) {
            d = feedWindow(hunt, hz, seq, now, false, kPin, 16);
            QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        }
        d = feedWindow(hunt, hz, seq, now, true, kPin, 16);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        d = feedWindow(hunt, hz, seq, now, false, kPin, 16);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
        QUANTAP_NATIVE_EXPECT_EQ(d.bits, 16);
    }
}

void testOnGridWaitIsWhyNoneAndOffGridIsGridOff() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_skip_why(96000, 0, 96000, 1, 1, 0), quantapGridHuntWhyNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_skip_why(96000, 0, 96000, 1, 1, 1), quantapGridHuntWhyGridOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_skip_why(96000, 1, 96000, 1, 1, 1), quantapGridHuntWhySilent);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_skip_why(0, 0, 96000, 1, 1, 0), quantapGridHuntWhyDark);

    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = 96000;
    const uint64_t startNs = 80000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = 0;
    uint64_t now = startNs;
    openCadencePark(hunt, hz, now, seq);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    seq += 1;
    now += 20000000ull;
    QuantapGridHuntSensors on = parkSensors(hz, now, seq, 1);
    on.slidingOn = 1;
    on.confirm24 = 2;
    on.depthFoldedBits = 24;
    QuantapGridHuntDecision d = quantap_grid_hunt_on_window(hunt, on);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyNone);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);

    seq += 1;
    now += 20000000ull;
    QuantapGridHuntSensors off = parkSensors(hz, now, seq, 1);
    off.slidingOn = 0;
    off.slidingOff = 1;
    off.ioprocBadCount = kPin;
    off.ioprocFirstOff = 0;
    d = quantap_grid_hunt_on_window(hunt, off);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionPlay);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntIOProcLockPolicyTests) {
    testOffDoesNotZeroCleanCountBeforeLockAtEveryRate();
    testOnGridWaitIsWhyNoneAndOffGridIsGridOff();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::grid_hunt_test;

void testSoftKeepPackBitsZeroGraceHoldAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    for (int n = 1; n <= scrub + 2; ++n) {
        const int code = quantap_grid_hunt_keep_note(
            hunt, kPin, 0, hz, hz, 0, 0, 1, 0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveHold);
    }
}

void testSoftRidePlayReadyHopConfirmPackNotReadyGraceHoldAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm_ride(hunt, hz, 16, 1, 0.0, 0);
    for (int n = 1; n <= scrub + 2; ++n) {
        const int code = quantap_grid_hunt_keep_note(
            hunt, kPin, 0, hz, hz, 0, 0, 1, 1, 1);
        QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveHold);
    }
}

void testSoftRidePlayReadyCadenceOutStillLeavesAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double outside = hz * 1.05;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm_ride(hunt, hz, 16, 1, 0.0, 0);
    int code = quantapKeepProveHold;
    int ticks = 0;
    while (code == quantapKeepProveHold && ticks < scrub * 2) {
        code = quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, outside, 0, 0, 1, 1, 1);
        ++ticks;
    }
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveLeave);
    QUANTAP_NATIVE_EXPECT_EQ(ticks, scrub);
}

void testSoftKeepTransientHigherDepthGraceHoldAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    for (int n = 1; n <= scrub + 2; ++n) {
        const int code = quantap_grid_hunt_keep_note(
            hunt, kPin, 24, hz, hz, 0, 0, 1, 0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveHold);
    }
}

void testSoftRidePreferredDisagreesInBandLeavesAt44100() {
    resetHarness();
    const double lockHz = kPCMRate44100;
    const double preferredHz = 192000.0;
    const int scrub = quantap_grid_ioproc_count(lockHz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm_ride(hunt, lockHz, 16, 1, preferredHz, 1);
    int code = quantapKeepProveHold;
    int ticks = 0;
    while (code == quantapKeepProveHold && ticks < scrub * 2) {
        code = quantap_grid_hunt_keep_note(
            hunt, kPin, 0, lockHz, lockHz, 0, 0, 1, 1, 1);
        ++ticks;
    }
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveLeave);
    QUANTAP_NATIVE_EXPECT_EQ(ticks, scrub);
}

void testHardKeepPlayReadyCadenceOutStillLeavesAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double outside = hz * 1.05;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    int code = quantapKeepProveHold;
    int ticks = 0;
    while (code == quantapKeepProveHold && ticks < scrub * 2) {
        code = quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, outside, 0, 0, 1, 1, 1);
        ++ticks;
    }
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveLeave);
    QUANTAP_NATIVE_EXPECT_EQ(ticks, scrub);
}

using quantap::grid_hunt_test::armLockedCadence;
using quantap::grid_hunt_test::GridHuntScope;
using quantap::grid_hunt_test::lockedCadenceSensors;

void testLockedCadenceBlipWaitsNoPendingWrongHz() {
    const double hz = kPCMRate44100;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 50000000000ull;
    armLockedCadence(hunt, hz, startNs);
    QuantapGridHuntSensors sensors = lockedCadenceSensors(hz, 1, startNs);
    sensors.measuredHz = 46975.0;
    auto blip = quantap_grid_hunt_on_window(hunt, sensors);
    QUANTAP_NATIVE_EXPECT_EQ(blip.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_pending(hunt), 0);
}

void testSustainedWrongHzQueuesStepWithWhy() {
    const double hz = kPCMRate44100;
    const int scrubNeed = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 50000000000ull;
    armLockedCadence(hunt, hz, startNs);
    QuantapGridHuntSensors sensors = lockedCadenceSensors(hz, 1, startNs);
    sensors.measuredHz = 46975.0;
    quantap_grid_hunt_on_window(hunt, sensors);
    QuantapGridHuntDecision queued{};
    for (int n = 2; n <= scrubNeed + 1; ++n) {
        sensors.cadenceSeq = (uint64_t)n;
        sensors.nowNs = startNs + (uint64_t)n * 20000000ull;
        queued = quantap_grid_hunt_on_window(hunt, sensors);
        if (queued.action == quantapGridHuntActionStep) {
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(queued.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(queued.why, quantapGridHuntWhyWrongHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_pending(hunt), 1);
}

void testKeepWatchSuppressesWrongHzStep() {
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 60000000000ull;
    armLockedCadence(hunt, hz, startNs);
    quantap_grid_hunt_keep_arm(hunt, hz, 24);
    QuantapGridHuntSensors sensors = lockedCadenceSensors(hz, 1, startNs);
    sensors.measuredHz = 159282.0;
    auto held = quantap_grid_hunt_on_window(hunt, sensors);
    QUANTAP_NATIVE_EXPECT_EQ(held.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_pending(hunt), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_grid_hunt_candidate_hz(hunt), hz);
}

void testPostSoftKeepClearCadenceBlipWaitsAt192() {
    const double hz = 192000.0;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    armLockedCadence(hunt, hz, 41000000000ull);
    quantap_grid_hunt_keep_arm(hunt, hz, 24);
    QuantapGridHuntSensors ok = lockedCadenceSensors(hz, 1, 41000000000ull);
    quantap_grid_hunt_on_window(hunt, ok);
    quantap_grid_hunt_keep_clear(hunt);
    QuantapGridHuntSensors blip = ok;
    blip.measuredHz = 139228.0;
    blip.cadenceSeq = 2;
    blip.nowNs = 42104000000ull;
    auto held = quantap_grid_hunt_on_window(hunt, blip);
    QUANTAP_NATIVE_EXPECT_EQ(held.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT_EQ(held.apply, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_apply_pending(hunt), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tried_mask(hunt), 0u);
    blip.measuredHz = hz;
    blip.cadenceSeq = 3;
    blip.nowNs = 42200000000ull;
    auto back = quantap_grid_hunt_on_window(hunt, blip);
    QUANTAP_NATIVE_EXPECT_EQ(back.apply, 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntKeepProveMicroPolicyTests) {
    testSoftKeepPackBitsZeroGraceHoldAt44100();
    testSoftRidePlayReadyHopConfirmPackNotReadyGraceHoldAt44100();
    testSoftRidePlayReadyCadenceOutStillLeavesAt44100();
    testHardKeepPlayReadyCadenceOutStillLeavesAt44100();
    testSoftKeepTransientHigherDepthGraceHoldAt44100();
    testSoftRidePreferredDisagreesInBandLeavesAt44100();
    testLockedCadenceBlipWaitsNoPendingWrongHz();
    testSustainedWrongHzQueuesStepWithWhy();
    testKeepWatchSuppressesWrongHzStep();
    testPostSoftKeepClearCadenceBlipWaitsAt192();
}

} // namespace sub_2
