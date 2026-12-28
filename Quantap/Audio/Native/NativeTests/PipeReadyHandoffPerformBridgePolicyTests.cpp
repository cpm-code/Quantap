#include "Control.h"
#include "DACDeadline.h"
#include "HostPipeCommitTestSupport.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "HostPostLockCallbacks.h"
#include "MusicAutomationBridgeRunStub.hpp"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "ReclockState.h"
#include "SourceToSinkInternal.hpp"
#include "NativeTestAssert.hpp"
#include "PipeReadyHandoffSession.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "TrackRateNotify.h"

#include <algorithm>
#include <vector>

namespace {

struct PerformLog {
    std::vector<int32_t> actions;
};

void logPerform(void* ctx, int32_t action) {
    static_cast<PerformLog*>(ctx)->actions.push_back(action);
}

void testPerformHoldSetsOrchestration() {
    quantap_session_orch_reset();
    QuantapPipeReadyHandoffSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostHold), 1);
}

void testPerformMixHuntWaitCause() {
    quantap_session_orch_reset();
    QuantapPipeReadyHandoffSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(
            nullptr, &session, quantapPipeReadyHandoffHostSetMixHuntWait),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
}

void testPerformReenterGatePolicy() {
    quantap_session_orch_reset();
    QuantapPipeReadyHandoffSession session{};
    session.huntPhase = quantapTrackRatePhaseHunting;
    session.streaming = 1;
    session.reenterKind = quantapPipeReadyHandoffReenterPlayZero;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostReenter), 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.holdsUntilLock, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateOpen, 0);
}

void testPerformClearHoldWritesWasHeld() {
    quantap_session_orch_reset();
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldMixHuntWait);
    QuantapPipeReadyHandoffSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostClearHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.wasHeld, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldNone);
}

void testPerformMonitoringFallsThrough() {
    PerformLog log{};
    QuantapHostPipeCommitCallbacks cb{};
    cb.perform = logPerform;
    hostPipeCommitInstall(cb);
    QuantapPipeReadyHandoffSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(&log, &session, quantapPipeReadyHandoffHostMonitoring), 0);
}

void testSampleFillInitialPolicy() {
    quantap_session_orch_reset();
    QuantapPipeReadyHandoffSession session{};
    quantap_pipe_ready_handoff_sample_fill(nullptr, &session, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.holdsReadyUnmute, 0);
}

// Mirrors Swift host sample: first call fills, then sets target.
struct LiveHandoffHost {
    std::vector<int32_t> actions;
    int filled = 0;
};

void liveSample(void* ctx, int32_t kind, void* facts) {
    if (kind != quantapHostSamplePipeReadyHandoff || facts == nullptr) {
        return;
    }
    auto* host = static_cast<LiveHandoffHost*>(ctx);
    auto* session = static_cast<QuantapPipeReadyHandoffSession*>(facts);
    quantap_pipe_ready_handoff_sample_fill(ctx, session, host->filled == 0 ? 1 : 0);
    if (host->filled == 0) {
        session->targetHz = kPCMRate44100;
        session->targetBits = 24;
        session->targetChannels = 2;
    }
    host->filled = 1;
}

void livePerform(void* ctx, int32_t action) { static_cast<LiveHandoffHost*>(ctx)->actions.push_back(action); }

void liveDACSense(void*, const QuantapHostPostLockPipe*, QuantapHostPostLockDACSense* out) {
    *out = QuantapHostPostLockDACSense{};
    out->monitorLive = 1;
}

void testDSPToggleHandoffNeverPlaysFromZero() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    for (int32_t phase : {quantapTrackRatePhasePlaying, quantapTrackRatePhaseHandingOff}) {
        for (int32_t dspOn : {0, 1}) {
            quantap_session_orch_reset();
            quantap_music_automation_test_zero_seek_reset();
            QuantapSessionExecutionPlayBindings path{};
            path.control = control;
            path.isStreaming = 1;
            path.sessionHuntPhase = phase;
            path.lockedHz = kPCMRate44100;
            path.dspUpsampling = dspOn;
            quantap_play_path_publish(&path);
            LiveHandoffHost host{};
            QuantapHostPipeCommitCallbacks cb{};
            cb.sample = liveSample;
            cb.perform = livePerform;
            cb.sessionHostBound = 1;
            cb.postLock.dacSense = liveDACSense;
            hostPipeCommitInstall(cb);
            quantap_pipe_ready_handoff_flow(&host);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_music_automation_test_zero_seek_runs(), 0);
            QUANTAP_NATIVE_EXPECT(
                std::find(host.actions.begin(), host.actions.end(), quantapPipeReadyHandoffHostRestore) !=
                host.actions.end());
            quantap_host_pipe_commit_callbacks_register(nullptr);
            quantap_host_post_lock_register(nullptr);
            quantap_play_path_clear();
        }
    }
    quantap_control_destroy(control);
    quantap_session_orch_reset();
}

using quantap::sourcesink::session_path_test::accepting;
using quantap::sourcesink::session_path_test::disableHarness;
using quantap::sourcesink::session_path_test::enableHarness;
using quantap::sourcesink::session_path_test::initLockedSlot;
using quantap::sourcesink::session_path_test::LiveSessionSlot;
using quantap::sourcesink::session_path_test::lockedEgress;
using quantap::sourcesink::session_path_test::mixMultiplier;
using quantap::sourcesink::session_path_test::shutdownSlot;
using quantap::sourcesink::session_path_test::startLocked;

void dacSenseNotRendering(void*, const QuantapHostPostLockPipe*, QuantapHostPostLockDACSense* out) {
    if (out != nullptr) {
        *out = QuantapHostPostLockDACSense{};
        out->localDACMode = 1;
        out->renderingTarget = 0;
    }
}

void noSleepNs(uint64_t) {}

void publishLiveDAC(LiveSessionSlot& live) {
    QuantapSessionExecutionPlayBindings path{};
    path.control = live.control;
    path.deadline = live.slot->hal.deadline;
    path.hostSession = live.control;
    quantap_play_path_publish(&path);
}

void testAbortRestoreHoldsWhenControlMissing() {
    quantap_session_orch_reset();
    QuantapSessionExecutionPlayBindings path{};
    path.isStreaming = 1;
    path.sessionHuntPhase = quantapTrackRatePhasePlaying;
    quantap_play_path_publish(&path);
    quantap_session_orch_set_reclock_phase(quantapReclockReady);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldMixHuntWait);
    quantap_packed_pipe_abort_restore(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    quantap_play_path_clear();
    quantap_session_orch_reset();
}

void testRestoreHoldsWhenDACBindFails() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        enableHarness();
        LiveSessionSlot live;
        if (!live.claimLive() || live.slot == nullptr) {
            live.release();
            disableHarness();
            return;
        }
        initLockedSlot(*live.slot, 1, locked, mixMultiplier(locked));
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
        live.slot->facts.gridPhase = quantapTrackRatePhasePlaying;
        quantap::sourcesink::slotLoopState(live.slot).playing = 1;
        quantap::sourcesink::publishHuntLock(live.slot);
        QuantapSessionExecutionPlayBindings path{};
        path.control = live.control;
        path.deadline = live.slot->hal.deadline;
        path.hostSession = live.control;
        path.isStreaming = 1;
        path.sessionHuntPhase = quantapTrackRatePhasePlaying;
        quantap_play_path_publish(&path);
        QuantapHostPipeCommitCallbacks cb{};
        cb.sessionHostBound = 1;
        hostPipeCommitInstall(cb);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_restore_run(live.control, 0), 1);
        live.slot->hal.unit = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_restore_run(live.control, 0), 1);
        shutdownSlot(*live.slot);
        live.release();
        disableHarness();
    }
}

void testMonitoringHoldsWhenDACBindFails() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        enableHarness();
        LiveSessionSlot live;
        if (!live.claimLive() || live.slot == nullptr) {
            live.release();
            disableHarness();
            return;
        }
        initLockedSlot(*live.slot, 1, locked, mixMultiplier(locked));
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
        publishLiveDAC(live);
        QuantapHostPipeCommitCallbacks cb{};
        cb.sessionHostBound = 1;
        hostPipeCommitInstall(cb);
        QuantapPipeReadyHandoffSession session{};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_pipe_ready_handoff_perform(
                live.control, &session, quantapPipeReadyHandoffHostMonitoring),
            1);
        live.slot->hal.unit = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_pipe_ready_handoff_perform(
                live.control, &session, quantapPipeReadyHandoffHostMonitoring),
            1);
        shutdownSlot(*live.slot);
        live.release();
        disableHarness();
    }
}

void testGoLiveSkipsTheDACNotRenderingClose() {
    enableHarness();
    quantap_session_orch_reset();
    quantap_play_path_hold_count_reset();
    LiveSessionSlot live;
    if (!live.claimLive() || live.slot == nullptr) {
        live.release();
        disableHarness();
        return;
    }
    initLockedSlot(*live.slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
    live.slot->hal.clientHz = lockedEgress(1);
    live.slot->hal.physicalHz = live.slot->hal.clientHz;
    quantap::sourcesink::musicState(live.slot).liveRateHandoff = 0;
    quantap::sourcesink::musicState(live.slot).listenEgressPolls = 0;
    quantap_dac_deadline_set_egress_accepting(
        live.slot->hal.deadline, 1);
    publishLiveDAC(live);

    QuantapHostPostLock postLock{};
    postLock.dacSense = dacSenseNotRendering;
    quantap_host_post_lock_register(&postLock);
    quantap_host_post_lock_set_sleep(noSleepNs);
    QuantapRestoreFacts restore{};
    int32_t restored = 0;

    QuantapPipeReadyHandoffSession session{};
    session.present = 1;
    session.streaming = 1;
    session.localDACMode = 0;
    session.dacLive = 1;
    session.targetHz = lockedEgress(1);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    quantap_play_path_hold_count_reset();
    quantap_pipe_ready_handoff_flow_presampled(live.control, &session, &restore, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 1);

    session = QuantapPipeReadyHandoffSession{};
    session.present = 1;
    session.streaming = 1;
    session.localDACMode = 0;
    session.dacLive = 1;
    session.targetHz = lockedEgress(1);
    quantap::sourcesink::musicState(live.slot).liveRateHandoff = 1;
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    quantap_play_path_hold_count_reset();
    quantap_pipe_ready_handoff_flow_presampled(live.control, &session, &restore, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 0);

    quantap_host_post_lock_set_sleep(nullptr);
    quantap_host_post_lock_register(nullptr);
    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
    quantap_session_orch_reset();
    quantap_play_path_hold_count_reset();
}

void testPresampledRestoreMarksDidRestoreOnlyAfterSuccess() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        enableHarness();
        LiveSessionSlot live;
        if (!live.claimLive() || live.slot == nullptr) {
            live.release();
            disableHarness();
            return;
        }
        initLockedSlot(*live.slot, 1, locked, mixMultiplier(locked));
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
        live.slot->facts.gridPhase = quantapTrackRatePhasePlaying;
        quantap::sourcesink::slotLoopState(live.slot).playing = 1;
        quantap::sourcesink::publishHuntLock(live.slot);
        QuantapSessionExecutionPlayBindings path{};
        path.control = live.control;
        path.deadline = live.slot->hal.deadline;
        path.hostSession = live.control;
        path.isStreaming = 1;
        path.sessionHuntPhase = quantapTrackRatePhasePlaying;
        quantap_play_path_publish(&path);
        QuantapHostPipeCommitCallbacks cb{};
        cb.sessionHostBound = 1;
        hostPipeCommitInstall(cb);
        QuantapRestoreFacts restore{};
        QuantapPipeReadyHandoffSession session{};
        session.present = 1;
        session.streaming = 1;
        session.gateOpen = 1;
        session.huntPhase = quantapTrackRatePhasePlaying;
        session.targetHz = locked;
        session.targetBits = 24;
        session.targetChannels = 2;
        int32_t restored = 0;
        quantap_pipe_ready_handoff_flow_presampled(live.control, &session, &restore, &restored);
        QUANTAP_NATIVE_EXPECT_EQ(restored, 1);

        live.slot->hal.unit = nullptr;
        session = QuantapPipeReadyHandoffSession{};
        session.present = 1;
        session.streaming = 1;
        session.gateOpen = 1;
        session.huntPhase = quantapTrackRatePhasePlaying;
        session.targetHz = locked;
        session.targetBits = 24;
        session.targetChannels = 2;
        restored = 0;
        quantap_pipe_ready_handoff_flow_presampled(live.control, &session, &restore, &restored);
        QUANTAP_NATIVE_EXPECT_EQ(restored, 1);

        shutdownSlot(*live.slot);
        live.release();
        disableHarness();
        QuantapHostPipeCommitCallbacks none{};
        hostPipeCommitInstall(none);
    }
}

void testPresampledHandoffDoesNotPerform() {
    quantap_play_path_clear();
    PerformLog log{};
    QuantapHostPipeCommitCallbacks cb{};
    cb.perform = logPerform;
    hostPipeCommitInstall(cb);
    QuantapRestoreFacts restore{};
    QuantapPipeReadyHandoffSession monitoring{};
    monitoring.present = 1;
    monitoring.streaming = 0;
    int32_t restored = 1;
    quantap_pipe_ready_handoff_flow_presampled(&log, &monitoring, &restore, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(restored, 0);

    QuantapPipeReadyHandoffSession playZero{};
    playZero.present = 1;
    playZero.streaming = 1;
    playZero.gateOpen = 1;
    playZero.localDACMode = 0;
    playZero.dacLive = 0;
    playZero.targetHz = 0;
    quantap_pipe_ready_handoff_flow_presampled(&log, &playZero, &restore, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(playZero.playZeroDone, 0);
    QuantapHostPipeCommitCallbacks none{};
    hostPipeCommitInstall(none);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PipeReadyHandoffPerformBridgePolicyTests) {
    testPerformHoldSetsOrchestration();
    testPerformMixHuntWaitCause();
    testPerformReenterGatePolicy();
    testPerformClearHoldWritesWasHeld();
    testPerformMonitoringFallsThrough();
    testSampleFillInitialPolicy();
    testDSPToggleHandoffNeverPlaysFromZero();
    testGoLiveSkipsTheDACNotRenderingClose();
    testMonitoringHoldsWhenDACBindFails();
    testRestoreHoldsWhenDACBindFails();
    testAbortRestoreHoldsWhenControlMissing();
    testPresampledHandoffDoesNotPerform();
    testPresampledRestoreMarksDidRestoreOnlyAfterSuccess();
}