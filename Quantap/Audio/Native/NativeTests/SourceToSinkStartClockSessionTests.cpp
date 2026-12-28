#include "NativeTestAssert.hpp"
#include "DSPBlockXInternal.h"
#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "PolicyTablesSourceToSink.h"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkInternalHAL.hpp"
#include "ControlPrivate.hpp"
#include "TapHALBridge.h"
#include "LocalDACProgramTest.h"
#include "MixPlaybackBridge.h"
#include "QuantapTestHooks.h"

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
void testStartKeepAlreadyAtMixLDoesNotProgram(double locked) {
    enableHarness();
    Slot slot{};
    const int L = mixMultiplier(locked);
    initLockedSlot(slot, 1, locked, L);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(1, locked, L));
    quantap_sourcesink_test_set_interleave(countAssemble, nullptr);
    gAssemble = 0;
    if (auto* run = slot.hal.dspRun) {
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
            quantap::sourcesink::slotLoopState(&slot).playing,
            1),
        quantapDSPFeedKeepAU);
    void* const savedGraph = slot.hal.dspGraph;
    void* const savedRun = slot.hal.dspRun;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    expectSingleClock(lockedEgress(1, locked, L));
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
void testStartKeepAtMusicRateProgramsOnceAtMixL(double locked) {
    enableHarness();
    Slot slot{};
    const int L = mixMultiplier(locked);
    initLockedSlot(slot, 0, locked, L);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(locked);
    slot.settings.dspOn = 1;
    slot.settings.multiplier = L;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(slot.hal.physicalHz, lockedEgress(1, locked, L)),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 2);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(1, locked, L));
    expectNoClockAt(locked * 2);
    shutdownSlot(slot);
    disableHarness();
}

void testStopIngestKeepsUnitWhenAUHALStopFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);
    quantap_dac_auhal_test_set_stop_fails(1);
    halStopIngest(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);
    quantap_dac_auhal_test_set_stop_fails(0);
    halStopIngest(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 0);
    shutdownSlot(slot);
    disableHarness();
}

void testKeepOpenFailsWhenAUHALUninitFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    const double held = quantap_hal_rate_matches(locked, kPCMRate44100) != 0 ? kPCMRate48000
                                                                             : kPCMRate44100;
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, held, 24);
    slot.hal.physicalHz = held;
    slot.hal.clientHz = held;
    quantap_dac_auhal_test_set_uninitialize_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 1);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit == nullptr);
    shutdownSlot(slot);
    disableHarness();
}

void testRetargetFailsWhenAUHALUninitFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    quantap_dac_auhal_test_set_uninitialize_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halRetargetAU(&slot), 1);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    quantap_dac_auhal_test_set_uninitialize_fails(0);
    shutdownSlot(slot);
    disableHarness();
}

void testKeepOpenFailsWhenAUHALStopFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    const double held = quantap_hal_rate_matches(locked, kPCMRate44100) != 0 ? kPCMRate48000
                                                                             : kPCMRate44100;
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, held, 24);
    slot.hal.physicalHz = held;
    slot.hal.clientHz = held;
    quantap_dac_auhal_test_set_stop_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 1);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit == nullptr);
    shutdownSlot(slot);
    disableHarness();
}

void testOpenDACKeepsUnitWhenDeviceChangeDisposeFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    slot.settings.outputDevice = kOut + 1;
    slot.hal.output = kOut + 1;
    quantap_dac_auhal_test_set_dispose_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    quantap_dac_auhal_test_set_dispose_fails(0);
    shutdownSlot(slot);
    disableHarness();
}

void testConfigureKeepsEgressClosedWhenRetargetFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 0;
    slot.settings.dspOn = 0;
    quantap_dac_auhal_test_set_uninitialize_fails(1);
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    quantap_dac_auhal_test_set_uninitialize_fails(0);
    shutdownSlot(slot);
    disableHarness();
}

void testHandoffKeepsHoldWhenAUHALStartFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = mixMultiplier(locked);
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    primeEgress(slot);
    quantap_dac_auhal_test_set_start_fails(1);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressWaitArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    quantap_dac_auhal_test_set_start_fails(0);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    shutdownSlot(slot);
    disableHarness();
}

void testHandoffRearmsWhenAUHALStopOrUninitFails(double locked, int stopFail) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = mixMultiplier(locked);
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    primeEgress(slot);
    if (stopFail != 0) {
        quantap_dac_auhal_test_set_stop_fails(1);
    } else {
        quantap_dac_auhal_test_set_uninitialize_fails(1);
    }
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressWaitArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    quantap_dac_auhal_test_set_stop_fails(0);
    quantap_dac_auhal_test_set_uninitialize_fails(0);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    shutdownSlot(slot);
    disableHarness();
}

void testArmRestoresAggregateClockWhenBufferSetFails(double parkHz) {
    enableHarness();
    quantap_tap_hal_test_enable(1);
    const double held = quantap_hal_rate_matches(parkHz, kPCMRate44100) != 0 ? kPCMRate48000 : kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_set_nominal_sample_rate(41, held), 0);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        quantap_tap_hal_test_enable(0);
        disableHarness();
        return;
    }
    Slot slot{};
    slot.hal.aggregate = 41;
    slot.hal.handoff = reinterpret_cast<QuantapTapHandoff*>(&slot);
    slot.hal.path = path;
    quantap::sourcesink::slotLoopState(&slot).parkHz = parkHz;
    quantap_tap_hal_test_set_buffer_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halArm(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.ioArmed, 0);
    double now = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_nominal_sample_rate(41, &now), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(now, held);
    quantap_tap_hal_test_set_buffer_fails(0);
    QUANTAP_NATIVE_EXPECT_EQ(halArm(&slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.ioArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_nominal_sample_rate(41, &now), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(now, parkHz);
    slot.hal.proc = nullptr;
    slot.hal.ioArmed = 0;
    quantap_tap_path_destroy(path);
    quantap_tap_hal_test_enable(0);
    disableHarness();
}

void testHandoffRearmsWhenClockSetFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = mixMultiplier(locked);
    halConfigureDSP(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    primeEgress(slot);
    const double want = lockedEgress(1, locked);
    quantap_local_dac_program_test_set_physical(1, want, 24);
    quantap_local_dac_program_test_set_physical_set_fails(1);
    quantap_local_dac_program_test_set_nominal_set_fails(1);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressWaitArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    quantap_local_dac_program_test_set_physical_set_fails(0);
    quantap_local_dac_program_test_set_nominal_set_fails(0);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    shutdownSlot(slot);
    disableHarness();
}

void testStopIngestResetsFIRDelay(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    auto* run = slot.hal.dspRun;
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
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        testStartKeepAlreadyAtMixLDoesNotProgram(kPCMRates[i]);
        testStartKeepAtMusicRateProgramsOnceAtMixL(kPCMRates[i]);
        testStopIngestResetsFIRDelay(kPCMRates[i]);
        testStopIngestKeepsUnitWhenAUHALStopFails(kPCMRates[i]);
        testKeepOpenFailsWhenAUHALStopFails(kPCMRates[i]);
        testKeepOpenFailsWhenAUHALUninitFails(kPCMRates[i]);
        testRetargetFailsWhenAUHALUninitFails(kPCMRates[i]);
        testOpenDACKeepsUnitWhenDeviceChangeDisposeFails(kPCMRates[i]);
        testConfigureKeepsEgressClosedWhenRetargetFails(kPCMRates[i]);
        testHandoffKeepsHoldWhenAUHALStartFails(kPCMRates[i]);
        testHandoffRearmsWhenAUHALStopOrUninitFails(kPCMRates[i], 1);
        testHandoffRearmsWhenAUHALStopOrUninitFails(kPCMRates[i], 0);
        testHandoffRearmsWhenClockSetFails(kPCMRates[i]);
        testArmRestoresAggregateClockWhenBufferSetFails(kPCMRates[i]);
    }
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SourceToSinkStartKeepSessionTests

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void testLockedEgressBridge() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(0.0, 1, 16), 0.0);
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        const int L = mixMultiplier(locked);
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(locked, 0, L), locked);
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(locked, 1, 1), locked);
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_locked_egress_hz(locked, 1, L), locked * static_cast<double>(L));
    }
}

double startEgress(int dspOn, double locked) {
    return lockedEgress(dspOn, locked, mixMultiplier(locked));
}

void startProgramsOnceAtLockedEgress(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, locked, mixMultiplier(locked));
    fillMarker(slot.hal.egressRing, kHuntMark, 8192);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(startEgress(dspOn, locked));
    if (dspOn != 0) {
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    shutdownSlot(slot);
    disableHarness();
}

void startMidHuntThenLock(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, 0.0, mixMultiplier(locked));
    slot.facts.lockedHz = 0;
    slot.facts.cadenceMatches = 0;
    quantap::sourcesink::slotLoopState(&slot).parkHz = locked;
    fillMarker(slot.hal.egressRing, kHuntMark, 8192);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectClockCount(0);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unit == nullptr ? 1 : 0, 1);
    slot.facts.lockedHz = locked;
    slot.facts.measuredHz = locked;
    slot.facts.cadenceMatches = 1;
    quantap::sourcesink::slotLoopState(&slot).parkHz = locked;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(startEgress(dspOn, locked));
    if (dspOn != 0) {
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    shutdownSlot(slot);
    disableHarness();
}

void listenNeverRetargets(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(startEgress(dspOn, locked));
    primeEgress(slot);
    publishCadence(slot, quantap::sourcesink::slotLoopState(&slot).parkHz);
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    halListen(&slot);
    expectSingleClock(startEgress(dspOn, locked));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    shutdownSlot(slot);
    disableHarness();
}

void dspOnWaitProgramsOnce(double locked, double heldPhysical) {
    if (quantap_hal_rate_matches(heldPhysical, startEgress(1, locked)) != 0) {
        return;
    }
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, heldPhysical, 24);
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(startEgress(1, locked));
    expectNoClockAt(locked);
    auto* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(startEgress(1, locked));
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
    shutdownSlot(slot);
    disableHarness();
}

void dspOffWaitProgramsOnce(double locked, double heldPhysical) {
    if (quantap_hal_rate_matches(heldPhysical, locked) != 0) {
        return;
    }
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, heldPhysical, 24);
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(locked);
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(locked);
    shutdownSlot(slot);
    disableHarness();
}

void stuckPhysicalGivesUp(double locked, double held) {
    if (quantap_hal_rate_matches(held, startEgress(1, locked)) != 0) {
        return;
    }
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, held, 24);
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    int yield = static_cast<int>(Yield::kPaused);
    for (int i = 0; i < 12 && yield == static_cast<int>(Yield::kPaused); ++i) {
        yield = static_cast<int>(halStartRenderer(&slot));
        expectSingleClock(startEgress(1, locked));
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(yield, static_cast<int>(Yield::kStop));
    expectSingleClock(startEgress(1, locked));
    shutdownSlot(slot);
    disableHarness();
}

void physicalCatchUpDoesNotProgramAgain(double locked, double held) {
    if (quantap_hal_rate_matches(held, startEgress(1, locked)) != 0) {
        return;
    }
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    quantap_local_dac_program_test_set_physical(1, held, 24);
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(
        static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectSingleClock(startEgress(1, locked));
    quantap_local_dac_program_test_set_physical(1, startEgress(1, locked), 24);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(startEgress(1, locked));
    expectNoClockAt(locked);
    shutdownSlot(slot);
    disableHarness();
}

void testFailedStartClearsSessionStreaming() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        enableHarness();
        QuantapControl* control = harnessControl();
        QUANTAP_NATIVE_EXPECT(control != nullptr);
        control->loop.setSessionStreaming(1);
        Slot slot{};
        initLockedSlot(slot, 1, locked, mixMultiplier(locked));
        quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
        quantap::sourcesink::slotLoopState(&slot).playing = 0;
        finish(&slot);
        QuantapControlSnapshot snap{};
        quantap_control_read_snapshot(control, &snap);
        QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 0);

        control->loop.setSessionStreaming(1);
        quantap::sourcesink::slotLoopState(&slot).playing = 1;
        quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
        finish(&slot);
        quantap_control_read_snapshot(control, &snap);
        QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 1);
        shutdownSlot(slot);
        disableHarness();
    }
}

void testBringUpFailsWhenPhysicalLagsEgress() {
    for (double egress : kPCMRates) {
        for (double held : kPCMRates) {
            if (quantap_hal_rate_matches(held, egress) != 0) {
                continue;
            }
            enableHarness();
            quantap_local_dac_program_test_set_physical(1, held, 24);
            Slot slot{};
            slot.hal.output = kOut;
            QUANTAP_NATIVE_EXPECT_EQ(halBringUpAU(&slot, nullptr, egress, 0), 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.integerDeclined, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.integerDeclineRateHz, held);
            shutdownSlot(slot);
            disableHarness();
        }
    }
}

void testReleaseKeepsTapWhenStopOrDestroyFails() {
    static constexpr uint32_t kAggregates[] = {41u, 42u, 73u};
    for (uint32_t aggregate : kAggregates) {
        for (int failStop : {0, 1}) {
            enableHarness();
            quantap_tap_hal_test_enable(1);
            Slot slot{};
            slot.hal.aggregate = aggregate;
            slot.hal.proc = reinterpret_cast<AudioDeviceIOProcID>(static_cast<uintptr_t>(1));
            if (failStop != 0) {
                quantap_tap_hal_test_set_stop_fails(1);
            } else {
                quantap_tap_hal_test_set_destroy_fails(1);
            }
            QUANTAP_NATIVE_EXPECT_EQ(halStopTapIO(&slot), 0);
            QUANTAP_NATIVE_EXPECT(slot.hal.proc != nullptr);
            halRelease(&slot);
            QUANTAP_NATIVE_EXPECT(slot.hal.proc != nullptr);
            quantap_tap_hal_test_set_stop_fails(0);
            quantap_tap_hal_test_set_destroy_fails(0);
            QUANTAP_NATIVE_EXPECT_EQ(halStopTapIO(&slot), 1);
            QUANTAP_NATIVE_EXPECT(slot.hal.proc == nullptr);
            shutdownSlot(slot);
            disableHarness();
        }
    }
}

void testTeardownKeepsExclusiveWhenUnhogFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 1);
    quantap_local_dac_program_test_set_hog_set_fails(1);
    halTeardownDACOutput(&slot, true);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 1);
    int32_t hog = -1;
    quantap_local_dac_program_test_copy_hog_pid(&hog);
    QUANTAP_NATIVE_EXPECT(hog > 0);
    quantap_local_dac_program_test_set_hog_set_fails(0);
    slot.hal.output = kOut;
    slot.hal.unitDevice = kOut;
    halTeardownDACOutput(&slot, true);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 0);
    quantap_local_dac_program_test_copy_hog_pid(&hog);
    QUANTAP_NATIVE_EXPECT_EQ(hog, -1);
    shutdownSlot(slot);
    disableHarness();
}

void testOpenDACFailsWhenHogGetOrClockSetFails(double locked) {
    enableHarness();
    Slot hog{};
    initLockedSlot(hog, 1, locked, mixMultiplier(locked));
    quantap_local_dac_program_test_set_hog_get_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(hog), 1);
    QUANTAP_NATIVE_EXPECT(hog.hal.unit == nullptr);
    shutdownSlot(hog);
    disableHarness();

    enableHarness();
    Slot clock{};
    initLockedSlot(clock, 1, locked, mixMultiplier(locked));
    quantap_local_dac_program_test_set_physical_set_fails(1);
    quantap_local_dac_program_test_set_nominal_set_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(clock), 1);
    QUANTAP_NATIVE_EXPECT(clock.hal.unit == nullptr);
    shutdownSlot(clock);
    disableHarness();
}

void testTeardownKeepsExclusiveWhenHogGetFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 1);
    quantap_local_dac_program_test_set_hog_get_fails(1);
    halTeardownDACOutput(&slot, true);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 1);
    int32_t hog = -1;
    quantap_local_dac_program_test_copy_hog_pid(&hog);
    QUANTAP_NATIVE_EXPECT(hog > 0);
    quantap_local_dac_program_test_set_hog_get_fails(0);
    slot.hal.output = kOut;
    slot.hal.unitDevice = kOut;
    halTeardownDACOutput(&slot, true);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.exclusive, 0);
    quantap_local_dac_program_test_copy_hog_pid(&hog);
    QUANTAP_NATIVE_EXPECT_EQ(hog, -1);
    shutdownSlot(slot);
    disableHarness();
}

void testOpenAndStartFailWhenDSPAssembleFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    slot.settings.dspOn = 1;
    slot.settings.multiplier = mixMultiplier(locked);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
    quantap_dsp_live_open_test_set_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 1);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspRun == nullptr);
    quantap_dsp_live_open_test_set_fails(0);
    shutdownSlot(slot);
    disableHarness();

    enableHarness();
    Slot startSlot{};
    initLockedSlot(startSlot, 1, locked, mixMultiplier(locked));
    quantap_dsp_live_open_test_set_fails(1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(startSlot), 1);
    QUANTAP_NATIVE_EXPECT(startSlot.hal.dspRun == nullptr);
    quantap_dsp_live_open_test_set_fails(0);
    shutdownSlot(startSlot);
    disableHarness();
}

void testTeardownKeepsUnitWhenDisposeFails(double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
    quantap_dac_auhal_test_set_dispose_fails(1);
    halTeardownDACOutput(&slot, true);
    QUANTAP_NATIVE_EXPECT(slot.hal.unit == nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.deadline == nullptr);
    quantap_dac_auhal_test_set_dispose_fails(0);
    shutdownSlot(slot);
    disableHarness();
}

void testIntegerClientWaitGivesUpWhenPhysicalStaysBehind() {
    enableHarness();
    quantap_local_dac_program_test_set_physical_follows_nominal(0);
    Slot slot{};
    slot.hal.output = kOut;
    for (double egress : kPCMRates) {
        const double held = quantap_hal_rate_matches(egress, kPCMRate44100) != 0 ? kPCMRate48000
                                                                                 : kPCMRate44100;
        quantap_local_dac_program_test_set_physical(1, held, 24);
        slot.rateWaits = 0;
        QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, egress), 1);
        slot.rateWaits = 9;
        QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, egress), 1);
        slot.rateWaits = 10;
        QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, egress), -1);
        quantap_local_dac_program_test_set_physical(1, egress, 24);
        QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, egress), 0);
        quantap_local_dac_program_test_set_physical(0, 0.0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(integerClientRateStillLags(&slot, egress), 0);
    }
    disableHarness();
}

void testOpenDACKeepUnitRetargetsWhenClientRateOrRetargetWaitMismatches() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, kPCMRate48000, 16);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.clientHz, 768000.0);

    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    slot.facts.lockedHz = kPCMRate44100;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 8;
    slot.retargetClockWait = 1;
    slot.hal.physicalHz = 352800.0;
    quantap_local_dac_program_test_set_physical(1, 352800.0, 24);

    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.clientHz, 352800.0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.retargetClockWait, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);

    halTeardownDSP(&slot, true);
    slot.settings.dspOn = 0;
    slot.settings.multiplier = 1;
    slot.hal.physicalHz = kPCMRate44100;
    quantap_local_dac_program_test_set_physical(1, kPCMRate44100, 24);

    QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.clientHz, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);

    quantap_local_dac_program_test_set_physical(0, 0.0, 0);
    shutdownSlot(slot);
    disableHarness();
}

} // namespace

static int runSourceToSinkStartClockSessionTestsBase() {
    const int start = quantap::native_test::failureCount();
    testLockedEgressBridge();
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        for (int dspOn : {0, 1}) {
            startProgramsOnceAtLockedEgress(dspOn, locked);
            startMidHuntThenLock(dspOn, locked);
            listenNeverRetargets(dspOn, locked);
        }
        for (double held : kPCMRates) {
            dspOnWaitProgramsOnce(locked, held);
            dspOffWaitProgramsOnce(locked, held);
            stuckPhysicalGivesUp(locked, held);
            physicalCatchUpDoesNotProgramAgain(locked, held);
        }
    }
    testIntegerClientWaitGivesUpWhenPhysicalStaysBehind();
    testOpenDACKeepUnitRetargetsWhenClientRateOrRetargetWaitMismatches();
    testFailedStartClearsSessionStreaming();
    testBringUpFailsWhenPhysicalLagsEgress();
    testReleaseKeepsTapWhenStopOrDestroyFails();
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        testTeardownKeepsUnitWhenDisposeFails(kPCMRates[i]);
        testTeardownKeepsExclusiveWhenUnhogFails(kPCMRates[i]);
        testTeardownKeepsExclusiveWhenHogGetFails(kPCMRates[i]);
        testOpenDACFailsWhenHogGetOrClockSetFails(kPCMRates[i]);
        testOpenAndStartFailWhenDSPAssembleFails(kPCMRates[i]);
    }
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(SourceToSinkStartClockSessionTests) {
    if (runSourceToSinkStartClockSessionTestsBase() != 0) return 1;
    if (sub_SourceToSinkStartKeepSessionTests::runSourceToSinkStartKeepSessionTests() != 0) return 1;
    return 0;
}
