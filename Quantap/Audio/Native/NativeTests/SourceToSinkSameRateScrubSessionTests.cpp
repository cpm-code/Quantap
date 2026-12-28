#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "Control.h"
#include "DSPCrossfeed.h"
#include "HTTPIdleRearm.h"
#include "OutputPolicyBridge.h"
#include "SourceToSinkControl.hpp"
#include "SourceToSinkLiveDSP.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "GridHuntAllowanceBridge.h"
#include "GridHuntListen.h"
#include "GridHuntTestHelpers.hpp"
#include "PCMRingBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkInternal.hpp"

namespace sub_0 {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::grid_hunt_test;

constexpr double kLock96 = 96000.0;
constexpr double kLock882 = 88200.0;
constexpr int kFatOffFrames = 10222;

int takeRingHasMark(void* ring, char mark, std::vector<char>* keep) {
    const size_t n = ringAvail(ring);
    if (n == 0 || ring == nullptr) {
        return 0;
    }
    std::vector<char> buf(n, 0);
    const size_t got = quantap_pcm_ring_storage_read(
        static_cast<QuantapPCMRing*>(ring), buf.data(), static_cast<intptr_t>(n));
    buf.resize(got);
    int found = 0;
    for (char b : buf) {
        if (b == mark) {
            found = 1;
            break;
        }
    }
    if (keep != nullptr) {
        *keep = std::move(buf);
    }
    return found;
}

QuantapGridHuntSensors lockedSoftOff(
    double hz, int bits, int frames, uint64_t seq, uint64_t now, int firstOff) {
    QuantapGridHuntSensors s = baseSensors(hz, seq, now);
    stampDepth(s, bits);
    s.slidingOn = 0;
    s.slidingOff = 1;
    s.confirm16 = 0;
    s.confirm24 = 0;
    s.depthFoldedBits = 0;
    s.ioprocBudget = 1;
    s.ioprocBadCount = 64;
    if (bits == 16) {
        s.ioprocOffMaterial = 64;
    }
    s.ioprocFrames = frames;
    s.ioprocFirstOff = firstOff;
    s.ioprocSeq = static_cast<int>(seq);
    s.hardResidual = 0;
    s.prove = 0;
    return s;
}

void bindLockedHunt(Slot& slot, QuantapGridHunt* hunt, double hz, int /*bits*/, uint64_t startNs) {
    slot.hal.hunt = hunt;
    (void)armLockedCadence(hunt, hz, startNs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
}

void goLiveAt(Slot& slot, int dspOn, double locked, int bits) {
    const int L = mixMultiplier(locked);
    initLockedSlot(slot, dspOn, locked, L);
    slot.facts.confirmBits = bits;
    slot.facts.sourceBits = bits;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn, locked, L));
    primeEgress(slot, kOldMark);
    publishCadence(slot, locked);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    expectClockCount(1);
}

void assertStillLocked(Slot& slot, QuantapGridHunt* hunt, double hz, int dspOn) {
    const auto d = quantap_grid_hunt_last_decision(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_grid_hunt_candidate_hz(hunt), hz);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, hz);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::slotLoopState(&slot).parkHz, hz);
    expectClockCount(1);
    expectSingleClock(lockedEgress(dspOn, hz, mixMultiplier(hz)));
}

void resumeFromScrub(Slot& slot, int dspOn, double hz) {
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    holdAndWipe(slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    expectClockCount(1);
    primeEgress(slot, kNewMark);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    std::vector<char> primed;
    QUANTAP_NATIVE_EXPECT_EQ(takeRingHasMark(slot.hal.egressRing, kOldMark, &primed), 0);
    QUANTAP_NATIVE_EXPECT(!primed.empty());
    (void)quantap_pcm_ring_storage_write(
        slot.hal.egressRing, primed.data(),
        static_cast<intptr_t>(primed.size()));
    publishCadence(slot, hz);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    expectClockCount(1);
    expectSingleClock(lockedEgress(dspOn, hz, mixMultiplier(hz)));
}

void sameRateFatScrub(int dspOn, double hz, int bits, int /*toStart*/) {
    enableHarness();
    LiveSessionSlot live;
    if (!live.claimLive()) {
        live.release();
        disableHarness();
        return;
    }
    Slot& slot = *live.slot;
    GridHuntScope hunt;
    if (!hunt) {
        live.release();
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    bindLockedHunt(slot, hunt, hz, bits, 200000000000ull);
    goLiveAt(slot, dspOn, hz, bits);
    uint64_t seq = 20;
    uint64_t now = 200000000000ull;
    const auto fat = lockedSoftOff(hz, bits, kFatOffFrames, ++seq, now, 0);
    now += (uint64_t)((double)kFatOffFrames / hz * 1e9);
    auto d = quantap_grid_hunt_on_window(hunt, fat);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    // One more same-rate Off is still a scrub burst, not sustained off-grid,
    // when the allowance is wider than two units (88.2/96 and above).
    const int allow = quantap_grid_hunt_allowance_scrub_units(hz);
    if (allow > 2) {
        now += (uint64_t)((double)kPin / hz * 1e9);
        const auto burst = lockedSoftOff(hz, bits, kPin, ++seq, now, 0);
        d = quantap_grid_hunt_on_window(hunt, burst);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    now += (uint64_t)((double)kPin / hz * 1e9);
    QuantapGridHuntSensors clean = baseSensors(hz, ++seq, now);
    stampDepth(clean, bits);
    clean.ioprocSeq = static_cast<int>(seq);
    d = quantap_grid_hunt_on_window(hunt, clean);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    halDrainHunt(&slot);
    assertStillLocked(slot, hunt, hz, dspOn);
    resumeFromScrub(slot, dspOn, hz);
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    live.release();
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void testFatScrubToStart96k24DSPOn() { sameRateFatScrub(1, kLock96, 24, 1); }

void testFatScrubToStart96k24DSPOff() { sameRateFatScrub(0, kLock96, 24, 1); }

void testMidTrackSameRateMatrix() {
    const double rates[] = {kLock44, kLock48, kLock882, kLock96};
    const int bitses[] = {16, 24};
    for (double hz : rates) {
        for (int bits : bitses) {
            sameRateFatScrub(0, hz, bits, 0);
            sameRateFatScrub(1, hz, bits, 0);
        }
    }
}

void genuineLeave(int dspOn, int kind) {
    enableHarness();
    Slot slot{};
    GridHuntScope hunt;
    if (!hunt) {
        disableHarness();
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const double hz = kLock96;
    bindLockedHunt(slot, hunt, hz, 24, 300000000000ull);
    goLiveAt(slot, dspOn, hz, 24);
    uint64_t seq = 40;
    uint64_t now = 300000000000ull;
    const int depth = quantap_grid_depth_window_frames(hz);
    const int votes = depth / kPin;
    int left = 0;
    QuantapGridHuntDecision d{};
    for (int i = 0; i < votes && left == 0; ++i) {
        now += (uint64_t)((double)kPin / hz * 1e9);
        QuantapGridHuntSensors s = lockedSoftOff(hz, 24, kPin, ++seq, now, 0);
        if (kind == 0) {
            s.packHz = 176400.0;
        } else if (kind == 1) {
            s.tapHz = kPCMRate44100;
        } else {
            s.hardResidual = 1;
            s.ioprocBadCount = kPin;
            s.ioprocFrames = kPin;
        }
        d = quantap_grid_hunt_on_window(hunt, s);
        if (d.apply != 0 && d.action == quantapGridHuntActionStep) {
            left = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(left, 1);
    const int clocksBefore = quantap_sourcesink_test_clock_count();
    halDrainHunt(&slot);
    // Leave may repark Mix, but must not issue a live DAC SetNominal.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocksBefore);
    shutdownSlot(slot);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_disarm(hunt);
    disableHarness();
}

void testPackMismatchMayLeaveDSPOn() { genuineLeave(1, 0); }

void testTapMismatchMayLeaveDSPOff() { genuineLeave(0, 1); }

void testDenseHardMayLeaveDSPOn() { genuineLeave(1, 2); }

void testSetCrossfeedUpdatesLiveCodeWithoutRebuild() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    LiveSessionSlot live;
    if (!live.claimLive() || live.slot == nullptr) {
        live.release();
        disableHarness();
        return;
    }
    initLockedSlot(*live.slot, 1, kLock44);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
    void* const runBefore = live.slot->hal.dspRun;
    QUANTAP_NATIVE_EXPECT(runBefore != nullptr);

    quantap_source_to_sink_set_crossfeed(2);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->dspLive.crossfeedCode, 2);
    QUANTAP_NATIVE_EXPECT(live.slot->hal.dspRun == runBefore);

    quantap_source_to_sink_set_crossfeed(999);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->dspLive.crossfeedCode, quantap_crossfeed_code_clamp(999));
    QUANTAP_NATIVE_EXPECT(live.slot->hal.dspRun == runBefore);

    quantap_source_to_sink_set_crossfeed(0);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->dspLive.crossfeedCode, 0);
    QUANTAP_NATIVE_EXPECT(live.slot->hal.dspRun == runBefore);

    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
}

void testSessionSettingsEndpointBitsChangeWithoutDSPWidthChangeSkipsRebuild() {
    enableHarness();
    quantap_http_idle_rearm_reset_facts();
    LiveSessionSlot live;
    if (!live.claimLive() || live.slot == nullptr) {
        live.release();
        disableHarness();
        return;
    }
    initLockedSlot(*live.slot, 1, kLock44);
    live.slot->settings.dspOutputBits = 32;
    live.slot->settings.dspOutputCeilingBits = 32;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
    void* const runBefore = live.slot->hal.dspRun;
    QUANTAP_NATIVE_EXPECT(runBefore != nullptr);
    quantap::sourcesink::slotLoopState(live.slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(live.slot).playing = 1;
    quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 0);

    QuantapControlSessionPayload payload = live.slot->settings;
    payload.op = quantapControlSessionSettings;
    payload.endpointBits = 16;
    onSession(&live.control->loop, payload);

    QUANTAP_NATIVE_EXPECT(live.slot->hal.dspRun == runBefore);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->settings.endpointBits, 16);

    quantap_http_idle_rearm_reset_facts();
    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkSameRateScrubSessionTests) {
    testFatScrubToStart96k24DSPOn();
    testFatScrubToStart96k24DSPOff();
    testMidTrackSameRateMatrix();
    testPackMismatchMayLeaveDSPOn();
    testTapMismatchMayLeaveDSPOff();
    testDenseHardMayLeaveDSPOn();
    testSetCrossfeedUpdatesLiveCodeWithoutRebuild();
    testSessionSettingsEndpointBitsChangeWithoutDSPWidthChangeSkipsRebuild();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testSleepBlocksEgressUntilUserStart() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_blocks_egress(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_blocks_egress(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_blocks_egress(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_blocks_egress(1, 1), 1);
}

void testPlayLogEmitsTheFirstLineThenEveryEighth() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_play_log_may_emit(16), 1);
}

void testWakeStaysClosedUntilStartClearsTheStop() {
    quantap::sourcesink::Slot slot{};
    slot.hal.unitRunning = 1;
    slot.facts.lockedHz = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotMayOpenEgress(&slot), 1);

    slot.power.systemAsleep.store(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotMayOpenEgress(&slot), 0);

    // Wake clears sleep. The Stop remains, so egress stays closed.
    slot.power.systemAsleep.store(0);
    slot.power.sleepStop.store(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotMayOpenEgress(&slot), 0);

    slot.cancel.store(1, std::memory_order_release);
    quantap::sourcesink::clearSleepStopForStart(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);

    slot.cancel.store(0, std::memory_order_release);
    quantap::sourcesink::clearSleepStopForStart(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotMayOpenEgress(&slot), 1);
}

void fillControl(QuantapControl* control) {
    for (;;) {
        QuantapControlCommand ping{};
        ping.kind = quantapControlCommandPing;
        if (quantap_control_post(control, &ping) == 0) {
            return;
        }
    }
}

void testFailedPostStopsInline() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot slot{};
    slot.control = control;
    slot.hal.tap = 4;
    slot.busy.store(1);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::slotLoopState(&slot).job = quantap::sourcesink::Job::kStart;
    fillControl(control);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::postStop(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.busy.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(&slot).job), static_cast<int>(quantap::sourcesink::Job::kArmed));

    quantap::sourcesink::Slot waiting{};
    waiting.control = control;
    waiting.waitToken = 9;
    waiting.busy.store(1);
    quantap::sourcesink::slotLoopState(&waiting).playing = 1;
    quantap::sourcesink::slotLoopState(&waiting).job = quantap::sourcesink::Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::postStop(&waiting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(waiting.busy.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(&waiting).job), static_cast<int>(quantap::sourcesink::Job::kStop));
    quantap_control_destroy(control);
}

void testPowerNotifyKeepRequiresBothHalves() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_power_notify_keep(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_power_notify_keep(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_power_notify_keep(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_power_notify_keep(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_wake_clears_stop(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_wake_clears_stop(1), 1);
}

void testPowerNotifyRetriesAfterRegisterFail() {
    quantap_sourcesink_test_power_notify_reset();
    quantap_sourcesink_test_power_notify_force_fail(1);
    quantap_sourcesink_install_system_power_notify();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_installed(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_attempts(), 1);
    quantap_sourcesink_install_system_power_notify();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_installed(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_attempts(), 2);
    quantap_sourcesink_test_power_notify_force_fail(0);
    quantap_sourcesink_install_system_power_notify();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_installed(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_attempts(), 3);
    quantap_sourcesink_install_system_power_notify();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_power_notify_attempts(), 3);
    quantap_sourcesink_test_power_notify_reset();
}

void testWakeClearsSleepStopOnlyAfterTheStopRuns() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot slot{};
    slot.control = control;
    slot.hal.unitRunning = 1;
    slot.facts.lockedHz = kPCMRate48000;
    quantap::sourcesink::noteSystemPower(&slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.systemAsleep.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopPosted.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopRan.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotMayOpenEgress(&slot), 0);

    quantap::sourcesink::noteSystemPower(&slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.systemAsleep.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_sleep_blocks_egress(0, slot.power.sleepStop.load()), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 1), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopRan.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 0);
    quantap_control_destroy(control);
}

void testSleepStopRetriesWhenTheFirstPostMisses() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    fillControl(control);
    quantap::sourcesink::Slot slot{};
    slot.control = control;
    quantap::sourcesink::noteSystemPower(&slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopPosted.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);
    quantap::sourcesink::noteSystemPower(&slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.systemAsleep.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopPosted.load(), 0);

    quantap_control_pump(control, UINT32_MAX);
    quantap::sourcesink::noteSystemPower(&slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopPosted.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopRan.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 1), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopRan.load(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStop.load(), 0);
    quantap_control_destroy(control);
}

void testThreadedSleepStopPostsUnderQueuePressure() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    struct Gate {
        std::atomic<int> entered{0};
        std::atomic<int> release{0};
    } gate;
    auto blocker = [](void* raw) -> int32_t {
        auto* g = static_cast<Gate*>(raw);
        g->entered.store(1, std::memory_order_release);
        while (g->release.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        return 0;
    };
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, blocker, &gate), 1);
    while (gate.entered.load(std::memory_order_acquire) == 0) {
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    fillControl(control);
    quantap::sourcesink::Slot slot{};
    slot.control = control;
    slot.loop = &control->loop;
    std::thread releaser([&gate] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        gate.release.store(1, std::memory_order_release);
    });
    quantap::sourcesink::noteSystemPower(&slot, 1);
    releaser.join();
    QUANTAP_NATIVE_EXPECT_EQ(slot.power.sleepStopPosted.load(), 1);
    quantap_control_destroy(control);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkSleepWakePolicyTests) {
    testSleepBlocksEgressUntilUserStart();
    testPlayLogEmitsTheFirstLineThenEveryEighth();
    testWakeStaysClosedUntilStartClearsTheStop();
    testFailedPostStopsInline();
    testPowerNotifyKeepRequiresBothHalves();
    testPowerNotifyRetriesAfterRegisterFail();
    testWakeClearsSleepStopOnlyAfterTheStopRuns();
    testSleepStopRetriesWhenTheFirstPostMisses();
    testThreadedSleepStopPostsUnderQueuePressure();
}

} // namespace sub_1
