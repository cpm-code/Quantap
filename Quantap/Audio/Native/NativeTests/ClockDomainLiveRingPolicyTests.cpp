#include "PolicyTables.h"
#include "HALPortVolumeTargets.hpp"
#include "AudioDeadline.h"
#include "NativeTestAssert.hpp"
#include <cmath>
#include "LockFreePCMRingBuffer.h"
#include "PCMFanoutRT.h"
#include "HTTPStreamMath.h"
#include "TapPath.h"
#include "QuantapRTLog.h"
#include "GridHuntListen.h"
#include <cstdint>
#include <cstring>
#include <vector>
#include "TrackRateNotify.h"
#include "HardLeaveCommitExecution.h"
#include "MusicPostLockDoor.h"
#include "ReclockState.h"
#include "GridHuntPlayExecutionDoor.h"
#include "GridHuntApplyOutcomeExecutionDoor.h"
#include "DACDeadline.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionInternal.h"
#include "SessionExecutionRunnerRun.h"
#include "GridHuntApplyOrchestrator.h"
#include "GridProveApplyExecutionDoor.h"
#include "HardLeaveDoor.h"
#include "KeepLeaveDoor.h"
#include "MixClockWriteExecutionDoor.h"
#include "SessionExecutionRunContext.h"
#include "MixPlaybackDoor.h"
#include "SessionOrchestrationState.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "PipeModeDoor.h"
#include "PipeModeExecApply.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunHandleTestSupport.hpp"
#include "ControlTestHelpers.hpp"
#include "DeviceVolumeControl.hpp"
#include <AudioToolbox/AudioToolbox.h>

namespace sub_0 {
namespace {

void testClampSyncMs() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_clamp_sync_ms(NAN), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_clamp_sync_ms(-10.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_clamp_sync_ms(40.4), 40.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_clamp_sync_ms(2000.6), 2000.0);
}

void testLiveTargetUsesMinLiveOrDSPLeftoverPlusSync() {
    const double minLive = quantap_pcm_ring_min_live_seconds();
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_pcm_ring_live_target_seconds(0.0, 0, kPCMRate44100) - minLive) < 1e-12);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_pcm_ring_live_target_seconds(1000.0, 0, kPCMRate44100) - (minLive + 1.0)) < 1e-12);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_pcm_ring_live_target_seconds(10'000.0, 0, 44100.0) - (minLive + 2.0)) < 1e-12);
    const double leftover = quantap_clock_domain_leftover_seconds(44100.0);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_pcm_ring_live_target_seconds(0.0, 1, 44100.0) - leftover) < 1e-12);
}

void testTapEgressLeadOwner() {
    int fanout = 99;
    int sink = 99;
    quantap_tap_egress_lead_plan(1, 1, 44100.0, &fanout, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(fanout, 0);
    QUANTAP_NATIVE_EXPECT_EQ(sink, 0);

    const int hold = quantap_play_hold_samples(44100.0);
    quantap_tap_egress_lead_plan(0, 1, 44100.0, &fanout, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(fanout, hold);
    QUANTAP_NATIVE_EXPECT_EQ(sink, 0);

    quantap_tap_egress_lead_plan(0, 0, 44100.0, &fanout, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(fanout, 0);
    QUANTAP_NATIVE_EXPECT_EQ(sink, -1);

    quantap_tap_egress_lead_plan(0, 1, 0.0, &fanout, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(fanout, 0);
    QUANTAP_NATIVE_EXPECT_EQ(sink, 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(ClockDomainLiveRingPolicyTests) {
    testClampSyncMs();
    testLiveTargetUsesMinLiveOrDSPLeftoverPlusSync();
    testTapEgressLeadOwner();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testH6DiscardNewestRefusesOddEpoch() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(4096);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_io_busy(ring), 0);
    const uint8_t payload[64] = {};
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_write(ring, payload, 64) == 64);
    QUANTAP_NATIVE_EXPECT((quantap_pcm_ring_producer_epoch(ring) & 1ull) == 0ull);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_discard_newest(ring, 32) == 32);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_available(ring) == 32);
    quantap_pcm_ring_storage_destroy(ring);
}

void testH7SetCapacityIdleOkBusyPreserves() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(8192);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    const size_t before = quantap_pcm_ring_storage_capacity(ring);
    QUANTAP_NATIVE_EXPECT(before >= 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_io_busy(ring), 0);
    const size_t next = quantap_pcm_ring_storage_set_capacity(ring, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(next, 4096u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_capacity(ring), 4096u);
    quantap_pcm_ring_storage_destroy(ring);
}

void testH8HealthSlotsEnlarged() {
    QUANTAP_NATIVE_EXPECT(quantap_tap_health_slots() >= 32);
}

void testH9PackAllowsQuietWithoutPackTrace() {
    quantap_rt_log_set_amount(quantapLogAmountGeneral);
    quantap_rt_log_set_pack_trace(false);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_get_pack_trace() ? 1 : 0, 0);
    // Quiet always allowed; General blocked without pack-trace.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_pack_allows(0) ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_pack_allows(1) ? 1 : 0, 0);
    quantap_rt_log_set_pack_trace(true);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_pack_allows(1) ? 1 : 0, 1);
    quantap_rt_log_set_pack_trace(false);
}

void testDigTraceDemoteWhileLive() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountGeneral, 1, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountGeneral, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountGeneral, 0, 1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountQuiet, 1, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountGeneral, 1, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_dig_should_demote(quantapLogAmountGeneral, 0, 0, 0, 1), 0);
    quantap_rt_log_set_pack_trace(true);
    quantap_rt_log_set_pcm_trace(true);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_apply_dig_effective(false, false), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_get_pack_trace() ? 1 : 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_get_pcm_trace() ? 1 : 0, 0);
    quantap_rt_log_set_pack_trace(false);
    quantap_rt_log_set_pcm_trace(false);
}

void testH10ScratchArmBytes() {
    const int arm = quantap_http_pump_scratch_arm_bytes(8);
    QUANTAP_NATIVE_EXPECT(arm >= 4096 * 8);
    const int sinkArm = quantap_pcm_ring_sink_scratch_arm_bytes();
    QUANTAP_NATIVE_EXPECT(sinkArm >= 4096 * 32);
    quantap_pcm_ring_sink_scratch_reserve(sinkArm);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_sink_scratch_capacity() >= sinkArm);
    const int cap = quantap_pcm_ring_sink_scratch_capacity();
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_sink_scratch_ensure(static_cast<size_t>(cap)) != nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_sink_scratch_ensure(static_cast<size_t>(cap) + 1) == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_sink_scratch_capacity(), cap);
}

void testWalkParkWasSeededDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_park_was_seeded(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_park_was_seeded(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_park_was_seeded(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_park_was_seeded(0), 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_grid_hunt_park_candidate_hz(0.0, 0, 0, 0.0, 0) == quantap_grid_hunt_order_first_hz());
}

} // namespace

void testConcurrencyMediumPolicy(void) {
    testH6DiscardNewestRefusesOddEpoch();
    testH7SetCapacityIdleOkBusyPreserves();
    testH8HealthSlotsEnlarged();
    testH9PackAllowsQuietWithoutPackTrace();
    testDigTraceDemoteWhileLive();
    testH10ScratchArmBytes();
    testWalkParkWasSeededDecide();
}

QUANTAP_NATIVE_BELT_VOID(ConcurrencyMediumPolicyTests) {
    testConcurrencyMediumPolicy();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testHardLeaveCommitExecutionPlan() {
    QuantapHardLeaveCommitExecutionPlan plan{};
    quantap_hard_leave_commit_execution_plan(1, 512, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clearedOnly, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 4);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapHardLeaveCommitMute);
    QUANTAP_NATIVE_EXPECT_EQ(plan.cutFrames, 512);
    quantap_hard_leave_commit_execution_plan(0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clearedOnly, 1);
}

void testGridHuntPlayExecutionScrubPath() {
    QuantapGridHuntPlayExecutionPlan plan{};
    quantap_grid_hunt_play_execution_plan(
        quantapTrackRatePhaseHunting, quantapMusicPostLockHoldNone,
        1, 1, 1, kPCMRate44100, 24, 1, 1, 1, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.scrubToZero, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntPlayOpSetHandingOff);
    QUANTAP_NATIVE_EXPECT_EQ(
        plan.ops[plan.count - 2], quantapGridHuntPlayOpRunPostLockRestart);
}

void testGridHuntPlayExecutionKeepOpen() {
    QuantapGridHuntPlayExecutionPlan plan{};
    quantap_grid_hunt_play_execution_plan(
        quantapTrackRatePhasePlaying, quantapMusicPostLockHoldNone,
        1, 1, 1, 96000.0, 24, 1, 1, 1, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntPlayOpSetLockedHz);
    QUANTAP_NATIVE_EXPECT_EQ(
        plan.ops[plan.count - 3], quantapGridHuntPlayOpSetPlaying);
    QUANTAP_NATIVE_EXPECT_EQ(
        plan.ops[plan.count - 2], quantapGridHuntPlayOpKeepOpenPlay);
}

void testGridHuntPlayClearsFinalWhenDSPOff() {
    QuantapGridHuntPlayExecutionPlan plan{};
    quantap_grid_hunt_play_execution_plan(
        quantapTrackRatePhaseHunting, quantapMusicPostLockHoldNone,
        1, 1, 1, kPCMRate44100, 16, 0, 1, 1, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntPlayOpClearFinalEgress);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[1], quantapGridHuntPlayOpSetHandingOff);
}

void testGridHuntPlayAbortsStaleEpoch() {
    QuantapGridHuntPlayExecutionPlan plan{};
    quantap_grid_hunt_play_execution_plan(
        quantapTrackRatePhaseHunting, quantapMusicPostLockHoldNone,
        1, 1, 1, kPCMRate44100, 16, 0, 1, 2, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.aborted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 0);
}

void testDSPEnableBlockUnresolvedDoesNotLockOff() {
    static constexpr struct {
        int on;
        int bits;
        int resolved;
        int expect;
    } kRows[] = {
        {0, 1, 1, -1},
        {1, 16, 1, -1},
        {0, 1, 0, -1},
        {1, 16, 0, 0},
        {0, 4, 0, -1},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(row.on, row.resolved), row.expect);
    }
}

void testGridProveApplyArmKeepPlan() {
    QuantapGridProveApplyExecutionPlan plan{};
    quantap_grid_prove_apply_execution_plan(
        quantapGridProveStateIdle,
        quantapGridProveKindNone,
        quantapGridProveEventTrackNotifyKeep,
        0,
        &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapGridProveActionArmKeep);
    QUANTAP_NATIVE_EXPECT(plan.count > 0);
}

void testMixClockLogDue() {
    QuantapMixClockLogState state{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_log_due(&state, 0, 0, kPCMRate44100, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_log_due(&state, 0, 0, kPCMRate44100, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_log_due(&state, 0, 0, kPCMRate48000, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastWant, kPCMRate48000);
}

void testMixClockFollowState() {
    quantap_mix_clock_follow_bind(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 1);

    QuantapMixClockFollowState hosted{};
    QuantapMixClockFollowState preview{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_reads(&hosted), 0);
    quantap_mix_clock_follow_publish(&hosted, 0);
    quantap_mix_clock_follow_publish(&preview, 1);

    quantap_mix_clock_follow_bind(&hosted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 0);

    quantap_mix_clock_follow_bind(&preview);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 1);

    // Unbinding preview restores hosted instead of resetting bound follow to default 1.
    quantap_mix_clock_follow_unbind(&preview);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 0);

    quantap_mix_clock_follow_publish(&hosted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 1);

    quantap_mix_clock_follow_unbind(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_follow_bound_reads(), 1);

    quantap_mix_clock_follow_unbind(&hosted);
    quantap_mix_clock_follow_bind(nullptr);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_retain(deadline);
    quantap_dac_deadline_destroy(deadline);
    float peakL = -1.0f;
    float peakR = -1.0f;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_hal_live(deadline), 0);
    quantap_dac_deadline_take_peaks(deadline, &peakL, &peakR);
    QUANTAP_NATIVE_EXPECT(peakL == 0.0f && peakR == 0.0f);
    quantap_dac_deadline_release(deadline);
    quantap_dac_deadline_retain(nullptr);
    quantap_dac_deadline_release(nullptr);
}

void testMixNominalWritePlan() {
    QuantapMixNominalWritePlan plan{};
    const double rates[] = {kPCMRate44100, kPCMRate48000, kPCMRate96000};
    quantap_mix_nominal_write_plan(1, kPCMRate44100, kPCMRate44100, rates, 3, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.kind, quantapMixNominalWriteAlreadyMatches);
    quantap_mix_nominal_write_plan(1, kPCMRate44100, kPCMRate48000, rates, 3, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.kind, quantapMixNominalWriteWrite);
    QUANTAP_NATIVE_EXPECT_EQ(plan.target, kPCMRate48000);
    quantap_mix_nominal_write_plan(0, 0.0, 192000.0, rates, 3, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.kind, quantapMixNominalWriteRefusedUnavailable);
    QUANTAP_NATIVE_EXPECT_EQ(plan.target, 96000.0);
    quantap_mix_nominal_write_plan(0, 0.0, kPCMRate48000, nullptr, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.kind, quantapMixNominalWriteWrite);
}

void testMixClockWriteExecutionPlan() {
    QuantapMixClockWriteExecutionPlan plan{};
    quantap_write_mix_clock_execution_plan(quantapMixAuthorityGridHunt, &plan);
    // Source→Sink records no mix-clock case: the plan is the write alone.
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapMixClockWriteOpWriteMixClock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldOpenCase, 0);
}

void testMixClockWritePlanPushFinishCaseIsNoOp() {
    QuantapMixClockWriteExecutionPlan plan{};
    quantap_write_mix_clock_execution_plan(quantapMixAuthorityGridHunt, &plan);
    quantap_mix_clock_write_execution_plan_push_finish_case();
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapMixClockWriteOpWriteMixClock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 0);
}

void testGridHuntApplyWakePlan() {
    QuantapGridHuntApplyWakePlan plan{};
    quantap_grid_hunt_apply_wake_plan(1, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 5);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[4], quantapGridHuntApplyWakeOpDrainApply);
    quantap_grid_hunt_apply_wake_plan(0, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 0);
}

void testSessionExecutionRunGridProveApplyNoCrash() {
    QuantapGridProveApplyExecutionPlan plan{};
    quantap_grid_prove_apply_execution_plan(
        quantapGridProveStateIdle,
        quantapGridProveKindNone,
        quantapGridProveEventTrackNotifyKeep,
        0,
        &plan);
    QuantapGridProveApplyRunInputs inputs{};
    quantap_session_execution_run_grid_prove_apply(&plan, &inputs, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(plan.count > 0);
}

void testHardLeaveCommitApplyNullBindings() {
    quantap_hard_leave_commit_apply_mute(nullptr, "test");
    quantap_hard_leave_commit_apply_fanout_stop(nullptr);
    quantap_hard_leave_commit_apply_wipe(nullptr, 0);
    quantap_hard_leave_commit_apply_wipe(nullptr, 512);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DesignAExecutionPeelPolicyTests) {
    testHardLeaveCommitExecutionPlan();
    testGridHuntPlayExecutionScrubPath();
    testGridHuntPlayExecutionKeepOpen();
    testGridHuntPlayClearsFinalWhenDSPOff();
    testGridHuntPlayAbortsStaleEpoch();
    testDSPEnableBlockUnresolvedDoesNotLockOff();
    testGridProveApplyArmKeepPlan();
    testMixClockLogDue();
    testMixClockFollowState();
    testMixNominalWritePlan();
    testMixClockWriteExecutionPlan();
    testMixClockWritePlanPushFinishCaseIsNoOp();
    testGridHuntApplyWakePlan();
    testSessionExecutionRunGridProveApplyNoCrash();
    testHardLeaveCommitApplyNullBindings();
}

} // namespace sub_2

namespace sub_3 {
namespace {

struct PipeModeSegmentEnv {
    HostPipeCommitTestLog log;
    int streaming = 1;
    uint64_t currentGen = 1;
    int sessionDSPOn = 1;
};

void samplePipeModeSegment(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<PipeModeSegmentEnv*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSamplePipeModeExec && facts != nullptr) {
        auto* plan = static_cast<QuantapPipeModeActionPlan*>(facts);
        (void)plan;
        return;
    }
    hostPipeCommitFillNestedDefaults(kind, facts);
}

void installPipeModeSegment(PipeModeSegmentEnv*) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = samplePipeModeSegment;
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
}

void seedPipeModeSession(
    const HandleOwner& owner,
    int32_t wantsOn,
    uint64_t jobGeneration,
    const PipeModeSegmentEnv& env) {
    QuantapPipeModeExecStepSession& session = owner.shared()->pipeModeSession;
    session.wantsOn = wantsOn;
    session.jobGeneration = jobGeneration;
    session.isStreaming = env.streaming;
    session.dspPipeGeneration = env.currentGen;
    session.isUpsamplingEnabled = env.sessionDSPOn;
    owner.shared()->context.isStreaming = env.streaming;
}

void testPipeModeSegmentYieldsWaitSourceAndRestoreReadyThenFinishes() {
    PipeModeSegmentEnv env;
    env.streaming = 1;
    env.currentGen = 7;
    env.sessionDSPOn = 1;
    installPipeModeSegment(&env);
    quantap_host_pipe_bind_ctx(&env);

    HandleOwner owner;
    QuantapPipeModeExecutionPlan plan{};
    plan.wantsOn = 1;
    plan.jobGeneration = 7;
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanPipeMode, plan), 1);
    seedPipeModeSession(owner, 1, 7, env);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, quantapPipeModeExecStepWaitSourceRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_pipe_mode_step_effect_has_pending_work(&owner.shared()->pipeModeEffect), 1);

    owner.shared()->pipeModeSession.sourceConfirmed = 1;
    quantap_session_pipe_mode_step_effect_init(&owner.shared()->pipeModeEffect);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, quantapPipeModeExecStepRestoreReady);

    quantap_session_pipe_mode_step_effect_init(&owner.shared()->pipeModeEffect);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunStopped);
    quantap_host_pipe_bind_ctx(nullptr);
}

void testPipeModeSegmentAbortsWhenWaitSourceRateUnconfirmed() {
    PipeModeSegmentEnv env;
    env.streaming = 1;
    env.currentGen = 9;
    env.sessionDSPOn = 1;
    installPipeModeSegment(&env);
    quantap_host_pipe_bind_ctx(&env);

    HandleOwner owner;
    QuantapPipeModeExecutionPlan plan{};
    plan.wantsOn = 1;
    plan.jobGeneration = 9;
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanPipeMode, plan), 1);
    seedPipeModeSession(owner, 1, 9, env);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, quantapPipeModeExecStepWaitSourceRate);

    owner.shared()->pipeModeSession.sourceConfirmed = 0;
    quantap_session_pipe_mode_step_effect_init(&owner.shared()->pipeModeEffect);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, -1);
    quantap_host_pipe_bind_ctx(nullptr);
}

void testPipeModeSegmentOffSkipsWaitSourceAndYieldsRestoreReadyWhenNotStreaming() {
    PipeModeSegmentEnv env;
    env.streaming = 0;
    env.currentGen = 3;
    env.sessionDSPOn = 0;
    installPipeModeSegment(&env);
    quantap_host_pipe_bind_ctx(&env);

    HandleOwner owner;
    QuantapPipeModeExecutionPlan plan{};
    plan.wantsOn = 0;
    plan.jobGeneration = 3;
    QUANTAP_NATIVE_EXPECT_EQ(begin(owner, quantapSessionExecutionPlanPipeMode, plan), 1);
    seedPipeModeSession(owner, 0, 3, env);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->pipeModeEffect.pendingStep, quantapPipeModeExecStepRestoreReady);
    quantap_session_pipe_mode_step_effect_init(&owner.shared()->pipeModeEffect);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunFinished);
    quantap_host_pipe_bind_ctx(nullptr);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DesignASessionExecutionPeelPolicyTests) {
    testPipeModeSegmentYieldsWaitSourceAndRestoreReadyThenFinishes();
    testPipeModeSegmentAbortsWhenWaitSourceRateUnconfirmed();
    testPipeModeSegmentOffSkipsWaitSourceAndYieldsRestoreReadyWhenNotStreaming();
}

} // namespace sub_3

namespace sub_4 {
namespace {

using quantap::control::DeviceVolumeControl;
using quantap::native_test::FakeHALPort;

constexpr uint32_t kMaster = 7;
constexpr int32_t kWriteFailed = -50;
constexpr float kResolution = 0.1f;

void bindMaster(FakeHALPort& hal) {
    QuantapVolumeTargets targets{};
    targets.volumeCount = 1;
    targets.volume[0].object = kMaster;
    targets.volume[0].scope = kAudioDevicePropertyScopeOutput;
    targets.volume[0].element = 0;
    targets.volume[0].dbSel = kAudioDevicePropertyVolumeDecibels;
    hal.mVolumeTargets = targets;
}

void testFailedSetDoesNotPublishTheRequestedDb() {
    FakeHALPort hal;
    bindMaster(hal);
    hal.mSetFloatStatus = kWriteFailed;
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    float db = 99.f;
    const int32_t status = volume.applyVolume(0.5, false, -60.f, 0.f, &db);
    QUANTAP_NATIVE_EXPECT_EQ(status, kWriteFailed);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(db, 99.f);
    float stored = 0.f;
    const int32_t has = hal.getFloat(
        kMaster, kAudioDevicePropertyVolumeDecibels, kAudioDevicePropertyScopeOutput, 0, &stored);
    QUANTAP_NATIVE_EXPECT(has != 0);
}

void testSuccessfulSetPublishesTheWrittenDb() {
    FakeHALPort hal;
    bindMaster(hal);
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    float db = 0.f;
    const int32_t status = volume.applyVolume(0.5, false, -60.f, 0.f, &db);
    QUANTAP_NATIVE_EXPECT_EQ(status, 0);
    const float want = quantap_volume_decibels(0.5, -60.f, 0.f, kResolution);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(db, want);
    float stored = 0.f;
    const int32_t has = hal.getFloat(
        kMaster, kAudioDevicePropertyVolumeDecibels, kAudioDevicePropertyScopeOutput, 0, &stored);
    QUANTAP_NATIVE_EXPECT_EQ(has, 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(stored, want);
}

void testFailedMuteDoesNotPublishTheRequestedDb() {
    FakeHALPort hal;
    bindMaster(hal);
    hal.mVolumeTargets.muteCount = 1;
    hal.mVolumeTargets.mute[0].object = 9;
    hal.mVolumeTargets.mute[0].selector = 1;
    hal.mVolumeTargets.mute[0].scope = 2;
    hal.mVolumeTargets.mute[0].element = 3;
    hal.mSetU32Status = kWriteFailed;
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    float db = 99.f;
    const int32_t status = volume.applyVolume(0.5, true, -60.f, 0.f, &db);
    QUANTAP_NATIVE_EXPECT_EQ(status, kWriteFailed);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(db, 99.f);
}

void testPanReturnsTheHALStatus() {
    FakeHALPort hal;
    hal.mVolumeTargets.hasDevicePan = 1;
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    volume.refreshTargets();
    hal.mSetFloatStatus = kWriteFailed;
    QUANTAP_NATIVE_EXPECT_EQ(volume.setPan(0), kWriteFailed);

    FakeHALPort bare;
    DeviceVolumeControl none(bare);
    none.setDevice(1);
    none.refreshTargets();
    QUANTAP_NATIVE_EXPECT_EQ(none.setPan(0), static_cast<int32_t>(kAudioHardwareUnknownPropertyError));

    FakeHALPort stale;
    DeviceVolumeControl reloaded(stale);
    reloaded.setDevice(1);
    stale.mVolumeTargets.hasDevicePan = 1;
    QUANTAP_NATIVE_EXPECT_EQ(reloaded.setPan(0), 0);
}

void testFailedMuteGetDoesNotReportSuccess() {
    FakeHALPort hal;
    bindMaster(hal);
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    float db = 99.f;
    const int32_t status = volume.applyVolume(0.5, true, -60.f, 0.f, &db);
    QUANTAP_NATIVE_EXPECT(status != 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(db, 99.f);
}

void testFailedTargetReadKeepsThePublishedList() {
    FakeHALPort hal;
    hal.mVolumeTargets.muteCount = 1;
    hal.mVolumeTargets.mute[0].object = 9;
    hal.mVolumeTargets.mute[0].selector = 1;
    hal.mVolumeTargets.mute[0].scope = 2;
    hal.mVolumeTargets.mute[0].element = 3;
    hal.setU32(9, 1, 2, 3, 1);
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    volume.refreshTargets();
    QUANTAP_NATIVE_EXPECT_EQ(volume.targets().muteCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(volume.targets().mute[0].object, 9u);

    hal.mVolumeTargets = QuantapVolumeTargets{};
    hal.mVolumeTargetsStatus = kWriteFailed;
    volume.setDevice(1);
    volume.refreshTargets();
    QUANTAP_NATIVE_EXPECT_EQ(volume.targets().muteCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(volume.targets().mute[0].object, 9u);
    float db = 99.f;
    QUANTAP_NATIVE_EXPECT_EQ(volume.applyVolume(0.5, false, -60.f, 0.f, &db), kWriteFailed);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(db, 99.f);
    float loudest = 0.f;
    QUANTAP_NATIVE_EXPECT_EQ(volume.loudestDb(&loudest), kWriteFailed);

    QuantapVolumeTargets pre{};
    pre.volumeCount = 3;
    pre.volume[0].object = 42;
    const int32_t missed = quantap::control::halPortVolumeTargets(0xFFFFFFF0u, &pre);
    QUANTAP_NATIVE_EXPECT(missed != 0);
    QUANTAP_NATIVE_EXPECT_EQ(pre.volumeCount, 3);
    QUANTAP_NATIVE_EXPECT_EQ(pre.volume[0].object, 42u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::control::quantap_hal_port_id_list_copy_status(65, 64),
        static_cast<int32_t>(kAudioHardwareBadPropertySizeError));
    QUANTAP_NATIVE_EXPECT_EQ(quantap::control::quantap_hal_port_id_list_copy_status(64, 64), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::control::quantap_hal_port_id_list_copy_status(0, 64), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::control::quantap_hal_port_target_list_status(8, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::control::quantap_hal_port_target_list_status(9, 8),
        static_cast<int32_t>(kAudioHardwareBadPropertySizeError));
    QUANTAP_NATIVE_EXPECT_EQ(quantap::control::quantap_hal_port_control_element(0, 5), 5u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::control::quantap_hal_port_control_element(-1, 5),
        static_cast<uint32_t>(kAudioObjectPropertyElementMain));
}

void testElementPastEightParksAtZeroAndReleasesPCM() {
    FakeHALPort hal;
    QuantapVolumeTargets targets{};
    targets.volumeCount = 2;
    targets.volume[0].object = kMaster;
    targets.volume[0].scope = kAudioDevicePropertyScopeOutput;
    targets.volume[0].element = 0;
    targets.volume[0].dbSel = kAudioDevicePropertyVolumeDecibels;
    targets.volume[1].object = 8;
    targets.volume[1].scope = kAudioDevicePropertyScopeOutput;
    targets.volume[1].element = 9;
    targets.volume[1].dbSel = kAudioDevicePropertyVolumeDecibels;
    hal.mVolumeTargets = targets;
    hal.setFloat(8, kAudioDevicePropertyVolumeDecibels, kAudioDevicePropertyScopeOutput, 9, -1.f);
    DeviceVolumeControl volume(hal);
    volume.setDevice(1);
    float db = 0.f;
    QUANTAP_NATIVE_EXPECT_EQ(volume.applyVolume(0.5, false, -60.f, 0.f, &db), 0);
    float parked = 99.f;
    QUANTAP_NATIVE_EXPECT_EQ(
        hal.getFloat(8, kAudioDevicePropertyVolumeDecibels, kAudioDevicePropertyScopeOutput, 9, &parked), 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(parked, 0.f);
    float loudest = 0.f;
    QUANTAP_NATIVE_EXPECT_EQ(volume.loudestDb(&loudest), 0);
    const float want = quantap_volume_decibels(0.5, -60.f, 0.f, kResolution);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(loudest, want);
    QUANTAP_NATIVE_EXPECT(volume.safeToReleasePCM(0.5, -60.f, 0.f));
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DeviceVolumeWriteStatusPolicyTests) {
    testFailedSetDoesNotPublishTheRequestedDb();
    testSuccessfulSetPublishesTheWrittenDb();
    testFailedMuteDoesNotPublishTheRequestedDb();
    testPanReturnsTheHALStatus();
    testFailedMuteGetDoesNotReportSuccess();
    testFailedTargetReadKeepsThePublishedList();
    testElementPastEightParksAtZeroAndReleasesPCM();
}

} // namespace sub_4
