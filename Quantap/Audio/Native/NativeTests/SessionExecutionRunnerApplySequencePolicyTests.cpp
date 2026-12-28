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

void testStaleDropOpenEgressFinishes() {
    QuantapGridHuntApplyOutcome outcome{};
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpOpenEgressStaleDrop;
    QuantapSessionExecutionRunContext ctx{};
    QuantapSessionExecutionKeepNotifyState keep{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        0,
        nullptr,
        nullptr,
        nullptr,
        &keep,
        nullptr,
        nullptr,
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
}

void testApplySpawnJobPeelFinishes() {
    quantap_source_to_sink_test_clear_slots();
    QuantapGridHuntJobPlan job{};
    job.hasJob = 1;
    job.kind = quantapGridHuntJobKindStep;
    job.hz = kPCMRate48000;
    job.mintGeneration = 1;
    QuantapGridHuntApplyOutcome outcome{};
    outcome.job = job;
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpSpawnJob;
    plan.job = job;
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_apply_outcome(
        nullptr,
        &outcome,
        &plan,
        7,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
}

void testApplySkipLogFinishes() {
    QuantapGridHuntApplyOutcome outcome{};
    outcome.decision.candidateHz = kPCMRate44100;
    QuantapGridHuntApplyOutcomeExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyOutcomeOpLogSkip;
    plan.skipReason = quantapGridHuntApplySkipRehuntPhase;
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
        nullptr,
        &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
}

void testKeepProvePostedPeelFillsStates() {
    QuantapKeepProvePostedExecutionPlan plan{};
    plan.count = 3;
    plan.ops[0] = quantapKeepProvePostedOpApplyProvenSame;
    plan.ops[1] = quantapKeepProvePostedOpArmHardLeave;
    plan.ops[2] = quantapKeepProvePostedOpApplyDropRehunt;
    QuantapKeepProveApply apply{};
    apply.dirtyCold = 1;
    QuantapHardLeaveCommitBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    bindings.lockedHz = kPCMRate44100;
    bindings.gridProveStateCode = quantapGridProveStateIdle;
    bindings.gridProveKindCode = quantapGridProveKindKeep;
    QuantapSessionExecutionSnapshot snap{};
    QuantapSessionExecutionProveState prove{};
    QuantapSessionExecutionHardLeaveState leave{};
    quantap_session_hard_leave_state_init(&leave);
    QuantapSessionExecutionRunContext ctx{};
    const int32_t result = quantap_session_execution_run_keep_prove_posted(
        &plan, &apply, &bindings, &snap, &prove, &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(result, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(snap.identityTrusted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(prove.gridProveMaskEvent, quantapGridProveEventDropRehunt);
    QUANTAP_NATIVE_EXPECT_EQ(leave.keepProveArmPosted, 0);
}

void testJobSpawnSetParkMirrorsRunContext() {
    QuantapGridHuntJobSpawnExecutionPlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntJobSpawnOpSetParkInFlight;
    QuantapSessionExecutionRunContext ctx{};
    quantap_session_execution_run_job_spawn(&plan, &ctx);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.gridHuntParkJobInFlight, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_live_in_flight(), 1);
}

} // namespace

int runSessionExecutionRunnerApplySequencePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testStaleDropOpenEgressFinishes();
    testApplySpawnJobPeelFinishes();
    testJobSpawnSetParkMirrorsRunContext();
    testApplySkipLogFinishes();
    testKeepProvePostedPeelFillsStates();
    return quantap::native_test::failureCount() - start;
}
