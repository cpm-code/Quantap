#include "NativeTestAssert.hpp"
#include "HardLeaveCommitExecutionInternal.h"
#include "AudioDeadlineShared.h"
#include "PolicyTablesSourceToSink.h"
#include "FilePlaybackBridge.h"
#include "GridSessionBridge.h"
#include "TrackRateNotify.h"

extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw);
#include "SourceToSinkInternal.hpp"
#include "SourceToSink.h"
#include "Control.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "HardLeaveCommitExecution.h"
#include "PCMFanoutRT.h"
#include <cstring>
#include <vector>
#include "SourceToSinkClockTest.h"
#include "MusicPostLockBridge.h"
#include "QuantapNow.h"
#include "TapDepthBridge.h"
#include <cstdint>
#include "SourceToSinkPostLockPlayFromZeroTestSupport.hpp"
#include "DACDeadline.h"
#include "HTTPIdleRearm.h"
#include "OutputPolicyBridge.h"
#include "SourceToSinkControl.hpp"

namespace sub_0 {
namespace {

void testSilenceOnlyWhenTheBoundOutputIsGone() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_should_silence_missing_output(1, 7, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_should_silence_missing_output(1, 7, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_should_silence_missing_output(0, 7, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_should_silence_missing_output(1, 0, 0), 0);
}

void testMayResumeOnlyOnARealDAC() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_may_resume(1, 42, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_may_resume(0, 42, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_may_resume(1, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_may_resume(1, 42, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_may_resume(1, 42, 0, 1), 0);
}

void testMarkOnlyWhenPlaying() {
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::markDeviceChangeResumeIfPlaying(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 0);

    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::markDeviceChangeResumeIfPlaying(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 1);

    quantap::sourcesink::slotLoopState(&slot).playing = 0;
    quantap::sourcesink::clearDeviceChangeResumeOnStop(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 0);
}

void testUserOrSleepStopClearsResume() {
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::markDeviceChangeResumeIfPlaying(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 1);
    quantap::sourcesink::clearDeviceChangeResumeOnStop(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 0);
}

void testStartClearsResumeUnlessCancel() {
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::markDeviceChangeResumeIfPlaying(&slot);

    slot.cancel.store(1, std::memory_order_release);
    quantap::sourcesink::clearDeviceChangeResumeForStart(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 1);

    slot.cancel.store(0, std::memory_order_release);
    quantap::sourcesink::clearDeviceChangeResumeForStart(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(), 0);
}

void testSleepBlocksResumeEvenIfPending() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_device_change_may_resume(1, 42, 0, quantap_sourcesink_sleep_blocks_egress(0, 1)),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_device_change_may_resume(1, 42, 0, quantap_sourcesink_sleep_blocks_egress(0, 0)),
        1);
}

void testUnplugTearsDownWhenAUHALStopFails(double locked) {
    using namespace quantap::sourcesink::session_path_test;
    enableHarness();
    LiveSessionSlot live;
    QUANTAP_NATIVE_EXPECT(live.claimLive());
    if (live.slot == nullptr) {
        disableHarness();
        return;
    }
    initLockedSlot(*live.slot, 1, locked, mixMultiplier(locked));
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
    quantap::sourcesink::slotLoopState(live.slot).playing = 1;
    live.slot->hal.output = kOut;
    quantap::sourcesink::publishHuntLock(live.slot);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->hal.unitRunning, 1);
    quantap_dac_auhal_test_set_stop_fails(1);
    quantap_sourcesink_silence_bound_output_if_missing();
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->hal.unitRunning, 0);
    QUANTAP_NATIVE_EXPECT(live.slot->hal.unit == nullptr);
    QUANTAP_NATIVE_EXPECT(live.slot->hal.deadline == nullptr);
    quantap_dac_auhal_test_set_stop_fails(0);
    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
}

void fillControlQueue(QuantapControl* control) {
    for (;;) {
        QuantapControlCommand ping{};
        ping.kind = quantapControlCommandPing;
        if (quantap_control_post(control, &ping) == 0) {
            return;
        }
    }
}

void testRejectedDeviceChangePostStillStops() {
    using namespace quantap::sourcesink;
    quantap_source_to_sink_test_clear_slots();
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    if (control == nullptr) {
        return;
    }
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    if (slot == nullptr) {
        quantap_control_destroy(control);
        quantap_source_to_sink_test_clear_slots();
        return;
    }
    quantap::sourcesink::slotLoopState(slot).playing = 1;
    slot->busy.store(1);
    quantap::sourcesink::slotLoopState(slot).job = Job::kStart;
    slot->hal.tap = 4;
    slot->hal.unitRunning = 1;
    fillControlQueue(control);
    quantap_sourcesink_note_device_change_stop();
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(slot).job), static_cast<int>(Job::kArmed));
    QUANTAP_NATIVE_EXPECT_EQ(slot->resumeAfterDeviceChange.load(), 1);
    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();
}

void testIsPlayingFollowsLiveSlotAndQueuedStart() {
    using namespace quantap::sourcesink;
    quantap_source_to_sink_test_clear_slots();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_execution_is_playing(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_execution_is_playing(0), 0);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = control != nullptr ? claim(control) : nullptr;
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    if (slot == nullptr) {
        if (control != nullptr) quantap_control_destroy(control);
        quantap_source_to_sink_test_clear_slots();
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_execution_is_playing(1), 0);

    quantap::sourcesink::setPendingKick(slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 1);
    quantap::sourcesink::setPendingKick(slot, 0);
    quantap::sourcesink::slotLoopState(slot).playing = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_execution_is_playing(0), 1);
    quantap::sourcesink::slotLoopState(slot).playing = 0;
    quantap::sourcesink::slotLoopState(slot).job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 1);
    quantap::sourcesink::slotLoopState(slot).job = Job::kStop;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);

    quantap::sourcesink::slotLoopState(slot).job = Job::kStart;
    quantap::sourcesink::slotLoopState(slot).playing = 1;
    slot->plan.count = 1;
    slot->plan.ops[0] = kStartIngestOpStartRenderer;
    quantap::sourcesink::slotLoopState(slot).opIndex = 0;
    quantap::sourcesink::slotLoopState(slot).opSub = OpSub::kWaiting;
    slot->hal.unitRunning = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);
    slot->facts.lockedHz = kPCMRate44100;
    slot->rateWaits = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 1);
    slot->rateWaits = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);
    slot->plan.blockedWaitSheet = 1;
    quantap::sourcesink::slotLoopState(slot).opSub = OpSub::kEntry;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 0);
    slot->plan.blockedWaitSheet = 0;
    slot->hal.unitRunning = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing(), 1);

    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkDeviceChangeResumeTests) {
    testSilenceOnlyWhenTheBoundOutputIsGone();
    testMayResumeOnlyOnARealDAC();
    testMarkOnlyWhenPlaying();
    testUserOrSleepStopClearsResume();
    testStartClearsResumeUnlessCancel();
    testSleepBlocksResumeEvenIfPending();
    testRejectedDeviceChangePostStillStops();
    testIsPlayingFollowsLiveSlotAndQueuedStart();
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        testUnplugTearsDownWhenAUHALStopFails(kPCMRates[i]);
    }
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

constexpr int kMarkBytes = 256;
constexpr char kIngressMark = 'I';
constexpr char kEgressMark = 'E';
constexpr char kFreshMark = 'F';

struct LiveSlot {
    QuantapControl* control = nullptr;
    Slot* slot = nullptr;
    QuantapFanout* fan = nullptr;

    bool arm(int dspOn, int withHunt, int withFan) {
        quantap_play_path_clear();
        quantap_source_to_sink_test_clear_slots();
        control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QUANTAP_NATIVE_EXPECT(control != nullptr);
        if (control == nullptr) {
            return false;
        }
        slot = claim(control);
        QUANTAP_NATIVE_EXPECT(slot != nullptr);
        if (slot == nullptr) {
            return false;
        }
        initLockedSlot(*slot, dspOn, kLock48, 8);
        slot->hal.ingressRing = halEnsureRing(nullptr);
        QUANTAP_NATIVE_EXPECT(slot->hal.ingressRing != nullptr);
        QUANTAP_NATIVE_EXPECT(slot->hal.egressRing != nullptr);
        QUANTAP_NATIVE_EXPECT(slot->hal.ingressRing != slot->hal.egressRing);
        slot->hal.deadline = quantap_dac_deadline_create();
        QUANTAP_NATIVE_EXPECT(slot->hal.deadline != nullptr);
        if (dspOn != 0) {
            slot->hal.dspRun = quantap_dsp_run_create();
            QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);
        }
        if (withHunt != 0) {
            auto* hunt = quantap_grid_hunt_create();
            QUANTAP_NATIVE_EXPECT(hunt != nullptr);
            slot->hal.hunt = hunt;
            if (hunt != nullptr) {
                quantap_grid_hunt_set_proven_rate(hunt, kLock48);
                quantap_grid_hunt_open_egress(hunt);
                QUANTAP_NATIVE_EXPECT_EQ(audioLockEgressOpened(), 1);
            }
        }
        if (withFan != 0) {
            fan = quantap_fanout_create(slot->hal.ingressRing, slot->hal.egressRing);
            QUANTAP_NATIVE_EXPECT(fan != nullptr);
        }
        return slot != nullptr && slot->hal.ingressRing != nullptr && slot->hal.egressRing != nullptr &&
               slot->hal.deadline != nullptr && (dspOn == 0 || slot->hal.dspRun != nullptr);
    }

    void fill() {
        fillMarker(slot->hal.ingressRing, kIngressMark, kMarkBytes);
        fillMarker(slot->hal.egressRing, kEgressMark, kMarkBytes);
        QUANTAP_NATIVE_EXPECT(ringAvail(slot->hal.ingressRing) >= static_cast<size_t>(kMarkBytes));
        QUANTAP_NATIVE_EXPECT(ringAvail(slot->hal.egressRing) >= static_cast<size_t>(kMarkBytes));
    }

    void expectRingsEmpty() {
        auto* ingress = slot->hal.ingressRing;
        auto* egress = slot->hal.egressRing;
        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(ingress), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(egress), 0);
        std::vector<char> got(static_cast<size_t>(kMarkBytes), 0x5A);
        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_read(ingress, got.data(), kMarkBytes), 0);
        QUANTAP_NATIVE_EXPECT_EQ(got[0], 0x5A);
        std::memset(got.data(), 0x5A, got.size());
        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_read(egress, got.data(), kMarkBytes), 0);
        QUANTAP_NATIVE_EXPECT_EQ(got[0], 0x5A);
        for (char c : got) {
            QUANTAP_NATIVE_EXPECT(c != kEgressMark);
        }
    }

    void teardown() {
        if (fan != nullptr) {
            quantap_fanout_destroy(fan);
            fan = nullptr;
        }
        quantap_source_to_sink_test_clear_slots();
        slot = nullptr;
        if (control != nullptr) {
            quantap_control_destroy(control);
            control = nullptr;
        }
        quantap_play_path_clear();
    }
};

void expectResetRequested(void* run, uint64_t before) {
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    QuantapDSPRunPipelineDiag diag{};
    quantap_dsp_run_pipeline_diag(static_cast<QuantapDSPRun*>(run), &diag);
    QUANTAP_NATIVE_EXPECT(diag.resetRequests > before);
}

uint64_t resetCount(void* run) {
    if (run == nullptr) {
        return 0;
    }
    QuantapDSPRunPipelineDiag diag{};
    quantap_dsp_run_pipeline_diag(static_cast<QuantapDSPRun*>(run), &diag);
    return diag.resetRequests;
}

void testHardLeaveCommitWipeClearsLiveSlotRingsAndResetsDSP() {
    LiveSlot live;
    if (!live.arm(1, 1, 1)) {
        live.teardown();
        return;
    }
    live.fill();
    const uint64_t resets = resetCount(live.slot->hal.dspRun);
    auto* deadline = live.slot->hal.deadline;
    const int prerollBefore = deadline->prerollEpoch.load(std::memory_order_acquire);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_snap_gain(deadline, 1.f);

    QuantapHardLeaveCommitBindings bindings = productionBindings(*live.slot, live.fan);
    quantap_hard_leave_commit_apply_mute(&bindings, "leave");
    quantap_hard_leave_commit_apply_wipe(&bindings, 0);

    live.expectRingsEmpty();
    expectResetRequested(live.slot->hal.dspRun, resets);
    QUANTAP_NATIVE_EXPECT_EQ(audioLockEgressOpened(), 0);
    QUANTAP_NATIVE_EXPECT(deadline->prerollEpoch.load(std::memory_order_acquire) > prerollBefore);
    float gain = 1.f;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(gain == 0.f);
    // Render mute is on transport; UI snap accepting updates on a later callback.
    QUANTAP_NATIVE_EXPECT_EQ(deadline->loadTransport().egressAccepting, 0);
    live.teardown();
}

void testHardLeaveWipeMixLEgressReadIsNotPreLeaveTail() {
    LiveSlot live;
    if (!live.arm(1, 0, 0)) {
        live.teardown();
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->settings.multiplier, 8);
    live.fill();
    QuantapHardLeaveCommitBindings bindings = productionBindings(*live.slot, live.fan);
    QUANTAP_NATIVE_EXPECT(bindings.fanout == nullptr);
    quantap_hard_leave_commit_apply_wipe(&bindings, 0);
    live.expectRingsEmpty();

    fillMarker(live.slot->hal.egressRing, kFreshMark, kMarkBytes);
    std::vector<char> got(static_cast<size_t>(kMarkBytes), 0);
    const int n = (int)quantap_pcm_ring_storage_read(
        live.slot->hal.egressRing, got.data(), kMarkBytes);
    QUANTAP_NATIVE_EXPECT(n > 0);
    QUANTAP_NATIVE_EXPECT_EQ(got[0], kFreshMark);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT(got[static_cast<size_t>(i)] != kEgressMark);
    }
    live.teardown();
}

void assertBarrierClearsSlot(int withFan) {
    LiveSlot live;
    if (!live.arm(1, 0, withFan)) {
        live.teardown();
        return;
    }
    live.fill();
    const uint64_t resets = resetCount(live.slot->hal.dspRun);
    QuantapHardLeaveCommitBindings bindings = productionBindings(*live.slot, live.fan);
    if (withFan != 0) {
        QUANTAP_NATIVE_EXPECT(bindings.fanout != nullptr);
    } else {
        QUANTAP_NATIVE_EXPECT(bindings.fanout == nullptr);
    }
    quantap_session_execution_wipe_hunt_egress_rings(&bindings);
    live.expectRingsEmpty();
    expectResetRequested(live.slot->hal.dspRun, resets);
    live.teardown();
}

void testBarrierWipeClearsSourceToSinkRingsWhenBindingIngressNil() {
    assertBarrierClearsSlot(1);
    assertBarrierClearsSlot(0);
}

void testHardLeaveWipeBridgeClearsSourceToSinkSlotRings() {
    LiveSlot live;
    if (!live.arm(1, 0, 1)) {
        live.teardown();
        return;
    }
    live.fill();
    QuantapHardLeaveCommitBindings bindings = productionBindings(*live.slot, live.fan);
    quantap_hard_leave_commit_apply_wipe(&bindings, 0);
    live.expectRingsEmpty();
    live.teardown();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkHardLeaveWipeBeltPolicyTests) {
    testHardLeaveCommitWipeClearsLiveSlotRingsAndResetsDSP();
    testHardLeaveWipeMixLEgressReadIsNotPreLeaveTail();
    testBarrierWipeClearsSourceToSinkRingsWhenBindingIngressNil();
    testHardLeaveWipeBridgeClearsSourceToSinkSlotRings();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void testListenActionRows() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 0, 0.0, 1, 1, 0), quantapListenHoldMuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 1, 0.0, 1, 1, 0), quantapListenHoldMuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 0, kPCMRate48000, 1, 1, 0), quantapListenHoldMuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 0, kPCMRate44100, 1, 1, 1), quantapListenGoLive);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 0, kPCMRate44100, 1, 1, 0), quantapListenGoLive);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 0, kPCMRate44100, 0, 1, 1), quantapListenRestampOutput);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 1, 0.0, 1, 1, 1), quantapListenHoldMutedRetry);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 1, kPCMRate44100, 1, 1, 1), quantapListenHoldMutedRetry);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 1, kPCMRate44100, 1, 1, 1), quantapListenHoldMutedRetry);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 0, kPCMRate48000, 1, 1, 1), quantapListenHoldMutedRetry);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 0, 0.0, 1, 1, 1), quantapListenGoLiveAfterStart);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 1, 0.0, 0, 1, 1), quantapListenHoldMuted);
    // Measured 44.1 kHz tap cadence within ±2% jitter must not fail live-floor and trigger false hold-muted.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_start_may_unmute(1, 0, 44084.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 0, 44084.0, 1, 1, 1), quantapListenGoLive);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_start_may_unmute(1, 0, 43000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(1, 0, 43000.0, 1, 1, 1), quantapListenHoldMutedRetry);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_action(0, 0, 31603.0, 1, 1, 1), quantapListenHoldMutedRetry);
}

void testListenActionMatrix() {
    const double rates[] = {0, 7999, 8000, kPCMRate44100, kPCMRate48000, kPCMRate96000};
    for (int match = 0; match <= 1; ++match) {
        for (int lost = 0; lost <= 1; ++lost) {
            for (double hz : rates) {
                for (int dac = 0; dac <= 1; ++dac) {
                    for (int reclock = 0; reclock <= 1; ++reclock) {
                        for (int playing = 0; playing <= 1; ++playing) {
                            const int base = quantap_listen_start_action(match, lost, hz, dac, reclock);
                            const int got = quantap_listen_action(match, lost, hz, dac, reclock, playing);
                            int want = base;
                            if (base == quantapListenHoldMuted && playing != 0 && dac != 0) {
                                want = lost == 0 && hz <= 0 ? quantapListenGoLiveAfterStart
                                                            : quantapListenHoldMutedRetry;
                            }
                            QUANTAP_NATIVE_EXPECT_EQ(got, want);
                        }
                    }
                }
            }
        }
    }
}

int listenAccepting(int playing, uint64_t word) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, kLock44, kL);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).playing = playing;
    primeEgress(slot);
    slot.hal.cadenceWord = word;
    halListen(&slot);
    const int got = accepting(slot);
    shutdownSlot(slot);
    disableHarness();
    return got;
}

void testHALListenHoldsLostOrMismatched() {
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(0, cadenceWordFor(0, 1)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(0, cadenceWordFor(kLock48, 0)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(0, cadenceWordFor(kLock44, 0)), 1);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(1, cadenceWordFor(kLock44, 0)), 1);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(1, cadenceWordFor(0, 1)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(1, cadenceWordFor(kLock48, 0)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(listenAccepting(1, cadenceWordFor(0, 0)), 1);
}

int readMatches(double parkHz, double measuredHz, int lost) {
    Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).parkHz = parkHz;
    publishCadence(slot, measuredHz, lost);
    halReadCadence(&slot);
    return slot.facts.cadenceMatches;
}

void testHALReadCadenceUsesSharedTolerance() {
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, kLock48, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 48960.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 47040.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 48961.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 47039.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 48960.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(kLock48, 0.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(readMatches(0.0, kLock48, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        readMatches(kLock48, 48960.0, 0),
        quantap_tap_cadence_window_matches_wanted(48960.0, kLock48, 0));
}

void testSourceToSinkSeekPlaysFromZero() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 0, kLock44, kL);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    // Start re-reads the (unpublished) cadence word; restore matched facts.
    slot.facts.cadenceMatches = 1;
    slot.facts.cadenceLost = 0;
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 1;
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    disableHarness();
    quantap_now_test_enable(0);
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkListenOwnerPolicyTests) {
    testListenActionRows();
    testListenActionMatrix();
    testHALListenHoldsLostOrMismatched();
    testHALReadCadenceUsesSharedTolerance();
    testSourceToSinkSeekPlaysFromZero();
}

} // namespace sub_2

namespace sub_3 {
namespace listen_post_lock_restart_test {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::sourcesink::post_lock_play_from_zero_test;

void testListenHoldsPolicyRows() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantapPlayFromZeroCauseHuntFoundRate, 0, 0, 0),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantapPlayFromZeroCauseHuntFoundRate, 0, 1, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(0, 1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(0, 1, 1, 1), 1);
}

void testListenStaysMutedAfterScrubReArmsOpeningFill() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 0, 0.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 0);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 1);
    primeEgress(slot);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantap::sourcesink::musicState(&slot).playFromZeroCause, quantap::sourcesink::musicState(&slot).postLockSpliceStep, slotKeepsOpeningFill(&slot),
            quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe),
        1);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    if (auto* deadline = slot.hal.deadline) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_music_post_lock_set_restart_paused(0);
    finishSlot(slot);
}

void testListenGoesLiveWhenNoRestartIsPending() {
    quantap_music_post_lock_set_restart_paused(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseNone;
    quantap::sourcesink::musicState(&slot).postLockSpliceStep = 0;
    primeEgress(slot);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    if (auto* deadline = slot.hal.deadline) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantap::sourcesink::musicState(&slot).playFromZeroCause, quantap::sourcesink::musicState(&slot).postLockSpliceStep, slotKeepsOpeningFill(&slot),
            quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe),
        0);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    finishSlot(slot);
}

void testListenStaysLiveForKeptFillWithoutSplice() {
    Slot slot{};
    prepareSeekSlot(slot, 1);
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    primeEgress(slot);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    if (auto* deadline = slot.hal.deadline) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantap::sourcesink::musicState(&slot).playFromZeroCause, quantap::sourcesink::musicState(&slot).postLockSpliceStep, slotKeepsOpeningFill(&slot),
            quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe),
        0);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    finishSlot(slot);
}

void testSlotIsPlayingWaitTapDSPAndUnplugRecoveryConsume() {
    LiveSessionSlot live;
    QUANTAP_NATIVE_EXPECT(live.claimLive());
    if (live.slot == nullptr || live.control == nullptr) {
        live.release();
        return;
    }
    quantap::sourcesink::slotLoopState(live.slot).job = Job::kStart;
    live.slot->hal.unitRunning = 0;
    quantap::sourcesink::slotLoopState(live.slot).opSub = OpSub::kWaiting;
    quantap::sourcesink::slotLoopState(live.slot).opIndex = 0;
    live.slot->plan.count = 1;
    live.slot->plan.ops[0] = kStartIngestOpWaitTapDSP;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(live.control), 0);
    quantap::sourcesink::slotLoopState(live.slot).opSub = OpSub::kEntry;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(live.control), 1);

    live.slot->unplugRecoveryDevice = 777;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_unplug_recovery_device(), 777u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_unplug_recovery_device(), 0u);
    live.release();
}

void testReopenLocalDACWhenReturningFromRemoteRendererNoMonitor() {
    LiveSessionSlot live;
    QUANTAP_NATIVE_EXPECT(live.claimLive());
    if (live.slot == nullptr || live.control == nullptr) {
        live.release();
        return;
    }
    constexpr uint32_t kDAC = 117u;
    quantap::sourcesink::slotLoopState(live.slot).playing = 1;
    quantap::sourcesink::slotLoopState(live.slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(live.slot).pendingMonitor = 0;
    live.slot->settings.outputDevice = kDAC;
    live.slot->hal.unit = nullptr;
    live.slot->hal.deadline = nullptr;
    live.slot->hal.unitDevice = 0;

    quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 0);
    QuantapControlSessionPayload payload{};
    payload.op = quantapControlSessionSettings;
    payload.outputDevice = kDAC;
    quantap::sourcesink::onSession(&live.control->loop, payload);

    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotPendingKick(live.slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(live.slot).job), static_cast<int>(Job::kStop));

    quantap_http_idle_rearm_reset_facts();
    live.release();
}

void testFileUpstreamDeviceChangeMarksResumeAndSleepStopsWithoutMusicJob() {
    LiveSessionSlot live;
    QUANTAP_NATIVE_EXPECT(live.claimLive());
    if (live.slot == nullptr || live.control == nullptr) {
        live.release();
        return;
    }
    live.slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
    live.slot->facts.gridPhase = quantapTrackRatePhaseIdle;
    slotLoopState(live.slot).playing = 1;
    slotLoopState(live.slot).job = Job::kIdle;
    updatePublishedState(live.slot, [](PublishedSlotState& s) {
        s.gridPhase = quantapTrackRatePhaseIdle;
        s.slotPlaying = 1;
    });

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 1);

    noteDeviceChangeStop(live.slot);
    QUANTAP_NATIVE_EXPECT_EQ(slotLoopState(live.slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->resumeAfterDeviceChange.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_device_change_should_resume(117u, 0), 1);

    slotLoopState(live.slot).playing = 1;
    slotLoopState(live.slot).job = Job::kIdle;
    updatePublishedState(live.slot, [](PublishedSlotState& s) { s.slotPlaying = 1; });
    live.slot->power.enterSleep();
    (void)quantap_sourcesink_sleep_stop_entry(live.slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(live.slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(live.slot->resumeAfterDeviceChange.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(live.slot).job), static_cast<int>(Job::kIdle));
    live.slot->power.beginWake();
    live.slot->power.clearSleepStop();

    live.slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kMusicTap), std::memory_order_release);
    live.release();
}

} // namespace listen_post_lock_restart_test

QUANTAP_NATIVE_TEST_VOID(SourceToSinkListenPostLockRestartTests) {
    listen_post_lock_restart_test::testListenHoldsPolicyRows();
    listen_post_lock_restart_test::testListenStaysMutedAfterScrubReArmsOpeningFill();
    listen_post_lock_restart_test::testListenGoesLiveWhenNoRestartIsPending();
    listen_post_lock_restart_test::testListenStaysLiveForKeptFillWithoutSplice();
    listen_post_lock_restart_test::testSlotIsPlayingWaitTapDSPAndUnplugRecoveryConsume();
    listen_post_lock_restart_test::testReopenLocalDACWhenReturningFromRemoteRendererNoMonitor();
    listen_post_lock_restart_test::testFileUpstreamDeviceChangeMarksResumeAndSleepStopsWithoutMusicJob();
}

} // namespace sub_3
