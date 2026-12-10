#include "Control.h"
#include "DACDeadline.h"
#include "HostPipeCommitTestSupport.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "HostPostLockCallbacks.h"
#include "MusicAutomationDoorRunStub.hpp"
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
using quantap::sourcesink::session_path_test::shutdownSlot;
using quantap::sourcesink::session_path_test::startLocked;

int32_t pullSession(QuantapPipeReadyHandoffSession* session) {
    return quantap_pipe_ready_handoff_session_step(session);
}

void reachDACNotRendering(QuantapPipeReadyHandoffSession* session) {
    *session = QuantapPipeReadyHandoffSession{};
    session->present = 1;
    session->streaming = 1;
    session->targetHz = kPCMRate44100;
    session->localDACMode = 1;
    session->dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(session), quantapPipeReadyHandoffHostWaitDAC);
    session->dacReady = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(session), quantapPipeReadyHandoffHostRetryEgress);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(session), quantapPipeReadyHandoffHostWaitDAC);
    session->dacReady = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(session), quantapPipeReadyHandoffHostSetMixHuntWait);
}

void publishLiveDAC(LiveSessionSlot& live) {
    QuantapSessionExecutionPlayBindings path{};
    path.control = live.control;
    path.deadline = static_cast<QuantapDACDeadline*>(live.slot->hal.deadline);
    path.hostSession = live.control;
    quantap_play_path_publish(&path);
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
    live.slot->liveRateHandoff = 0;
    live.slot->listenEgressPolls = 0;
    quantap_dac_deadline_set_egress_accepting(
        static_cast<QuantapDACDeadline*>(live.slot->hal.deadline), 1);
    publishLiveDAC(live);
    QuantapPipeReadyHandoffSession session{};
    reachDACNotRendering(&session);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    quantap_play_path_hold_count_reset();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_skip_dac_fail_close(&session, quantapPipeReadyHandoffHostSetMixHuntWait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostSetMixHuntWait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldNone);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&session), quantapPipeReadyHandoffHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeReadyHandoffLogDACNotRendering);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostLog), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 1);

    QuantapPipeReadyHandoffSession flush{};
    flush.present = 1;
    flush.streaming = 1;
    flush.targetHz = kPCMRate44100;
    flush.dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&flush), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&flush), quantapPipeReadyHandoffHostReenter);
    flush.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&flush), quantapPipeReadyHandoffHostPlayZero);
    flush.playZeroDone = 0;
    flush.dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&flush), quantapPipeReadyHandoffHostSetMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_skip_dac_fail_close(&flush, quantapPipeReadyHandoffHostSetMixHuntWait), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &flush, quantapPipeReadyHandoffHostSetMixHuntWait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 1);

    reachDACNotRendering(&session);
    live.slot->liveRateHandoff = 1;
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    quantap_play_path_hold_count_reset();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_skip_dac_fail_close(&session, quantapPipeReadyHandoffHostSetMixHuntWait), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostSetMixHuntWait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(pullSession(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_ready_handoff_perform(nullptr, &session, quantapPipeReadyHandoffHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*live.slot), 0);

    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
    quantap_session_orch_reset();
    quantap_play_path_hold_count_reset();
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

QUANTAP_NATIVE_BELT_VOID(PipeReadyHandoffPerformDoorPolicyTests) {
    testPerformHoldSetsOrchestration();
    testPerformMixHuntWaitCause();
    testPerformReenterGatePolicy();
    testPerformClearHoldWritesWasHeld();
    testPerformMonitoringFallsThrough();
    testSampleFillInitialPolicy();
    testDSPToggleHandoffNeverPlaysFromZero();
    testGoLiveSkipsTheDACNotRenderingClose();
    testPresampledHandoffDoesNotPerform();
}