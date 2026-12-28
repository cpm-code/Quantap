#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "GridHuntAllowanceBridge.h"
#include "GridHuntListen.h"
#include "GridHuntTestHelpers.hpp"
#include "MixHALBridge.h"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "TrackRateNotify.h"

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::grid_hunt_test;

void fillMixHALMapWithoutDump() {
    quantap_mix_hal_test_enable(0);
    quantap_mix_hal_test_enable(1);
    for (uint32_t device = 1; device <= 8; ++device) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
    }
}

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

int egressChanges(int dspOn, double fromHz, double toHz) {
    return quantap_hal_rate_matches(
               lockedEgress(dspOn, fromHz, mixMultiplier(fromHz)),
               lockedEgress(dspOn, toHz, mixMultiplier(toHz))) == 0
               ? 1
               : 0;
}

void lockAndProgramOnce(Slot& slot, int dspOn, double fromHz, double newHz, int clocksBefore) {
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.facts.lockedHz = newHz;
    slot.facts.measuredHz = newHz;
    slot.facts.cadenceMatches = 1;
    quantap::sourcesink::slotLoopState(&slot).parkHz = newHz;
    slot.settings.multiplier = mixMultiplier(newHz);
    if (halDSPNeedsConfigure(&slot) != 0) {
        halConfigureDSP(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocksBefore);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        primeEgress(slot, kNewMark);
        if (quantap::sourcesink::musicState(&slot).liveRateHandoff != 0) {
            halStepLiveRateHandoff(&slot);
        }
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    }
    const int wantClocks = clocksBefore + egressChanges(dspOn, fromHz, newHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), wantClocks);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(dspOn, newHz, mixMultiplier(newHz)));
}

void differentRateNewTrack(int dspOn, double fromHz, double toHz) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, fromHz, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, fromHz, fromHz, toHz), 1);
    halMusicPlayKickApply(&slot, toHz);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, toHz);
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz < quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    if (dspOn != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
        QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::musicState(&slot).openingFillHz, toHz);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    lockAndProgramOnce(slot, dspOn, fromHz, toHz, clocks);
    shutdownSlot(slot);
    disableHarness();
}

void unconfirmedNewTrackKeeps(int dspOn, double lockedHz) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, lockedHz, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    const size_t before = ringAvail(slot.hal.egressRing);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, lockedHz, lockedHz, 0.0), 0);
    halMusicPlayKickApply(&slot, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, lockedHz);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, lockedHz);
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

void observedRateAfterUnconfirmedLeaves(int dspOn, double fromHz, double toHz) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 400000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, fromHz, fromHz, 0.0), 0);
    halMusicPlayKickApply(&slot, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, fromHz);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);

    uint64_t seq = 50;
    uint64_t now = 400000000000ull;
    const int depth = quantap_grid_depth_window_frames(fromHz);
    const int votes = depth / kPin;
    int left = 0;
    for (int i = 0; i < votes && left == 0; ++i) {
        now += (uint64_t)((double)kPin / fromHz * 1e9);
        QuantapGridHuntSensors s = baseSensors(fromHz, ++seq, now);
        stampDepth(s, 24);
        s.packHz = toHz;
        s.tapHz = toHz;
        s.measuredHz = toHz;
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
    lockAndProgramOnce(slot, dspOn, fromHz, toHz, clocks);
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void confirmedSameRateSkips(int dspOn, double lockedHz) {
    enableHarness();
    Slot slot{};
    goLiveAt(slot, dspOn, lockedHz, 24);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, lockedHz, lockedHz, lockedHz), 0);
    halMusicPlayKickApply(&slot, lockedHz);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, lockedHz);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, lockedHz);
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ringAvail(slot.hal.egressRing), size_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(slot.facts.gridPhase, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    shutdownSlot(slot);
    disableHarness();
}

void liveHuntDrainProgramsOnceAndPlaysFromZero(int dspOn, int scrub, double fromHz, double toHz) {
    enableHarness();
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 4.2, 1);
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 500000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    if (dspOn != 0) {
        slot.settings.multiplier = 0; // Auto L follows the locked hunt rate
    }
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 1;
    const int clocks = quantap_sourcesink_test_clock_count();

    halMusicPlayKickApply(&slot, toHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    const int kickedZero = quantap_sourcesink_test_play_from_zero_count();
    quantap::sourcesink::musicState(&slot).playFromZeroCause = scrub != 0 ? quantapPlayFromZeroCauseHuntFoundRate : quantapPlayFromZeroCauseNone;

    uint64_t seq = 80;
    uint64_t now = 500000000000ull;
    const int cleanVotes = cleanNeed(toHz) + 2;
    int locked = 0;
    for (int i = 0; i < cleanVotes && locked == 0; ++i) {
        now += (uint64_t)((double)kPin / toHz * 1e9);
        QuantapGridHuntSensors s = baseSensors(toHz, ++seq, now);
        stampDepth(s, 24);
        s.packHz = toHz;
        s.tapHz = toHz;
        s.measuredHz = toHz;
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
    const int dacMove = egressChanges(dspOn, fromHz, toHz);
    const int earlyFill = dspOn != 0 && quantap::sourcesink::musicState(&slot).openingFillArmed != 0 ? 1 : 0;
    // Kick already restarted Music; keep armed new-rate fill so post-lock doesn't scrub it.
    const int didScrub = scrub != 0 && earlyFill == 0 ? 1 : 0;
    if (dacMove != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) == 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), didScrub != 0 ? clocks + 1 : clocks);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), kickedZero + didScrub);
        if (didScrub != 0) {
            const uint64_t spliceNs =
                (uint64_t)(quantap_music_post_lock_post_scrub_splice_wait_seconds() * 1e9) + 1;
            quantap_now_test_set(now + spliceNs);
            halStepLiveRateHandoff(&slot);
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
        if (earlyFill != 0) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
            QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
            QUANTAP_NATIVE_EXPECT(kickedZero >= 1);
        }
        primeEgress(slot, kNewMark);
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks + 1);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    }
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(dspOn, toHz, mixMultiplier(toHz)));

    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void liveHuntDrainMixFailKeepsLock(int dspOn, double fromHz, double toHz) {
    enableHarness();
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 4.2, 1);
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 500000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 1;
    const int clocks = quantap_sourcesink_test_clock_count();
    halMusicPlayKickApply(&slot, toHz);

    uint64_t seq = 80;
    uint64_t now = 500000000000ull;
    const int cleanVotes = cleanNeed(toHz) + 2;
    int locked = 0;
    for (int i = 0; i < cleanVotes && locked == 0; ++i) {
        now += (uint64_t)((double)kPin / toHz * 1e9);
        QuantapGridHuntSensors s = baseSensors(toHz, ++seq, now);
        stampDepth(s, 24);
        s.packHz = toHz;
        s.tapHz = toHz;
        s.measuredHz = toHz;
        s.ioprocBudget = 1;
        s.ioprocFrames = kPin;
        s.ioprocBadCount = 0;
        const auto d = quantap_grid_hunt_on_window(hunt, s);
        if (d.apply != 0 && d.action == quantapGridHuntActionPlay) {
            locked = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(locked, 1);
    fillMixHALMapWithoutDump();
    quantap_now_test_enable(1);
    quantap_now_test_set(now);
    halDrainHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz < quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, toHz);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);

    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void mixFailClosedWithoutLoopback(int dspOn, double parkHz, int mixPath) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, parkHz, mixMultiplier(parkHz));
    QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, mixPath), 1);
    auto* saved = slot.loop;
    slot.loop = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, mixPath), 0);
    slot.loop = saved;
    const double failHz = quantap_hal_rate_matches(parkHz, kPCMRate44100) != 0 ? kPCMRate48000
                                                                               : kPCMRate44100;
    quantap::sourcesink::slotLoopState(&slot).parkHz = failHz;
    fillMixHALMapWithoutDump();
    QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, mixPath), 0);
    quantap_mix_hal_test_enable(0);
    quantap_mix_hal_test_enable(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(kMix, parkHz), noErr);
    quantap_mix_hal_test_set_name(kMix, "BlackHole 2ch");
    QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, mixPath), 1);
    shutdownSlot(slot);
    disableHarness();
}

void huntStepToMixFailSkipsPrepare(int dspOn, double fromHz, double toHz) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 600000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 0;
    const uint32_t mix = slot.hal.mixDevice;
    QUANTAP_NATIVE_EXPECT(mix != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, fromHz), noErr);
    quantap_mix_hal_test_set_name(mix, "BlackHole 2ch");
    fillMixHALMapWithoutDump();
    const double mixBefore = slot.hal.mixHz;
    const double parkBefore = quantap::sourcesink::slotLoopState(&slot).parkHz;
    halHuntStepTo(&slot, toHz, -1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, parkBefore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(slot.facts.candidateHz, toHz), 0);
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz < quantap_pcm_min_rate());
    double mixHz = 0;
    QUANTAP_NATIVE_EXPECT(quantap_mix_hal_get_nominal_sample_rate(mix, &mixHz) != noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.mixHz, mixBefore);
    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void huntStepToMixMovesPark(int dspOn, double fromHz, double toHz) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 600000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.hal.ioArmed = 0;
    const uint32_t mix = slot.hal.mixDevice;
    QUANTAP_NATIVE_EXPECT(mix != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, fromHz), noErr);
    quantap_mix_hal_test_set_name(mix, "BlackHole 2ch");
    QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, quantapMixPathGridHunt), 1);
    double mixBefore = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(mix, &mixBefore), noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(mixBefore, fromHz);
    halHuntStepTo(&slot, toHz, -1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, toHz);
    double mixHz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(mix, &mixHz), noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(mixHz, toHz);
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void huntPlayMixFailRestoresPreviousLock(int dspOn, double fromHz, double toHz) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, fromHz, 500000000000ull);
    goLiveAt(slot, dspOn, fromHz, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).huntSweeps = 3;
    quantap::sourcesink::musicState(&slot).silentNudgeCount = 2;
    quantap::sourcesink::musicState(&slot).lastSilentNudgeNs = 99;
    slot.huntWaitAudio.store(1);
    fillMixHALMapWithoutDump();
    QuantapGridHuntDecision play{};
    play.action = quantapGridHuntActionPlay;
    play.mayPlay = 1;
    play.candidateHz = toHz;
    play.bits = 24;
    const int clocks = quantap_sourcesink_test_clock_count();
    halDrainHuntPlay(&slot, hunt, play);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, fromHz);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, fromHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).huntSweeps, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).silentNudgeCount, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).lastSilentNudgeNs, 99u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.huntWaitAudio.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    slot.hal.hunt = nullptr;
    shutdownSlot(slot);
    disableHarness();
}

void huntPlayKeepsSleepHoldAcrossRates(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, locked, 500000000000ull);
    goLiveAt(slot, dspOn, locked, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.power.sleepStop.store(1, std::memory_order_release);
    quantap_dac_deadline_set_egress_accepting(slot.hal.deadline, 0);
    QuantapGridHuntDecision play{};
    play.action = quantapGridHuntActionPlay;
    play.mayPlay = 1;
    play.candidateHz = locked;
    play.bits = 24;
    halDrainHuntPlay(&slot, hunt, play);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    slot.power.sleepStop.store(0, std::memory_order_release);
    halDrainHuntPlay(&slot, hunt, play);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    slot.hal.hunt = nullptr;
    shutdownSlot(slot);
    disableHarness();
}

void testUnconfirmedKickWhileIdleRespectsCustomHuntOrder() {
    for (int first = 0; first < kPCMHuntRateCount; ++first) {
        double order[kPCMHuntRateCount];
        order[0] = kPCMRates[first];
        int n = 1;
        for (int i = 0; i < kPCMHuntRateCount; ++i) {
            if (i == first) {
                continue;
            }
            order[n++] = kPCMRates[i];
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_set_order(order, kPCMHuntRateCount), 1);
        Slot slot{};
        quantap::sourcesink::slotLoopState(&slot).playing = 0;
        quantap::sourcesink::slotLoopState(&slot).parkHz = 0;
        halMusicPlayKickApply(&slot, 0.0);
        QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, kPCMRates[first]);
        quantap_grid_hunt_reset_order();
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkNewTrackRateSessionTests) {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double fromHz = kPCMRates[i];
        for (int dspOn : {0, 1}) {
            unconfirmedNewTrackKeeps(dspOn, fromHz);
            confirmedSameRateSkips(dspOn, fromHz);
            for (int j = 0; j < kPCMHuntRateCount; ++j) {
                if (i == j) {
                    continue;
                }
                const double toHz = kPCMRates[j];
                differentRateNewTrack(dspOn, fromHz, toHz);
                observedRateAfterUnconfirmedLeaves(dspOn, fromHz, toHz);
                liveHuntDrainMixFailKeepsLock(dspOn, fromHz, toHz);
                huntPlayMixFailRestoresPreviousLock(dspOn, fromHz, toHz);
                huntStepToMixFailSkipsPrepare(dspOn, fromHz, toHz);
                huntStepToMixMovesPark(dspOn, fromHz, toHz);
                for (int scrub : {0, 1}) {
                    liveHuntDrainProgramsOnceAndPlaysFromZero(dspOn, scrub, fromHz, toHz);
                }
            }
        }
        mixFailClosedWithoutLoopback(0, fromHz, quantapMixPathGridHunt);
        mixFailClosedWithoutLoopback(1, fromHz, quantapMixPathGridHunt);
        huntPlayKeepsSleepHoldAcrossRates(0, fromHz);
        huntPlayKeepsSleepHoldAcrossRates(1, fromHz);
        {
            enableHarness();
            Slot slot{};
            initLockedSlot(slot, 0, fromHz, mixMultiplier(fromHz));
            QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, quantapMixPathStartIngest), 1);
            slot.loop = nullptr;
            QUANTAP_NATIVE_EXPECT_EQ(halMix(&slot, quantapMixPathStartIngest), 0);
            shutdownSlot(slot);
            disableHarness();
        }
    }
    testUnconfirmedKickWhileIdleRespectsCustomHuntOrder();
}
