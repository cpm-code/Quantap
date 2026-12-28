#include "EgressRateBridge.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "HardLeaveBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "DSPMultiplierSession.h"
#include <pthread.h>
#include "HostPostLockCallbacks.h"
#include "KeepLeaveBridge.h"
#include "MusicPostLockBridge.h"
#include "MusicRateSeedBridge.h"
#include "NativeTestAssert.hpp"
#include "PipeModeBridge.h"
#include "PipeReadyHandoffSession.h"
#include "ReclockState.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionInternal.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunContext.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRun.h"
#include "SessionOrchestrationState.h"
#include "SourceToSink.h"
#include "TrackRateNotify.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "HuntPackParkState.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "SessionExecutionRunHandleTestSupport.hpp"
#include "GridHuntPlayExecutionBridge.h"
#include "GridHuntListen.h"
#include "GridHuntMixExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "PolicyTables.h"
#include "GridProveApplyExecutionBridge.h"
#include "LocalDACProgramTest.h"
#include "MixPlaybackBridge.h"
#include "PCMFanoutRT.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "HostPipeCommitTestSupport.hpp"
#include "PipeCommitSession.h"
#include "PipeModeHopSession.h"
#include <cstring>

namespace sub_0 {
namespace {

void testBoundOffMainHopSampleUsesPublishedFacts() {
    QuantapPipeModeHopLiveSampleIn live{};
    live.wantOn = 1;
    live.sessionOn = 0;
    live.pipeMode = 2;
    live.streaming = 1;
    quantap_host_pipe_publish_pipe_mode_hop(&live, "off-main hop");

    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void* ctx, int32_t kind, void*) {
        static_cast<HostPipeCommitTestLog*>(ctx)->samples.push_back(kind);
    };
    cb.perform = hostPipeCommitLogPerform;
    quantap_host_pipe_commit_callbacks_register(&cb);

    QuantapPipeModeHopSession session{};
    std::thread worker([&] { quantap_host_sample(&log, quantapHostSamplePipeModeHop, &session); });
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(log.samples.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(session.wantOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.sessionOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeMode, 2);
    QUANTAP_NATIVE_EXPECT_EQ(session.streaming, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(session.reason, "off-main hop") == 0);

    quantap_host_pipe_publish_pipe_mode_hop(nullptr, nullptr);
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testBoundOffMainPerformWaitsForMainDrain() {
    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.perform = hostPipeCommitLogPerform;
    quantap_host_pipe_commit_callbacks_register(&cb);

    const int32_t actions[] = {
        quantapPipeCommitHostApplyEffect,
        quantapDSPMultiplierHostApplyEffect,
    };
    std::thread worker([&] {
        for (int32_t action : actions) {
            quantap_host_perform(&log, action);
        }
    });
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);

    quantap_host_pipe_drain_pending_performs();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 2u);
    if (log.actions.size() == 2u) {
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], actions[0]);
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[1], actions[1]);
    }

    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testMainDrainKeepsWorkerBoundEffect() {
    struct Overlap {
        std::mutex mu;
        std::condition_variable cv;
        std::atomic<int> mainBound{0};
        std::atomic<int> workerQueued{0};
        uint32_t mainSeen = 0;
        uint32_t drained = 0;
    };
    static Overlap overlap;
    overlap.mainBound.store(0, std::memory_order_relaxed);
    overlap.workerQueued.store(0, std::memory_order_relaxed);
    overlap.mainSeen = 0;
    overlap.drained = 0;

    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.perform = [](void* ctx, int32_t action) {
        hostPipeCommitLogPerform(ctx, action);
        const QuantapHostEffect* effect = quantap_host_pipe_bound_effect();
        if (pthread_main_np() != 0 && overlap.mainBound.load(std::memory_order_acquire) == 0) {
            std::unique_lock<std::mutex> lock(overlap.mu);
            overlap.mainBound.store(1, std::memory_order_release);
            overlap.cv.notify_all();
            overlap.cv.wait(lock, [] {
                return overlap.workerQueued.load(std::memory_order_acquire) != 0;
            });
            effect = quantap_host_pipe_bound_effect();
            overlap.mainSeen = effect != nullptr ? effect->duties : 0;
            return;
        }
        overlap.drained = effect != nullptr ? effect->duties : 0;
    };
    quantap_host_pipe_commit_callbacks_register(&cb);

    std::thread worker([&] {
        {
            std::unique_lock<std::mutex> lock(overlap.mu);
            overlap.cv.wait(lock, [] {
                return overlap.mainBound.load(std::memory_order_acquire) != 0;
            });
        }
        QuantapHostEffect workerEffect{};
        workerEffect.duties = 22;
        quantap_host_perform_effect(&log, quantapDSPMultiplierHostApplyEffect, &workerEffect);
        {
            std::lock_guard<std::mutex> lock(overlap.mu);
            overlap.workerQueued.store(1, std::memory_order_release);
            overlap.cv.notify_all();
        }
    });

    QuantapHostEffect mainEffect{};
    mainEffect.duties = 11;
    quantap_host_perform_effect(&log, quantapPipeCommitHostApplyEffect, &mainEffect);
    QUANTAP_NATIVE_EXPECT_EQ(overlap.mainSeen, 11u);

    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    quantap_host_pipe_drain_pending_performs();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 2u);
    QUANTAP_NATIVE_EXPECT_EQ(overlap.drained, 22u);

    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testPostLockSenseDACAndPresampledFlows() {
    quantap_host_post_lock_register(nullptr);
    quantap_host_post_lock_publish_mode(1, 0);
    QuantapHostPostLockDACSense sense{};
    QuantapHostPostLockPipe pipe{kPCMRate48000, 24, 2};
    quantap_host_post_lock_sense_dac(nullptr, nullptr, nullptr);
    quantap_host_post_lock_sense_dac(nullptr, &pipe, &sense);
    QUANTAP_NATIVE_EXPECT_EQ(sense.localDACMode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(sense.monitorLive, 0);

    quantap_host_post_lock_publish_mode(0, 1);
    quantap_host_post_lock_sense_dac(nullptr, nullptr, &sense);
    QUANTAP_NATIVE_EXPECT_EQ(sense.localDACMode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(sense.monitorLive, 1);
    quantap_host_post_lock_publish_mode(0, 0);

    int32_t restored = 1;
    quantap_pipe_ready_handoff_flow_presampled(nullptr, nullptr, nullptr, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(restored, 0);

    QuantapPipeReadyHandoffSession handoff{};
    handoff.present = 0;
    QuantapRestoreFacts restore{};
    HostPipeCommitTestLog dummyCtx{};
    quantap_pipe_ready_handoff_flow_presampled(&dummyCtx, &handoff, &restore, &restored);
    QUANTAP_NATIVE_EXPECT_EQ(restored, 0);

    quantap_egress_run_presampled(nullptr, quantapEgressReasonPipeReadyOff, kPCMRate48000, 24, 2, 0);
    quantap_egress_run_presampled(&dummyCtx, quantapEgressReasonPipeReadyOff, 0.0, 24, 2, 0);
    quantap_egress_run_presampled(&dummyCtx, quantapEgressReasonPipeReadyOff, kPCMRate48000, 24, 2, 0);
}

void testControlStateInitializersResetSentinels() {
    quantap_session_hard_leave_state_init(nullptr);
    quantap_session_keep_notify_state_init(nullptr);
    quantap_session_prove_state_init(nullptr);
    quantap_session_play_exec_state_init(nullptr);

    QuantapSessionExecutionHardLeaveState hardLeave{};
    hardLeave.commitWalkRequested = 1;
    quantap_session_hard_leave_state_init(&hardLeave);
    QUANTAP_NATIVE_EXPECT_EQ(hardLeave.commitWalkRequested, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hardLeave.armReasonCode, 0);

    QuantapSessionExecutionKeepNotifyState keep{};
    quantap_session_keep_notify_state_init(&keep);
    QUANTAP_NATIVE_EXPECT_EQ(keep.deferPendingOpen, -1);
    QUANTAP_NATIVE_EXPECT_EQ(keep.clearMixHuntWaitHold, 0);

    QuantapSessionExecutionProveState prove{};
    prove.tapGridProve = 1;
    quantap_session_prove_state_init(&prove);
    QUANTAP_NATIVE_EXPECT_EQ(prove.tapGridProve, -1);
    QUANTAP_NATIVE_EXPECT_EQ(prove.gridProveStateCode, -1);
    QUANTAP_NATIVE_EXPECT_EQ(prove.keepNotify.deferPendingOpen, -1);
    QUANTAP_NATIVE_EXPECT_EQ(prove.scrubSeekPending, -1);

    QuantapSessionExecutionPlayExecState play{};
    play.lockedHz = kPCMRate48000;
    play.musicLockAction = quantapMusicLockBuffer;
    quantap_session_play_exec_state_init(&play);
    QUANTAP_NATIVE_EXPECT_EQ(play.lockedHz == -1.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.gridHuntPhaseCode, -1);
}

void testPipeModeStepEffectResolvePointAndSnapshot() {
    quantap_session_pipe_mode_step_effect_init(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_has_pending_work(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_resolve_point(nullptr), 0);

    QuantapSessionExecutionPipeModeStepEffect effect{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_resolve_point(&effect), 0);
    effect.pendingPoint = quantapPipeModeExecPointConfigure;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_resolve_point(&effect), quantapPipeModeExecPointConfigure);
    quantap_session_pipe_mode_step_effect_init(&effect);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_has_pending_work(&effect), 0);
    effect.pendingStep = quantapPipeModeExecStepMute;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_has_pending_work(&effect), 1);

    quantap_session_orch_reset();
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldMixHuntWait);
    quantap_session_orch_set_reclock_phase(quantapReclockReclocking);
    QuantapSessionExecutionRunHandle* handle = quantap_session_execution_run_handle_create();
    QuantapPipeModeExecutionPlan plan{};
    plan.wantsOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_begin(
            handle, quantapSessionExecutionPlanPipeMode, 0, &plan,
            static_cast<uint32_t>(sizeof(plan))),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(handle), quantapSessionExecRunStopped);
    QuantapSessionExecutionRunShared* shared = quantap_session_execution_run_handle_shared(handle);
    QUANTAP_NATIVE_EXPECT_EQ(shared->pipeModeEffect.pendingStep, -1);
    QUANTAP_NATIVE_EXPECT_EQ(shared->snapshot.hasOrchestration, 1);
    QUANTAP_NATIVE_EXPECT_EQ(shared->snapshot.holdCause, quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(shared->snapshot.reclockPhase, quantapReclockReclocking);
    quantap_session_execution_run_handle_destroy(handle);
    quantap_session_orch_reset();
}

void testHuntEgressFlagsAreWorkerThreadSafe() {
    quantap_session_orch_reset();
    int32_t pendingObserved = -1;
    int32_t dspObserved = -1;

    std::thread worker([&]() {
        quantap_hunt_egress_set_pending_open(1);
        quantap_hunt_egress_set_dsp_gate_flushed(1);
        pendingObserved = quantap_hunt_egress_pending_open();
        dspObserved = quantap_hunt_egress_dsp_gate_flushed();

        QuantapSessionExecutionHuntStepGateState gate{};
        quantap_session_execution_commit_hunt_step_gate_session(&gate);

        QuantapSessionExecutionKeepNotifyState keep{};
        quantap_session_keep_notify_state_init(&keep);
        keep.clearKeepEgressPending = 1;
        quantap_session_execution_commit_keep_notify_session_stamps(&keep);
        quantap_hunt_egress_set_dsp_gate_flushed(0);
    });
    worker.join();

    QUANTAP_NATIVE_EXPECT_EQ(pendingObserved, 1);
    QUANTAP_NATIVE_EXPECT_EQ(dspObserved, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_pending_open(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_dsp_gate_flushed(), 0);
    quantap_session_orch_reset();
}

void testPlayExecControlPrefersHostSessionTokenForDSPMultiplier() {
    static void* sObservedSampleCtx = nullptr;
    sObservedSampleCtx = nullptr;

    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void* ctx, int32_t, void*) {
        sObservedSampleCtx = ctx;
    };
    cb.perform = [](void*, int32_t) {};
    quantap_host_pipe_commit_callbacks_register(&cb);

    int reclockDummy = 11;
    int hostSessionDummy = 22;
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.ctx = &reclockDummy;
    bindings.hostSession = &hostSessionDummy;
    quantap_play_path_publish(&bindings);

    QuantapSessionExecutionPlayExecState play{};
    quantap_session_play_exec_state_init(&play);
    play.rememberMusicHz = 96000.0;
    play.rememberMusicBits = 24;
    quantap_session_execution_apply_play_exec_control(&play, &bindings);

    QUANTAP_NATIVE_EXPECT(sObservedSampleCtx == &hostSessionDummy);

    quantap_play_path_clear();
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testReopenStartsFanoutOnlyWhenDACCanAccept() {
    using namespace quantap::sourcesink::session_path_test;
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        const double held = quantap_hal_rate_matches(locked, kPCMRate44100) != 0 ? kPCMRate48000
                                                                                 : kPCMRate44100;
        enableHarness();
        LiveSessionSlot live;
        if (!live.claimLive()) {
            disableHarness();
            return;
        }
        initLockedSlot(*live.slot, 0, locked, mixMultiplier(locked));
        live.slot->control = live.control;
        quantap_local_dac_program_test_set_physical_follows_nominal(0);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        QuantapFanout* fan = quantap_fanout_create(nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(fan != nullptr);
        if (fan == nullptr) {
            live.release();
            disableHarness();
            return;
        }
        quantap_fanout_stop(fan);
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.fanout = fan;
        bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
        quantap_session_execution_reopen_downstream_play_path(&bindings, 0, "lag");
        QUANTAP_NATIVE_EXPECT_EQ(quantap_fanout_is_running(fan), 1);
        quantap_local_dac_program_test_set_physical(1, locked, 24);
        quantap_session_execution_reopen_downstream_play_path(&bindings, 0, "caught-up");
        QUANTAP_NATIVE_EXPECT_EQ(quantap_fanout_is_running(fan), 1);
        quantap_fanout_stop(fan);
        quantap_fanout_destroy(fan);
        live.release();
        disableHarness();
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SessionExecutionControlStatePolicyTests) {
    testPostLockSenseDACAndPresampledFlows();
    testBoundOffMainHopSampleUsesPublishedFacts();
    testBoundOffMainPerformWaitsForMainDrain();
    testMainDrainKeepsWorkerBoundEffect();
    testControlStateInitializersResetSentinels();
    testPipeModeStepEffectResolvePointAndSnapshot();
    testHuntEgressFlagsAreWorkerThreadSafe();
    testPlayExecControlPrefersHostSessionTokenForDSPMultiplier();
    testReopenStartsFanoutOnlyWhenDACCanAccept();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testJobSpawnRunSkipsSpawnOpsWhenSourceToSink() {
    QuantapGridHuntJobSpawnExecutionPlan plan{};
    plan.count = 3;
    plan.ops[0] = quantapGridHuntJobSpawnOpInvalidate;
    plan.ops[1] = quantapGridHuntJobSpawnOpMintEpoch;
    plan.ops[2] = quantapGridHuntJobSpawnOpSpawnTask;
    quantap_session_execution_run_job_spawn(&plan, nullptr);
    plan.count = 1;
    plan.ops[0] = quantapGridHuntJobSpawnOpSetParkInFlight;
    QuantapSessionExecutionRunContext ctx{};
    quantap_session_execution_run_job_spawn(&plan, &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.gridHuntParkJobInFlight, 1);
}

void testLiveRunContextPublishClear() {
    QuantapSessionExecutionRunContext ctx{};
    quantap_session_execution_run_context_publish_live(&ctx);
    quantap_session_execution_run_context_clear_live(&ctx);
    QuantapSessionExecutionRunContext other{};
    other.gridHuntParkJobInFlight = 1;
    quantap_session_execution_run_context_publish_live(&other);
    quantap_session_execution_note_grid_hunt_park_job_ended();
    QUANTAP_NATIVE_EXPECT_EQ(other.gridHuntParkJobInFlight, 0);
    quantap_session_execution_run_context_clear_live(&other);

    // Nested publish/clear restores the outer live context without touching the cleared inner frame.
    QuantapSessionExecutionRunContext outer{};
    QuantapSessionExecutionRunContext inner{};
    outer.gridHuntParkJobInFlight = 1;
    inner.gridHuntParkJobInFlight = 1;
    quantap_session_execution_run_context_publish_live(&outer);
    quantap_session_execution_run_context_publish_live(&inner);
    quantap_session_execution_run_context_clear_live(&inner);
    quantap_session_execution_note_grid_hunt_park_job_ended();
    QUANTAP_NATIVE_EXPECT_EQ(outer.gridHuntParkJobInFlight, 0);
    QUANTAP_NATIVE_EXPECT_EQ(inner.gridHuntParkJobInFlight, 1);

    // Out-of-order clear removes outer while inner stays active; nullptr publish clears stack.
    outer.gridHuntParkJobInFlight = 1;
    quantap_session_execution_run_context_publish_live(&inner);
    quantap_session_execution_run_context_clear_live(&outer);
    quantap_session_execution_note_grid_hunt_park_job_ended();
    QUANTAP_NATIVE_EXPECT_EQ(inner.gridHuntParkJobInFlight, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outer.gridHuntParkJobInFlight, 1);
    quantap_session_execution_run_context_publish_live(nullptr);
    inner.gridHuntParkJobInFlight = 1;
    quantap_session_execution_note_grid_hunt_park_job_ended();
    QUANTAP_NATIVE_EXPECT_EQ(inner.gridHuntParkJobInFlight, 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SessionExecutionRunContextLiveBridgePolicyTests) {
    testJobSpawnRunSkipsSpawnOpsWhenSourceToSink();
    testLiveRunContextPublishClear();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testBeginRejectsWrongPlanOrKind() {
    HandleOwner owner;
    QUANTAP_NATIVE_EXPECT(owner.handle != nullptr);
    QuantapGridHuntApplyWakePlan wake{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_begin(
            owner.handle, quantapSessionExecutionPlanGridHuntApplyWake, 0, &wake, 1),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanApplyOutcome, wake), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_begin(owner.handle, 999, 0, &wake, sizeof(wake)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunStopped);
}

void testApplyWakeFinishesWithoutTransport() {
    HandleOwner owner;
    QuantapGridHuntApplyWakePlan wake{};
    wake.count = 1;
    wake.ops[0] = quantapGridHuntApplyWakeOpTickProveRelease;
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanGridHuntApplyWake, wake), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunStopped);
}

void testApplyWakeHALIsNoopWithoutYield() {
    QuantapSessionExecutionResume resume{};
    QuantapSessionExecutionRunContext ctx{};
    ctx.resume = &resume;
    quantap_session_execution_hal_grid_hunt_apply_wake(quantapGridHuntApplyWakeOpTickProveRelease, &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(resume.yielded, 0);
}

void testJobSpawnPlanFinishesWithoutTransport() {
    resetOrchAndSourceToSinkSlots();
    HandleOwner owner;
    QuantapGridHuntJobSpawnExecutionPlan spawn{};
    quantap_grid_hunt_job_spawn_execution_plan(
        quantapGridHuntJobKindStep, 0, 0, 1, 0, 0, kPCMRate48000, 5, &spawn);
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanJobSpawn, spawn, 5), 1);
    bindPlayEpoch(owner, 5);
    expectHandleStepFinished(owner);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, -1);
}

void testHardLeaveCommitHandleRequiresReason() {
    HandleOwner owner;
    QuantapHardLeaveCommitExecutionPlan plan{};
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanHardLeaveCommit, plan), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunStopped);
}

void testHardLeaveCommitHandleFinishesWhenReasonBound() {
    HandleOwner owner;
    QuantapHardLeaveCommitExecutionPlan plan{};
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanHardLeaveCommit, plan), 1);
    quantap_session_execution_run_shared_bind_hard_leave_reason(owner.shared(), "hold elapsed");
    expectHandleStepFinished(owner);
}

void testGridProveApplyHandlePreservesBoundFactsAcrossBegin() {
    HandleOwner owner;
    QuantapGridProveApplyExecutionPlan plan{};
    plan.releaseFromKeep = 1;
    plan.useGaplessPreFence = 1;
    quantap_session_execution_run_shared_bind_grid_prove_facts(owner.shared(), 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanGridProveApply, plan), 1);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->gridProveRunInputs.softKeep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->gridProveRunInputs.gapless, 1);
    expectHandleStepFinished(owner);
}

void testGridProveApplyRunInputsSoftKeep() {
    QuantapGridProveApplyExecutionPlan plan{};
    plan.releaseFromKeep = 1;
    QuantapGridProveApplyRunInputs inputs{};
    quantap_grid_prove_apply_run_inputs_from_plan(&plan, 1, 0, &inputs);
    QUANTAP_NATIVE_EXPECT_EQ(inputs.softKeep, 1);
    quantap_grid_prove_apply_run_inputs_from_plan(&plan, 0, 0, &inputs);
    QUANTAP_NATIVE_EXPECT_EQ(inputs.softKeep, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SessionExecutionRunHandlePolicyTests) {
    testBeginRejectsWrongPlanOrKind();
    testApplyWakeFinishesWithoutTransport();
    testApplyWakeHALIsNoopWithoutYield();
    testJobSpawnPlanFinishesWithoutTransport();
    testHardLeaveCommitHandleRequiresReason();
    testHardLeaveCommitHandleFinishesWhenReasonBound();
    testGridProveApplyHandlePreservesBoundFactsAcrossBegin();
    testGridProveApplyRunInputsSoftKeep();
}

} // namespace sub_2
