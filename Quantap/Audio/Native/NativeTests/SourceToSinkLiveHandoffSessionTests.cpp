#include "NativeTestAssert.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "HTTPWireBridge.h"
#include "OutputPolicyBridge.h"
#include "SourceToSink.h"
#include "SourceToSinkControl.hpp"
#include "TrackRateNotify.h"

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void midPlayPrimesThenProgramsOnce(int startDSP, int endDSP) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, startDSP);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    const int afterStart = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(afterStart, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates()[0], lockedEgress(startDSP));
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = endDSP;
    if (endDSP != 0) {
        slot.settings.multiplier = kL;
    }
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    primeEgress(slot);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) >= static_cast<size_t>(primeNeed(slot)));
    halStepLiveRateHandoff(&slot);
    const double want = lockedEgress(endDSP);
    if (quantap_hal_rate_matches(lockedEgress(startDSP), want) != 0) {
        expectClockCount(afterStart);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart + 1);
        const auto rates = clockRates();
        QUANTAP_NATIVE_EXPECT_NEAR(rates.back(), want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    shutdownSlot(slot);
    disableHarness();
}

void testMidPlayDSPOnPrimesThenOneSetNominal() { midPlayPrimesThenProgramsOnce(0, 1); }

void testMidPlayDSPOffPrimesThenOneSetNominal() { midPlayPrimesThenProgramsOnce(1, 0); }

void testLChangeProgramsOnceAtNewMixL() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, kLock44, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1, kLock44, 8));
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.settings.multiplier = kL;
    halConfigureDSP(&slot);
    expectClockCount(1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 2);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(1, kLock44, kL));
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    shutdownSlot(slot);
    disableHarness();
}

void testSameRateRebuildSkipsSetNominal() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1);
    slot.settings.dspOutputBits = 24;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1));
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.settings.dspOutputBits = 32;
    slot.settings.dspOutputCeilingBits = 32;
    halConfigureDSP(&slot);
    if (quantap::sourcesink::musicState(&slot).liveRateHandoff != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        expectClockCount(1);
        primeEgress(slot);
        halStepLiveRateHandoff(&slot);
    }
    expectClockCount(1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates()[0], lockedEgress(1));
    shutdownSlot(slot);
    disableHarness();
}

void testLeaveHuntCancelsStaleHandoff() {
    enableHarness();
    Slot slot{};
    constexpr double kLock96 = 96000.0;
    initLockedSlot(slot, 1, kLock96, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1, kLock96, 8));
    const int afterStart = quantap_sourcesink_test_clock_count();

    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 294;
    slot.hal.hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(slot.hal.hunt != nullptr);

    halHuntStepTo(&slot, 176400.0, -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.lockedHz, 0.0);
    expectClockCount(afterStart);
    expectNoClockAt(176400.0);
    expectNoClockAt(kLock48);

    slot.facts.lockedHz = kLock48;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kLock48;
    slot.settings.multiplier = kL;
    halStepLiveRateHandoff(&slot);
    expectClockCount(afterStart);
    expectNoClockAt(kLock48);

    if (slot.hal.hunt != nullptr) {
        quantap_grid_hunt_destroy(slot.hal.hunt);
        slot.hal.hunt = nullptr;
    }
    shutdownSlot(slot);
    disableHarness();
}

void testFreshLockAfterCancelledHandoffProgramsMixL() {
    enableHarness();
    Slot slot{};
    constexpr double kLock96 = 96000.0;
    initLockedSlot(slot, 1, kLock96, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1, kLock96, 8));
    const int afterStart = quantap_sourcesink_test_clock_count();

    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 294;
    slot.hal.hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(slot.hal.hunt != nullptr);
    halHuntStepTo(&slot, 176400.0, -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);

    slot.facts.lockedHz = kLock48;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kLock48;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = kL;
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 0);
    expectClockCount(afterStart);
    // Put clock at music rate so SetNominal isn't skipped (48k*16 == 96k*8 == 768k).
    slot.hal.physicalHz = kLock48;
    slot.hal.clientHz = kLock48;
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart + 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(1, kLock48, kL));
    expectNoClockAt(kLock48);

    if (slot.hal.hunt != nullptr) {
        quantap_grid_hunt_destroy(slot.hal.hunt);
        slot.hal.hunt = nullptr;
    }
    shutdownSlot(slot);
    disableHarness();
}

void testPostLockEgressHoldFailsafeDisarmsAtTwelvePolls() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path != nullptr) {
        slot.hal.path = path;
        quantap_tap_path_arm_egress_for_seek(path);
        quantap_tap_path_note_seek_scrub_issued(path);
        quantap::sourcesink::musicState(&slot).listenEgressPolls = 11;
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
        quantap::sourcesink::musicState(&slot).listenEgressPolls = 12;
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 0);
        slot.hal.path = nullptr;
        quantap_tap_path_destroy(path);
    }
    shutdownSlot(slot);
    disableHarness();
}

} // namespace

namespace sub_SourceToSinkLiveHandoffSessionTestsMore {
int runSourceToSinkLiveHandoffSessionTestsMore();
}

QUANTAP_NATIVE_TEST(SourceToSinkLiveHandoffSessionTests) {
    const int start = quantap::native_test::failureCount();
    testMidPlayDSPOnPrimesThenOneSetNominal();
    testMidPlayDSPOffPrimesThenOneSetNominal();
    testLChangeProgramsOnceAtNewMixL();
    testSameRateRebuildSkipsSetNominal();
    testLeaveHuntCancelsStaleHandoff();
    testFreshLockAfterCancelledHandoffProgramsMixL();
    testPostLockEgressHoldFailsafeDisarmsAtTwelvePolls();
    if (sub_SourceToSinkLiveHandoffSessionTestsMore::runSourceToSinkLiveHandoffSessionTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_SourceToSinkLiveHandoffSessionTestsMore {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

// Old producer egress refill before begin must not prime the handoff.
void staleEgressBeforeBeginCannotPrime(int startDSP, int endDSP) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, startDSP);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    const int afterStart = quantap_sourcesink_test_clock_count();
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = endDSP;
    slot.settings.multiplier = kL;
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    halCancelLiveRateHandoff(&slot);
    fillMarker(slot.hal.egressRing, kOldMark, primeNeed(slot) * 2);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) >= static_cast<size_t>(primeNeed(slot)));
    halBeginLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) == 0);
    expectClockCount(afterStart);
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    shutdownSlot(slot);
    disableHarness();
}

void testStaleEgressCannotPrimeDSPOn() { staleEgressBeforeBeginCannotPrime(0, 1); }

void testStaleEgressCannotPrimeDSPOff() { staleEgressBeforeBeginCannotPrime(1, 0); }

void testDrainTimeoutStillWipesAndWaits() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path != nullptr) {
        slot.hal.path = path;
        quantap_tap_path_test_set_music_in_flight(path, 1);
        fillMarker(slot.hal.egressRing, kOldMark, primeNeed(slot) * 2);
        halBeginLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) == 0);
        quantap_tap_path_test_set_music_in_flight(path, 0);
        slot.hal.path = nullptr;
        quantap_tap_path_destroy(path);
    }
    shutdownSlot(slot);
    disableHarness();
}

// Pause-hold reopen must ungate hunt and leave DAC to wait's go-live.
void pauseGateClosedDuringWait(int handoff) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    if (handoff != 0) {
        halBeginLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    } else {
        quantap::sourcesink::musicState(&slot).listenEgressPolls = 3;
    }
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    QuantapGridHuntDecision resumed{};
    resumed.action = quantapGridHuntActionWait;
    resumed.mayPlay = 1;
    resumed.candidateHz = slot.facts.lockedHz;
    hunt->last.write(resumed);
    QUANTAP_NATIVE_EXPECT_EQ(halPauseHoldReopen(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    if (handoff != 0) {
        primeEgress(slot);
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    }
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    shutdownSlot(slot);
    disableHarness();
}

void testReopenAfterGoLiveRestoresDACAccept() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    quantap_dac_deadline_set_egress_accepting(slot.hal.deadline, 0);
    QuantapGridHuntDecision resumed{};
    resumed.action = quantapGridHuntActionWait;
    resumed.mayPlay = 1;
    resumed.candidateHz = slot.facts.lockedHz;
    hunt->last.write(resumed);
    QUANTAP_NATIVE_EXPECT_EQ(halPauseHoldReopen(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    shutdownSlot(slot);
    disableHarness();
}

void testPauseHoldReopenHoldsWhilePhysicalLags() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        for (double held : kPCMRates) {
            enableHarness();
            Slot slot{};
            initLockedSlot(slot, 1, locked, mixMultiplier(locked));
            QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
            quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
            quantap::sourcesink::slotLoopState(&slot).playing = 1;
            quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
            quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
            QuantapGridHunt* hunt = quantap_grid_hunt_create();
            slot.hal.hunt = hunt;
            storeAudioLockedHz(slot.facts.lockedHz);
            storeAudioHuntUnproven(1);
            storeAudioHuntEgressOpened(0);
            quantap_dac_deadline_set_egress_accepting(
                slot.hal.deadline, 0);
            QuantapGridHuntDecision resumed{};
            resumed.action = quantapGridHuntActionWait;
            resumed.mayPlay = 1;
            resumed.candidateHz = slot.facts.lockedHz;
            hunt->last.write(resumed);
            const double egress = lockedEgress(1, locked, mixMultiplier(locked));
            if (quantap_hal_rate_matches(held, egress) == 0) {
                quantap_local_dac_program_test_set_physical_follows_nominal(0);
                quantap_local_dac_program_test_set_physical(1, held, 24);
                QUANTAP_NATIVE_EXPECT_EQ(halPauseHoldReopen(&slot), 0);
                QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
                QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
                quantap_local_dac_program_test_set_physical(1, egress, 24);
            }
            QUANTAP_NATIVE_EXPECT_EQ(halPauseHoldReopen(&slot), 1);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
            storeAudioHuntUnproven(0);
            storeAudioLockedHz(0);
            slot.hal.hunt = nullptr;
            quantap_grid_hunt_destroy(hunt);
            shutdownSlot(slot);
            disableHarness();
        }
    }
}

void testClockHopWaitsUntilPhysicalCatchesUp() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    const int afterStart = quantap_sourcesink_test_clock_count();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock44, 24);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = kL;
    halConfigureDSP(&slot);
    primeEgress(slot);
    const double want = lockedEgress(1);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart + 1);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart + 1);
    quantap_local_dac_program_test_set_physical(1, want, 24);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), afterStart + 1);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), want);
    shutdownSlot(slot);
    disableHarness();
}

void testPauseGateClosedDuringHandoffReopensAndGoesLive() { pauseGateClosedDuringWait(1); }

void testPauseGateClosedDuringListenWaitReopens() { pauseGateClosedDuringWait(0); }

void testPauseHoldReopensViaHuntDrainAndHandoffStepWithoutMeterPoll() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);

    QuantapGridHuntDecision resumed{};
    resumed.action = quantapGridHuntActionWait;
    resumed.mayPlay = 1;
    resumed.candidateHz = slot.facts.lockedHz;
    resumed.apply = 0;

    // 1. halDrainHunt reopens pause-hold even when decision.apply == 0 and no meter-peak poll runs.
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    hunt->last.write(resumed);
    halDrainHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);

    // 2. halStepLiveRateHandoff reopens pause-hold and goes live without meter-peak polling.
    halBeginLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    hunt->last.write(resumed);
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);

    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    shutdownSlot(slot);
    disableHarness();
}

void testSameRateDepthPromoteRebuildsEgressFrom16To24() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1);
    slot.facts.confirmBits = 16;
    slot.facts.sourceBits = 16;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.facts.gridPhase = quantapTrackRatePhasePlaying;
    slot.facts.confirmBits = 16;
    halPrepare(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.preparedMusicBits.load(std::memory_order_acquire), 16);

    slot.facts.confirmBits = 24;
    halPromoteSameRateDepthIfNeeded(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.preparedMusicBits.load(std::memory_order_acquire), 24);
    QUANTAP_NATIVE_EXPECT_EQ(slot.facts.sourceBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).sourceDepthHeld24, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);

    shutdownSlot(slot);
    disableHarness();
}

void testDepthPromoteHoldsWhilePhysicalLags() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        for (double held : kPCMRates) {
            const double egress = lockedEgress(1, locked, mixMultiplier(locked));
            if (quantap_hal_rate_matches(held, egress) != 0) {
                continue;
            }
            enableHarness();
            Slot slot{};
            initLockedSlot(slot, 1, locked, mixMultiplier(locked));
            slot.facts.confirmBits = 16;
            slot.facts.sourceBits = 16;
            QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
            quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
            quantap::sourcesink::slotLoopState(&slot).playing = 1;
            slot.facts.gridPhase = quantapTrackRatePhasePlaying;
            slot.facts.confirmBits = 16;
            halPrepare(&slot);
            primeEgress(slot);
            publishCadence(slot, locked);
            halListen(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
            quantap_local_dac_program_test_set_physical_follows_nominal(0);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            slot.facts.confirmBits = 24;
            halPromoteSameRateDepthIfNeeded(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
            shutdownSlot(slot);
            disableHarness();
        }
    }
}

void testArmHTTPFeedWipesRingAndUpdatesNoteOnStrideChange() {
    enableHarness();
    LiveSessionSlot liveSlot;
    if (!liveSlot.claimLive()) {
        disableHarness();
        return;
    }
    Slot& slot = *liveSlot.slot;
    initLockedSlot(slot, 0, kLock44);
    slot.facts.confirmBits = 24;
    slot.hal.dspRingBpf = 8;

    QuantapPCMRing* packRing = quantap_pcm_ring_storage_create(4096);
    QuantapPCMRing* httpRing = quantap_pcm_ring_storage_create(4096);
    QuantapFanout* fan = quantap_fanout_create(packRing, httpRing);
    QUANTAP_NATIVE_EXPECT(packRing != nullptr && httpRing != nullptr && fan != nullptr);

    fillMarker(httpRing, kOldMark, 64);
    QUANTAP_NATIVE_EXPECT_EQ(ringAvail(httpRing), 64u);
    quantap_http_packed_pipe_note(kLock44, 16, 2, 4);

    QuantapSessionExecutionPlayBindings bindings = productionBindings(slot, fan);
    bindings.packRing = packRing;
    bindings.httpRing = httpRing;
    quantap_source_to_sink_arm_http_feed_from_path(&bindings);

    double rate = 0;
    int bits = 0, ch = 0, bpf = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_packed_pipe_load(&rate, &bits, &ch, &bpf), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(rate, kLock44);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(ch, 2);
    QUANTAP_NATIVE_EXPECT_EQ(bpf, 8);
    QUANTAP_NATIVE_EXPECT_EQ(ringAvail(httpRing), 0u);

    quantap_source_to_sink_disarm_http_feed();
    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    quantap_fanout_destroy(fan);
    quantap_pcm_ring_storage_destroy(httpRing);
    quantap_pcm_ring_storage_destroy(packRing);
    shutdownSlot(slot);
    liveSlot.release();
    disableHarness();
}

void testRemoteRendererListenWithoutDACOpensEgress() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    Slot slot{};
    initLockedSlot(slot, 0, kLock44);
    publishCadence(slot, kLock44);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.hal.deadline = nullptr;
    slot.hal.unit = nullptr;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(slot);
    disableHarness();
}

void testRemoteRendererListenWithoutDACHoldsLostCadence() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    Slot slot{};
    initLockedSlot(slot, 0, kLock44);
    publishCadence(slot, 0, 1);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.hal.deadline = nullptr;
    slot.hal.unit = nullptr;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(slot);
    disableHarness();
}

void testRemoteRendererWithoutMonitorTearsDownExistingLocalDAC() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    Slot slot{};
    initLockedSlot(slot, 0, kLock44);
    publishCadence(slot, kLock44);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.hal.deadline = quantap_dac_deadline_create();
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    QUANTAP_NATIVE_EXPECT(slot.hal.deadline != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.deadline == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(slot);
    disableHarness();
}

void testRemoteRendererPauseHoldReopensWithoutDAC() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    Slot slot{};
    initLockedSlot(slot, 0, kLock44);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.hal.deadline = nullptr;
    slot.hal.unit = nullptr;
    slot.hal.unitRunning = 0;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    storeAudioLockedHz(slot.facts.lockedHz);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    QuantapGridHuntDecision resumed{};
    resumed.action = quantapGridHuntActionWait;
    resumed.mayPlay = 1;
    resumed.candidateHz = kLock44;
    hunt->last.write(resumed);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(halPauseHoldReopen(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    storeAudioHuntUnproven(0);
    storeAudioLockedHz(0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(slot);
    disableHarness();
}

void testSessionSettingsReleasesLocalDACWhenOutputOff() {
    for (int remoteSelected : {1, 0}) {
        enableHarness();
        quantap_http_idle_rearm_reset_facts();
        LiveSessionSlot live;
        if (!live.claimLive() || live.slot == nullptr) {
            live.release();
            disableHarness();
            return;
        }
        initLockedSlot(*live.slot, 0, kLock44);
        quantap::sourcesink::slotLoopState(live.slot).job = Job::kArmed;
        quantap::sourcesink::slotLoopState(live.slot).playing = 1;
        live.slot->hal.deadline = quantap_dac_deadline_create();
        QUANTAP_NATIVE_EXPECT(live.slot->hal.deadline != nullptr);
        quantap_http_idle_rearm_note_output(
            quantapOutputModeRemoteRenderer, 0, remoteSelected);
        QuantapControlSessionPayload payload{};
        payload.op = quantapControlSessionSettings;
        payload.outputDevice = live.slot->hal.unitDevice + 1;
        onSession(&live.control->loop, payload);
        QUANTAP_NATIVE_EXPECT(live.slot->hal.unit == nullptr);
        QUANTAP_NATIVE_EXPECT(live.slot->hal.deadline == nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(live.slot).playing, 1);
        quantap_http_idle_rearm_reset_facts();
        shutdownSlot(*live.slot);
        live.release();
        disableHarness();
    }
}

} // namespace

int runSourceToSinkLiveHandoffSessionTestsMore() {
    const int start = quantap::native_test::failureCount();
    testStaleEgressCannotPrimeDSPOn();
    testStaleEgressCannotPrimeDSPOff();
    testDrainTimeoutStillWipesAndWaits();
    testReopenAfterGoLiveRestoresDACAccept();
    testPauseHoldReopenHoldsWhilePhysicalLags();
    testClockHopWaitsUntilPhysicalCatchesUp();
    testPauseGateClosedDuringHandoffReopensAndGoesLive();
    testPauseGateClosedDuringListenWaitReopens();
    testPauseHoldReopensViaHuntDrainAndHandoffStepWithoutMeterPoll();
    testSameRateDepthPromoteRebuildsEgressFrom16To24();
    testDepthPromoteHoldsWhilePhysicalLags();
    testArmHTTPFeedWipesRingAndUpdatesNoteOnStrideChange();
    testRemoteRendererListenWithoutDACOpensEgress();
    testRemoteRendererListenWithoutDACHoldsLostCadence();
    testRemoteRendererWithoutMonitorTearsDownExistingLocalDAC();
    testRemoteRendererPauseHoldReopensWithoutDAC();
    testSessionSettingsReleasesLocalDACWhenOutputOff();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SourceToSinkLiveHandoffSessionTestsMore
