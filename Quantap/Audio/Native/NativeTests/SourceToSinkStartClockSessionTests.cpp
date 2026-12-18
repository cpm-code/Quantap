#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "PolicyTablesSourceToSink.h"
#include "SourceToSinkClockTest.h"

namespace sub_SourceToSinkStartKeepSessionTests {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

int gAssemble = 0;

void countAssemble(void*, int point) {
    if (point == quantap::sourcesink::kConfigureOnAssembled) {
        gAssemble += 1;
    }
}

// Start keep, unit already at locked Mix×L: no second SetNominal, no Listen retarget.
void testStartKeepAlreadyAtMixLDoesNotProgram() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, kLock48, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1, kLock48, 8));
    quantap_sourcesink_test_set_interleave(countAssemble, nullptr);
    gAssemble = 0;
    if (auto* run = static_cast<QuantapDSPRun*>(slot.hal.dspRun)) {
        quantap_dsp_run_request_reset(run);
        quantap_dsp_run_set_ingest(run, 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(gAssemble, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_dsp_feed_restart_kind(
            1,
            quantap_sourcesink_dsp_feed_keeps_au(
                dspRebuildKeepsAU(&slot, appliedMultiplier(&slot), dspWidths(&slot)) ? 1 : 0,
                1,
                slot.hal.unitRunning,
                1),
            slot.playing,
            1),
        quantapDSPFeedKeepAU);
    void* const savedGraph = slot.hal.dspGraph;
    void* const savedRun = slot.hal.dspRun;
    slot.job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    expectSingleClock(lockedEgress(1, kLock48, 8));
    QUANTAP_NATIVE_EXPECT_EQ(gAssemble, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspGraph, savedGraph);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspRun, savedRun);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_listen_may_retarget_au(), 0);
    quantap_sourcesink_test_set_interleave(nullptr, nullptr);
    shutdownSlot(slot);
    disableHarness();
}

// Start keep, device still at the music rate: one SetNominal at Mix×L, not a second program.
void testStartKeepAtMusicRateProgramsOnceAtMixL() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, kLock48, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(kLock48);
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 8;
    slot.job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(slot.hal.physicalHz, lockedEgress(1, kLock48, 8)),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 2);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(1, kLock48, 8));
    expectNoClockAt(kLock48 * 2);
    shutdownSlot(slot);
    disableHarness();
}

void testStopIngestResetsFIRDelay() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, kLock48, 8);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    auto* run = static_cast<QuantapDSPRun*>(slot.hal.dspRun);
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run != nullptr) {
        QuantapDSPRunPipelineDiag before{};
        quantap_dsp_run_pipeline_diag(run, &before);
        halStopIngest(&slot);
        QuantapDSPRunPipelineDiag after{};
        quantap_dsp_run_pipeline_diag(run, &after);
        QUANTAP_NATIVE_EXPECT_EQ(after.ingestOn, 0);
        QUANTAP_NATIVE_EXPECT(after.resetRequests > before.resetRequests);
    }
    shutdownSlot(slot);
    disableHarness();
}

} // namespace

int runSourceToSinkStartKeepSessionTests() {
    const int start = quantap::native_test::failureCount();
    testStartKeepAlreadyAtMixLDoesNotProgram();
    testStartKeepAtMusicRateProgramsOnceAtMixL();
    testStopIngestResetsFIRDelay();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SourceToSinkStartKeepSessionTests

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void testLockedEgressDoor() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(0.0, 1, 16), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(kPCMRate44100, 0, 16), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(kPCMRate44100, 1, 1), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(kPCMRate44100, 1, 16), kPCMRate705600);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(kPCMRate48000, 1, 16), kPCMRate768000);
}

void startProgramsOnceAtLockedEgress(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, locked);
    fillMarker(slot.hal.egressRing, kHuntMark, 8192);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn, locked));
    expectNoClockAt(dspOn != 0 ? locked : -1.0);
    if (dspOn != 0) {
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    shutdownSlot(slot);
    disableHarness();
}

void testStartDSPOffProgramsOnceAtSource() { startProgramsOnceAtLockedEgress(0, kLock44); }

void testStartDSPOnProgramsOnceAtMixLNeverSource() { startProgramsOnceAtLockedEgress(1, kLock44); }

void testStartDSPOnAt48kProgramsOnceAtMixL() { startProgramsOnceAtLockedEgress(1, kLock48); }

void startMidHuntThenLock(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, 0.0);
    slot.facts.lockedHz = 0;
    slot.facts.cadenceMatches = 0;
    slot.parkHz = locked;
    fillMarker(slot.hal.egressRing, kHuntMark, 8192);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectClockCount(0);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unit == nullptr ? 1 : 0, 1);
    slot.facts.lockedHz = locked;
    slot.facts.measuredHz = locked;
    slot.facts.cadenceMatches = 1;
    slot.parkHz = locked;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn, locked));
    if (dspOn != 0) {
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    shutdownSlot(slot);
    disableHarness();
}

void testStartMidHuntDSPOffNoProgramUntilLock() { startMidHuntThenLock(0, kLock44); }

void testStartMidHuntDSPOnNoProgramUntilLock() { startMidHuntThenLock(1, kLock44); }

void testStartMidHuntLock48kDSPOff() { startMidHuntThenLock(0, kLock48); }

void listenNeverRetargets(int dspOn) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn));
    primeEgress(slot);
    publishCadence(slot, slot.parkHz);
    slot.listenEgressPolls = 0;
    halListen(&slot);
    expectSingleClock(lockedEgress(dspOn));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    shutdownSlot(slot);
    disableHarness();
}

void testDSPOnWaitProgramsMixLOnceBeforeTheRunExists() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock44, 24);
    Slot slot{};
    initLockedSlot(slot, 1, kLock44, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock44 * 16.0);
    expectNoClockAt(kLock44);
    auto* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock44 * 16.0);
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
    shutdownSlot(slot);
    disableHarness();
}

void testDSPOffWaitProgramsTheMusicRateOnce() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock48, 24);
    Slot slot{};
    initLockedSlot(slot, 0, kLock44, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock44);
    expectNoClockAt(kLock44 * 16.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock44);
    shutdownSlot(slot);
    disableHarness();
}

void testDSPOnWaitAt48kPrograms768Once() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock48, 24);
    Slot slot{};
    initLockedSlot(slot, 1, kLock48, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock48 * 16.0);
    expectNoClockAt(kLock48);
    shutdownSlot(slot);
    disableHarness();
}

void testStuckPhysicalGivesUpWithoutASecondProgram() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock44, 24);
    Slot slot{};
    initLockedSlot(slot, 1, kLock44, 16);
    int yield = static_cast<int>(Yield::kPaused);
    for (int i = 0; i < 12 && yield == static_cast<int>(Yield::kPaused); ++i) {
        yield = static_cast<int>(halStartRenderer(&slot));
        expectSingleClock(kLock44 * 16.0);
        expectNoClockAt(kLock44);
    }
    QUANTAP_NATIVE_EXPECT_EQ(yield, static_cast<int>(Yield::kStop));
    expectSingleClock(kLock44 * 16.0);
    shutdownSlot(slot);
    disableHarness();
}

void testPhysicalCatchUpDoesNotProgramAgain() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kLock44, 24);
    Slot slot{};
    initLockedSlot(slot, 1, kLock44, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(kLock44 * 16.0);
    quantap_local_dac_program_test_set_physical(1, kLock44 * 16.0, 24);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(kLock44 * 16.0);
    expectNoClockAt(kLock44);
    shutdownSlot(slot);
    disableHarness();
}

void testIntegerClientWaitGivesUpWhenPhysicalStaysBehind() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, kPCMRate44100, 24);
    Slot slot{};
    slot.hal.output = kOut;
    QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, 384000.0), 1);
    slot.rateWaits = 9;
    QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, 384000.0), 1);
    slot.rateWaits = 10;
    QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, 384000.0), -1);
    quantap_local_dac_program_test_set_physical(1, 384000.0, 24);
    QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, 384000.0), 0);
    quantap_local_dac_program_test_set_physical(0, 0.0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, 384000.0), 0);
    disableHarness();
}

void testListenAfterStartDSPOffNeverRetargets() { listenNeverRetargets(0); }

void testListenAfterStartDSPOnNeverRetargets() { listenNeverRetargets(1); }

} // namespace

static int runSourceToSinkStartClockSessionTestsBase() {
    const int start = quantap::native_test::failureCount();
    testLockedEgressDoor();
    testStartDSPOffProgramsOnceAtSource();
    testStartDSPOnProgramsOnceAtMixLNeverSource();
    testStartDSPOnAt48kProgramsOnceAtMixL();
    testStartMidHuntDSPOffNoProgramUntilLock();
    testStartMidHuntDSPOnNoProgramUntilLock();
    testStartMidHuntLock48kDSPOff();
    testDSPOnWaitProgramsMixLOnceBeforeTheRunExists();
    testDSPOffWaitProgramsTheMusicRateOnce();
    testDSPOnWaitAt48kPrograms768Once();
    testStuckPhysicalGivesUpWithoutASecondProgram();
    testPhysicalCatchUpDoesNotProgramAgain();
    testIntegerClientWaitGivesUpWhenPhysicalStaysBehind();
    testListenAfterStartDSPOffNeverRetargets();
    testListenAfterStartDSPOnNeverRetargets();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_BELT(SourceToSinkStartClockSessionTests) {
    if (runSourceToSinkStartClockSessionTestsBase() != 0) return 1;
    if (sub_SourceToSinkStartKeepSessionTests::runSourceToSinkStartKeepSessionTests() != 0) return 1;
    return 0;
}
