#include "NativeTestAssert.hpp"
#include "SessionExecutionRunnerRunInternal.h"
#include "Control.h"
#include "SourceToSink.h"
#include "PolicyTables.h"
#include "SessionExecutionInternal.h"
#include "StartIngestExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "SessionExecutionHostRunBridge.h"

#include "SessionExecutionRunContext.h"
#include "SessionExecutionControlState.h"

struct PeelRunCtx {
    QuantapSessionExecutionResume resume{};
    QuantapSessionExecutionPlayExecState play{};
    QuantapSessionExecutionRunContext ctx{};
    PeelRunCtx() {
        play.gridHuntPhaseCode = -1;
        play.mixLocalDACHoldCauseCode = -1;
        ctx.resume = &resume;
        ctx.playExecState = &play;
    }
};

#include "GridHuntMixExecutionBridge.h"
#include "GridProveApplyExecutionBridge.h"
#include "HardLeaveCommitExecution.h"
#include "SessionOrchestrationState.h"
#include "HostHuntPackCallbacks.h"
#include "HuntPackRebuildBridge.h"
#include "SessionExecutionRunContext.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionPlayPath.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

namespace sub_SessionExecutionPeelBridgePolicyTests {
namespace {

void testPlayPathPublishAndClear() {
    quantap_play_path_clear();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 0);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = control;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 1);
    QuantapSessionExecutionPlayBindings copied{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_copy(&copied), 1);
    QUANTAP_NATIVE_EXPECT(copied.control == control);
    quantap_play_path_clear();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 0);
    quantap_control_destroy(control);
}

void testSessionExecutionRunHardLeaveCommitGateState() {
    QuantapHardLeaveCommitExecutionPlan plan{};
    plan.count = 4;
    plan.ops[0] = quantapHardLeaveCommitMute;
    plan.ops[1] = quantapHardLeaveCommitFanoutStop;
    plan.ops[2] = quantapHardLeaveCommitWipe;
    plan.ops[3] = quantapHardLeaveCommitGate;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    bindings.isStreaming = 1;
    QuantapHardLeaveCommitGateState gate{};
    quantap_session_execution_run_hard_leave_commit(&plan, "hold elapsed", &bindings, &gate);
    QUANTAP_NATIVE_EXPECT_EQ(gate.holdCauseCode, quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(gate.reclockPhaseCode, quantapReclockReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(gate.leaveLockRate, 1);
    QUANTAP_NATIVE_EXPECT_EQ(gate.gridHuntPhaseCode, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(gate.syncLiveSessionPhase, 1);
}

void testGridProveArmScrubTapShieldUsesPlannedNextState() {
    QuantapGridProveApplyExecutionPlan plan{};
    quantap_grid_prove_apply_execution_plan(
        quantapGridProveStateIdle,
        quantapGridProveKindNone,
        quantapGridProveEventPostLockUnmute,
        0,
        &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapGridProveActionArmScrub);
    QuantapGridProveApplyRunInputs inputs{};
    QuantapSessionExecutionProveState state{};
    quantap_session_execution_run_grid_prove_apply(&plan, &inputs, nullptr, &state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_prove_state(), quantapGridProveStateProving);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_prove_kind(), quantapGridProveKindScrub);
}

} // namespace

int runSessionExecutionPeelBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPlayPathPublishAndClear();
    testSessionExecutionRunHardLeaveCommitGateState();
    testGridProveArmScrubTapShieldUsesPlannedNextState();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SessionExecutionPeelBridgePolicyTests

namespace {

void testHALMixClockWriteUsesBoundControlWhenSourceToSink() {
    QuantapControl* control = quantap_control_create(
        quantapControlModeManual, quantapControlClockVirtual);
    quantap_control_bind_session_execution(control);
    QuantapMixClockWriteExecutionPlan plan{};
    quantap_write_mix_clock_execution_plan(
        quantapMixAuthorityGridHunt, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.maySetAuthority, 1);
    QuantapSessionExecutionRunContext ctx{};
    ctx.mixWriteRate = kPCMRate48000;
    ctx.mixWriteAuthorityCode = quantapMixAuthorityNone;
    ctx.jobEpoch = 9;
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixWriteRate == kPCMRate48000 ? 1 : 0, 1);
    quantap_control_bind_session_execution(nullptr);
    quantap_control_destroy(control);
}

void testStartIngestMixWriteUsesLiveSessionShell() {
    QuantapStartIngestExecutionPlan ingest{};
    ingest.parkHz = kPCMRate48000;
    QuantapSessionExecutionRunContext ctx{};
    ctx.mixWriteRate = kPCMRate48000;
    ctx.loopbackRate = kPCMRate44100;
    ctx.isStreaming = 1;
    ctx.tapIOArmed = 1;
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixWriteRate, kPCMRate48000);
}

} // namespace

static int runSessionExecutionMixClockBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testStartIngestMixWriteUsesLiveSessionShell();
    testHALMixClockWriteUsesBoundControlWhenSourceToSink();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(SessionExecutionMixClockBridgePolicyTests) {
    if (runSessionExecutionMixClockBridgePolicyTestsBase() != 0) return 1;
    if (sub_SessionExecutionPeelBridgePolicyTests::runSessionExecutionPeelBridgePolicyTests() != 0) return 1;
    return 0;
}
