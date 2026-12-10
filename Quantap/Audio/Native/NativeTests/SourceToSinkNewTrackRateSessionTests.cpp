#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "GridHuntAllowanceDoor.h"
#include "GridHuntListen.h"
#include "GridHuntTestHelpers.hpp"
#include "MusicPostLockDoor.h"
#include "PolicyTablesSourceToSink.h"
#include "TrackRateNotify.h"

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::grid_hunt_test;

constexpr double kLock192 = 192000.0;

void goLiveAt(Slot& slot, int dspOn, double locked, int bits) {
    const int L = mixMultiplier(locked);
    initLockedSlot(slot, dspOn, locked, L);
    slot.facts.confirmBits = bits;
    slot.facts.sourceBits = bits;
    slot.facts.gridPhase = quantapTrackRatePhasePlaying;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn, locked, L));
    primeEgress(slot, kOldMark);
    publishCadence(slot, locked);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    expectClockCount(1);
}

void lockAndProgramOnce(Slot& slot, int dspOn, double newHz, int clocksBefore) {
    slot.job = Job::kArmed;
    slot.playing = 1;
    slot.facts.lockedHz = newHz;
    slot.facts.measuredHz = newHz;
    slot.facts.cadenceMatches = 1;
    slot.parkHz = newHz;
    slot.settings.multiplier = mixMultiplier(newHz);
    if (halDSPNeedsConfigure(&slot) != 0) {
        halConfigureDSP(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocksBefore);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        primeEgress(slot, kNewMark);
        if (slot.liveRateHandoff != 0) {
            halStepLiveRateHandoff(&slot);
        }
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocksBefore + 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(dspOn, newHz, mixMultiplier(newHz)));
}

void differentRateNewTrack(int dspOn) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, kLock192, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, kLock192, kLock192, kLock44), 1);
    halMusicPlayKickApply(&slot, kLock44);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.parkHz, kLock44);
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz < quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    if (dspOn != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(slot.openingFillArmed, 1);
        QUANTAP_NATIVE_EXPECT_NEAR(slot.openingFillHz, kLock44);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    lockAndProgramOnce(slot, dspOn, kLock44, clocks);
    shutdownSlot(slot);
    disableHarness();
}

void unconfirmedNewTrackKeeps(int dspOn) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, kLock192, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    const size_t before = ringAvail(slot.hal.egressRing);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, kLock192, kLock192, 0.0), 0);
    halMusicPlayKickApply(&slot, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, kLock192);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.parkHz, kLock192);
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) >= before);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    shutdownSlot(slot);
    disableHarness();
}

void bindLockedHunt(Slot& slot, QuantapGridHunt* hunt, double hz, uint64_t startNs) {
    slot.hal.hunt = hunt;
    (void)armLockedCadence(hunt, hz, startNs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
}

void observedRateAfterUnconfirmedLeaves(int dspOn) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, kLock192, 400000000000ull);
    goLiveAt(slot, dspOn, kLock192, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, kLock192, kLock192, 0.0), 0);
    halMusicPlayKickApply(&slot, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, kLock192);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);

    uint64_t seq = 50;
    uint64_t now = 400000000000ull;
    const int depth = quantap_grid_depth_window_frames(kLock192);
    const int votes = depth / kPin;
    int left = 0;
    for (int i = 0; i < votes && left == 0; ++i) {
        now += (uint64_t)((double)kPin / kLock192 * 1e9);
        QuantapGridHuntSensors s = baseSensors(kLock192, ++seq, now);
        stampDepth(s, 24);
        s.packHz = kLock44;
        s.tapHz = kLock44;
        s.measuredHz = kLock44;
        const auto d = quantap_grid_hunt_on_window(hunt, s);
        if (d.apply != 0 && d.action == quantapGridHuntActionStep) {
            left = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(left, 1);
    halDrainHunt(&slot);
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz < quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    lockAndProgramOnce(slot, dspOn, kLock44, clocks);
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void confirmedSameRateSkips(int dspOn) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, kLock192, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, kLock192, kLock192, kLock192), 0);
    halMusicPlayKickApply(&slot, kLock192);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, kLock192);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.parkHz, kLock192);
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ringAvail(slot.hal.egressRing), size_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    shutdownSlot(slot);
    disableHarness();
}

void testDifferentRateNewTrackDSPOn() { differentRateNewTrack(1); }
void testDifferentRateNewTrackDSPOff() { differentRateNewTrack(0); }
void testUnconfirmedNewTrackKeepsDSPOn() { unconfirmedNewTrackKeeps(1); }
void testUnconfirmedNewTrackKeepsDSPOff() { unconfirmedNewTrackKeeps(0); }
void testConfirmedSameRateSkipDSPOn() { confirmedSameRateSkips(1); }
void testConfirmedSameRateSkipDSPOff() { confirmedSameRateSkips(0); }
void testObservedRateAfterUnconfirmedDSPOn() { observedRateAfterUnconfirmedLeaves(1); }
void testObservedRateAfterUnconfirmedDSPOff() { observedRateAfterUnconfirmedLeaves(0); }

void liveHuntDrainProgramsOnceAndPlaysFromZero(int dspOn, int scrub) {
    enableHarness();
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 4.2, 1);
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, kLock192, 500000000000ull);
    goLiveAt(slot, dspOn, kLock192, 24);
    if (dspOn != 0) {
        slot.settings.multiplier = 0; // Auto L resolves 4× at 192 kHz, 16× at 44.1 kHz
    }
    slot.job = Job::kArmed;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 1;
    const int clocks = quantap_sourcesink_test_clock_count();

    halMusicPlayKickApply(&slot, kLock44);
    QUANTAP_NATIVE_EXPECT_EQ(slot.playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    const int kickedZero = quantap_sourcesink_test_play_from_zero_count();
    slot.playFromZeroCause = scrub != 0 ? quantapPlayFromZeroCauseHuntFoundRate : quantapPlayFromZeroCauseNone;

    uint64_t seq = 80;
    uint64_t now = 500000000000ull;
    const int cleanVotes = cleanNeed(kLock44) + 2;
    int locked = 0;
    for (int i = 0; i < cleanVotes && locked == 0; ++i) {
        now += (uint64_t)((double)kPin / kLock44 * 1e9);
        QuantapGridHuntSensors s = baseSensors(kLock44, ++seq, now);
        stampDepth(s, 24);
        s.packHz = kLock44;
        s.tapHz = kLock44;
        s.measuredHz = kLock44;
        s.ioprocBudget = 1;
        s.ioprocFrames = kPin;
        s.ioprocBadCount = 0;
        const auto d = quantap_grid_hunt_on_window(hunt, s);
        if (d.apply != 0 && d.action == quantapGridHuntActionPlay) {
            locked = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(locked, 1);
    fillMarker(slot.hal.egressRing, kOldMark, primeNeed(slot) * 4);
    quantap_now_test_enable(1);
    quantap_now_test_set(now);
    halDrainHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) == 0);
    const int earlyFill = dspOn != 0 && slot.openingFillArmed != 0 ? 1 : 0;
    // Kick already restarted Music; keep armed new-rate fill so post-lock doesn't scrub it.
    const int didScrub = scrub != 0 && earlyFill == 0 ? 1 : 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), didScrub != 0 ? clocks + 1 : clocks);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), kickedZero + didScrub);
    if (didScrub != 0) {
        const uint64_t spliceNs =
            (uint64_t)(quantap_music_post_lock_post_scrub_splice_wait_seconds() * 1e9) + 1;
        quantap_now_test_set(now + spliceNs);
        halStepLiveRateHandoff(&slot);
    }
    QUANTAP_NATIVE_EXPECT_EQ(slot.playFromZeroCause, quantapPlayFromZeroCauseNone);
    if (earlyFill != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(slot.openingFillArmed, 1);
        QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
        QUANTAP_NATIVE_EXPECT(kickedZero >= 1);
    }

    primeEgress(slot, kNewMark);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks + 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(dspOn, kLock44, mixMultiplier(kLock44)));

    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void testUnconfirmedKickWhileIdleRespectsCustomHuntOrder() {
    const double desc[] = {kPCMRate192000, kPCMRate176400, kPCMRate96000, kPCMRate88200, kPCMRate48000, kPCMRate44100};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_set_order(desc, 6), 1);
    Slot slot{};
    slot.playing = 0;
    slot.parkHz = 0;
    halMusicPlayKickApply(&slot, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.parkHz, 192000.0);
    quantap_grid_hunt_reset_order();
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(SourceToSinkNewTrackRateSessionTests) {
    testDifferentRateNewTrackDSPOn();
    testDifferentRateNewTrackDSPOff();
    testUnconfirmedNewTrackKeepsDSPOn();
    testUnconfirmedNewTrackKeepsDSPOff();
    testConfirmedSameRateSkipDSPOn();
    testConfirmedSameRateSkipDSPOff();
    testObservedRateAfterUnconfirmedDSPOn();
    testObservedRateAfterUnconfirmedDSPOff();
    liveHuntDrainProgramsOnceAndPlaysFromZero(1, 1);
    liveHuntDrainProgramsOnceAndPlaysFromZero(0, 1);
    liveHuntDrainProgramsOnceAndPlaysFromZero(1, 0);
    liveHuntDrainProgramsOnceAndPlaysFromZero(0, 0);
    testUnconfirmedKickWhileIdleRespectsCustomHuntOrder();
}
