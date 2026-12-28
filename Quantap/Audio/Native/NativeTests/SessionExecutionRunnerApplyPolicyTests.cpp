#include "GridHuntApplyOrchestrator.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "GridProveApplyExecutionBridge.h"
#include "HardLeaveCommitExecution.h"
#include "MusicPostLockBridge.h"
#include "NativeTestAssert.hpp"
#include "SessionExecutionRunContext.h"
#include "SessionExecutionControlState.h"
#include "HuntPackParkState.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "SessionExecutionRunnerRun.h"
#include "MixPlaybackBridge.h"
#include "StartIngestExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "SessionExecutionHostRunBridge.h"
#include "TrackRateNotify.h"
#include "HardLeaveBridge.h"
#include "SourceToSink.h"
#include "SessionOrchestrationState.h"

namespace {

void testApplyHoldTimeoutPeelUpdatesOrchHoldCause() {
    quantap_session_orch_reset();
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntApplyOutcome outcome{};
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpApplyHoldTimeout;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhaseHunting;
    QuantapSessionExecutionPlayExecState play{};
    play.gridHuntPhaseCode = -1;
    play.mixLocalDACHoldCauseCode = -1;
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        &bindings,
        nullptr,
        nullptr,
        &play,
        nullptr,
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldWaitExpired);
}

void testApplyProveMaskPeelUpdatesOrchProveState() {
    quantap_session_orch_reset();
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntApplyOutcome outcome{};
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpApplyProveMask;
    plan.proveMaskEvent = quantapGridProveEventClear;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.gridProveStateCode = quantapGridProveStateProving;
    bindings.gridProveKindCode = quantapGridProveKindKeep;
    QuantapSessionExecutionProveState prove{};
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        &bindings,
        nullptr,
        nullptr,
        nullptr,
        &prove,
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT(quantap_session_orch_prove_state() >= 0);
}

void testRequeueArmHardLeavePeelLeavesOrchWhenSourceToSink() {
    quantap_session_orch_reset();
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntApplyOutcome outcome{};
    outcome.decision.cutFrames = 8;
    outcome.decision.candidateHz = kPCMRate48000;
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpRequeueArmHardLeave;
    plan.parkJobInFlight = 1;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    bindings.lockedHz = kPCMRate44100;
    QuantapSessionExecutionHardLeaveState leave{};
    quantap_session_hard_leave_state_init(&leave);
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        &bindings,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &leave,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QuantapHardLeaveState stored{};
    quantap_session_orch_hard_leave_copy(&stored);
    QUANTAP_NATIVE_EXPECT_EQ(stored.epoch, 0u);
}

void testArmHardLeaveStepPeelLeavesOrchWhenSourceToSink() {
    quantap_session_orch_reset();
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntApplyOutcome outcome{};
    outcome.decision.candidateHz = 96000.0;
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpArmHardLeaveStep;
    plan.cutFrames = 12;
    plan.jobHz = 88200.0;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    bindings.lockedHz = 96000.0;
    QuantapSessionExecutionHardLeaveState leave{};
    quantap_session_hard_leave_state_init(&leave);
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        9,
        nullptr,
        &bindings,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &leave,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QuantapHardLeaveState stored{};
    quantap_session_orch_hard_leave_copy(&stored);
    QUANTAP_NATIVE_EXPECT_EQ(stored.afterCommitKind, quantapHardLeaveAfterNone);
    QUANTAP_NATIVE_EXPECT_EQ(stored.afterStepEpoch, 0u);
}

void testCommitHardLeaveWalkPeelFinishes() {
    quantap_session_orch_reset();
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntApplyOutcome outcome{};
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpCommitHardLeaveWalk;
    QuantapSessionExecutionHardLeaveState leave{};
    quantap_session_hard_leave_state_init(&leave);
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &leave,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
}

void testSchedulePackRefreshPeelFinishes() {
    QuantapGridHuntApplyOutcome outcome{};
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpSchedulePackRefresh;
    QuantapSessionExecutionPlayExecState play{};
    play.gridHuntPhaseCode = -1;
    play.mixLocalDACHoldCauseCode = -1;
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &play,
        nullptr,
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(play.gridHuntPhaseCode, -1);
    QUANTAP_NATIVE_EXPECT_EQ(play.mixLocalDACHoldCauseCode, -1);
}

} // namespace

int runSessionExecutionRunnerApplySequencePolicyTests();

QUANTAP_NATIVE_TEST(SessionExecutionRunnerApplyPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testApplyHoldTimeoutPeelUpdatesOrchHoldCause();
    testApplyProveMaskPeelUpdatesOrchProveState();
    testRequeueArmHardLeavePeelLeavesOrchWhenSourceToSink();
    testArmHardLeaveStepPeelLeavesOrchWhenSourceToSink();
    testCommitHardLeaveWalkPeelFinishes();
    testSchedulePackRefreshPeelFinishes();
    const int belt = runSessionExecutionRunnerApplySequencePolicyTests();
    return (quantap::native_test::failureCount() - start) + belt;
}
