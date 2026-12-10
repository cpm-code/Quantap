#include "NativeTestAssert.hpp"
#include "PlayPathFacts.h"
#include "MusicPostLockDoor.h"
#include "PipeModeDoor.h"
#include "ReclockState.h"
#include "HardLeaveDoor.h"
#include "KeepLeaveDoor.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationDoor.h"
#include "SessionOrchestrationState.h"
#include "TrackRateNotify.h"
#include "GridHuntApplyOrchestrator.h"
#include "SessionExecutionRunnerRun.h"
#include "StartIngestExecutionDoor.h"
#include "MixClockWriteExecutionDoor.h"
#include "DACDeadline.h"

namespace sub_SessionExecutionSnapshotPolicyTests {
namespace {

void noteDisable(void* ctx) {
    if (ctx != nullptr) *static_cast<int*>(ctx) += 1;
}

void enableBoxIngest(QuantapReclockBox* box) {
    const uint64_t gen = quantap_reclock_box_bump(box);
    QUANTAP_NATIVE_EXPECT(quantap_reclock_box_begin(box, kPCMRate44100, gen) != 0);
    quantap_reclock_box_set_streaming(box, 1);
    QUANTAP_NATIVE_EXPECT(quantap_reclock_box_mark_unchecked(box, gen) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_reclock_box_ingest_on(box) != 0);
}

void testPlayPathHoldPrefersReclockBoxOverDisableThunk() {
    quantap_play_path_clear();
    QuantapReclockBox* box = quantap_reclock_box_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(box != nullptr);
    enableBoxIngest(box);
    int hits = 0;
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.reclockBox = box;
    bindings.ctx = &hits;
    bindings.disableIngest = noteDisable;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_downstream(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hits, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_reclock_box_ingest_on(box), 0);
    enableBoxIngest(box);
    quantap_hard_leave_commit_apply_fanout_stop(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(hits, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_reclock_box_ingest_on(box), 0);
    quantap_play_path_clear();
    quantap_reclock_box_destroy(box);
}

void testPlayPathHoldUsesPublishedDeadline() {
    quantap_play_path_clear();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_downstream(), 0);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    int hits = 0;
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = deadline;
    bindings.ctx = &hits;
    bindings.disableIngest = noteDisable;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_downstream(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hits, 1);
    QuantapSessionExecutionPlayBindings empty{};
    quantap_play_path_publish(&empty);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_downstream(), 0);
    quantap_dac_deadline_destroy(deadline);
}

} // namespace

int runSessionExecutionSnapshotPolicyTests() {
    const int before = quantap::native_test::failureCount();
    testPlayPathHoldPrefersReclockBoxOverDisableThunk();
    testPlayPathHoldUsesPublishedDeadline();
    return quantap::native_test::failureCount() - before;
}
} // namespace sub_SessionExecutionSnapshotPolicyTests

void testSessionOrchDefaultsAndSetters() {
    quantap_session_orch_reset();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_reclock_phase(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_session_phase(), quantapMixFollowSessionIdle);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_source_rate_origin(nullptr), 0);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldMixHuntWait);
    quantap_session_orch_set_reclock_phase(quantapReclockReclocking);
    quantap_session_orch_set_session_phase(quantapMixFollowSessionPreparing);
    quantap_session_orch_set_source_rate_origin(1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_reclock_phase(), quantapReclockReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_session_phase(), quantapMixFollowSessionPreparing);
    int32_t code = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_source_rate_origin(&code), 1);
    QUANTAP_NATIVE_EXPECT_EQ(code, 0);
    quantap_session_orch_clear_source_rate_origin();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_source_rate_origin(nullptr), 0);
    quantap_session_orch_reset();
}

void testHuntStepGateCommitsSessionOrchAndLeavesLock() {
    quantap_session_orch_reset();
    quantap_session_orch_set_source_rate_origin(1, 0);
    quantap_session_orch_set_session_phase(quantapMixFollowSessionPlaying);
    QuantapPipeSourceSnapshot pipe{};
    quantap_pipe_source_snapshot_publish(&pipe, quantapTrackRatePhasePlaying, 96000.0);
    quantap_pipe_source_snapshot_bind(&pipe);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    bindings.isStreaming = 1;
    QuantapSessionExecutionHuntStepGateState gate{};
    quantap_session_execution_apply_hunt_step_gate(&bindings, "grid hunt step", &gate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_reclock_phase(), quantapReclockReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(gate.syncLiveSessionPhase, 1);
    QUANTAP_NATIVE_EXPECT_EQ(gate.sessionPreparing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_session_phase(), quantapMixFollowSessionPlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_source_rate_origin(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_phase(&pipe), quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_locked_hz(&pipe) == 0.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(gate.leaveLockRate, 1);
    quantap_pipe_source_snapshot_bind(nullptr);
    quantap_session_orch_reset();
}

void testHuntStepGatePreparingWhenCaptureRunsWithoutPlay() {
    quantap_session_orch_reset();
    quantap_session_orch_set_session_phase(quantapMixFollowSessionPlaying);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.sessionHuntPhase = quantapTrackRatePhaseHunting;
    bindings.isStreaming = 0;
    bindings.captureRunning = 1;
    QuantapSessionExecutionHuntStepGateState gate{};
    quantap_session_execution_apply_hunt_step_gate(&bindings, "grid hunt step", &gate);
    QUANTAP_NATIVE_EXPECT_EQ(gate.syncLiveSessionPhase, 0);
    QUANTAP_NATIVE_EXPECT_EQ(gate.sessionPreparing, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_session_phase(), quantapMixFollowSessionPreparing);
    quantap_session_orch_reset();
}

void testPlayExecSessionStampsCommitToOrchAndPipe() {
    quantap_session_orch_reset();
    QuantapPipeSourceSnapshot pipe{};
    quantap_pipe_source_snapshot_publish(&pipe, quantapTrackRatePhaseHunting, 0.0);
    quantap_pipe_source_snapshot_bind(&pipe);
    QuantapSessionExecutionPlayExecState state{};
    quantap_session_play_exec_state_init(&state);
    state.gridHuntPhaseCode = quantapTrackRatePhasePlaying;
    state.lockedHz = 96000.0;
    state.mixLocalDACHoldCauseCode = quantapMusicPostLockHoldMixHuntWait;
    state.reclockPhaseCode = quantapReclockReclocking;
    state.sessionPreparing = 1;
    quantap_session_execution_commit_play_exec_session_stamps(&state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_phase(&pipe), quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_locked_hz(&pipe) == 96000.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_reclock_phase(), quantapReclockReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_session_phase(), quantapMixFollowSessionPreparing);
    quantap_pipe_source_snapshot_bind(nullptr);
    quantap_session_orch_reset();
}

void testProveSessionStampsCommitToOrch() {
    quantap_session_orch_reset();
    QuantapSessionExecutionProveState state{};
    quantap_session_prove_state_init(&state);
    state.gridProveStateCode = quantapGridProveStateProving;
    state.gridProveKindCode = quantapGridProveKindScrub;
    state.gaplessPreFence = 1;
    state.scrubFreshWindow = 1;
    state.scrubSeekPending = 1;
    state.mixLocalDACHoldCauseCode = quantapMusicPostLockHoldNone;
    quantap_session_execution_commit_prove_session_stamps(&state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_prove_state(), quantapGridProveStateProving);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_prove_kind(), quantapGridProveKindScrub);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_gapless_pre_fence(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_scrub_fresh_window(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_scrub_seek_pending(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldNone);
    quantap_session_orch_reset();
}

void testHardLeaveStateCommitsToOrch() {
    quantap_session_orch_reset();
    QuantapHardLeaveState state{};
    quantap_hard_leave_state_zero(&state);
    state.epoch = 9;
    state.committed = 1;
    quantap_session_orch_hard_leave_store(&state);
    QuantapHardLeaveState copy{};
    quantap_hard_leave_state_zero(&copy);
    quantap_session_orch_hard_leave_copy(&copy);
    QUANTAP_NATIVE_EXPECT_EQ(copy.epoch == 9 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(copy.committed, 1);
    quantap_session_orch_reset();
    quantap_session_orch_hard_leave_copy(&copy);
    QUANTAP_NATIVE_EXPECT_EQ(copy.epoch == 0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(copy.committed, 0);
}

void testKeepNotifySessionStampsCommitToOrch() {
    quantap_session_orch_reset();
    quantap_hunt_egress_set_pending_open(1);
    quantap_hunt_egress_set_preserve_lock_pending(1);
    QuantapSessionExecutionKeepNotifyState state{};
    quantap_session_keep_notify_state_init(&state);
    state.clearMixHuntWaitHold = 1;
    state.clearKeepEgressPending = 1;
    state.clearPreserveLockPending = 1;
    quantap_session_execution_commit_keep_notify_session_stamps(&state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_orch_hold_cause(), quantapMusicPostLockHoldNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_pending_open(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_preserve_lock_pending(), 0);
    quantap_session_orch_reset();
}

void testSessionOrchReadSnapshotCoversBoundAndUnboundBranches() {
    quantap_session_orch_reset();
    quantap_pipe_source_snapshot_bind(nullptr);
    quantap_session_orch_read_snapshot(nullptr);

    QuantapSessionExecutionSnapshot snap{};
    snap.candidateHz = 88200.0;
    snap.aliveWindows = 3;
    quantap_session_orch_read_snapshot(&snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.hasOrchestration, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.huntPhase, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lockedHz == 0.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.ownsLockRate, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.hasSourceRateOrigin, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.candidateHz == 88200.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.aliveWindows, 3);

    QuantapPipeSourceSnapshot pipe{};
    quantap_pipe_source_snapshot_publish(&pipe, quantapTrackRatePhasePlaying, 192000.0);
    quantap_pipe_source_snapshot_bind(&pipe);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldKeepProve);
    quantap_session_orch_set_reclock_phase(quantapReclockReady);
    quantap_session_orch_set_session_phase(quantapMixFollowSessionPreparing);
    quantap_session_orch_set_source_rate_origin(1, 2);
    quantap_session_orch_set_prove_state(quantapGridProveStateProving);
    quantap_session_orch_set_prove_kind(quantapGridProveKindKeep);
    quantap_session_orch_read_snapshot(&snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.holdCause, quantapMusicPostLockHoldKeepProve);
    QUANTAP_NATIVE_EXPECT_EQ(snap.reclockPhase, quantapReclockReady);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionPhase, quantapMixFollowSessionPreparing);
    QUANTAP_NATIVE_EXPECT_EQ(snap.hasSourceRateOrigin, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sourceRateOrigin, 2);
    QUANTAP_NATIVE_EXPECT_EQ(snap.proveState, quantapGridProveStateProving);
    QUANTAP_NATIVE_EXPECT_EQ(snap.proveKind, quantapGridProveKindKeep);
    QUANTAP_NATIVE_EXPECT_EQ(snap.huntPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lockedHz == 192000.0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.ownsLockRate, 1);

    quantap_pipe_source_snapshot_bind(nullptr);
    quantap_session_orch_reset();
}

void testPipeSourceSnapshotStackRestoresOuterBindingOnUnbind() {
    quantap_pipe_source_snapshot_bind(nullptr);
    QuantapPipeSourceSnapshot hosted{};
    QuantapPipeSourceSnapshot previewA{};
    QuantapPipeSourceSnapshot previewB{};
    quantap_pipe_source_snapshot_publish(&hosted, quantapTrackRatePhasePlaying, 96000.0);
    quantap_pipe_source_snapshot_publish(&previewA, quantapTrackRatePhaseHunting, 0.0);
    quantap_pipe_source_snapshot_publish(&previewB, quantapTrackRatePhaseHeld, kPCMRate48000);

    quantap_pipe_source_snapshot_bind(&hosted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), quantapTrackRatePhasePlaying);

    quantap_pipe_source_snapshot_bind(&previewA);
    quantap_pipe_source_snapshot_bind(&previewB);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), quantapTrackRatePhaseHeld);

    // Out-of-order unbind of middle preview keeps top-of-stack active.
    quantap_pipe_source_snapshot_unbind(&previewA);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), quantapTrackRatePhaseHeld);

    // Unbinding top preview restores hosted instead of wiping to nullptr.
    quantap_pipe_source_snapshot_unbind(&previewB);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), quantapTrackRatePhasePlaying);
    quantap_pipe_source_snapshot_publish_fields(0, 0, 1, 192000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_locked_hz(&hosted) == 192000.0 ? 1 : 0, 1);

    quantap_pipe_source_snapshot_unbind(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), quantapTrackRatePhasePlaying);

    quantap_pipe_source_snapshot_unbind(&hosted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_bound_phase(), 0);
    quantap_pipe_source_snapshot_bind(nullptr);
}

static void testDSPOffAdoptKeepsGridPipeAtMixClock() {
    QuantapDSPOffPipe fallback{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_adopt_keeps_pipe(96000.0, 2, 96000.0, 24, &fallback), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_adopt_keeps_pipe(96000.0, 2, 48000.0, 24, &fallback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.sampleRate, 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.channels, 2);
    fallback = QuantapDSPOffPipe{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_adopt_keeps_pipe(12345.0, 1, 44100.0, 16, &fallback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.sampleRate, 44100.0);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.bitDepth, 16);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.channels, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_adopt_keeps_pipe(0.0, 6, 44100.0, 24, &fallback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(fallback.channels, 6);
}

static int runSessionOrchestrationStatePolicyTestsBase() {
    const int before = quantap::native_test::failureCount();
    testSessionOrchDefaultsAndSetters();
    testHuntStepGateCommitsSessionOrchAndLeavesLock();
    testHuntStepGatePreparingWhenCaptureRunsWithoutPlay();
    testPlayExecSessionStampsCommitToOrchAndPipe();
    testProveSessionStampsCommitToOrch();
    testHardLeaveStateCommitsToOrch();
    testKeepNotifySessionStampsCommitToOrch();
    testSessionOrchReadSnapshotCoversBoundAndUnboundBranches();
    testPipeSourceSnapshotStackRestoresOuterBindingOnUnbind();
    testDSPOffAdoptKeepsGridPipeAtMixClock();
    return quantap::native_test::failureCount() - before;
}

QUANTAP_NATIVE_BELT(SessionOrchestrationStatePolicyTests) {
    if (runSessionOrchestrationStatePolicyTestsBase() != 0) return 1;
    if (sub_SessionExecutionSnapshotPolicyTests::runSessionExecutionSnapshotPolicyTests() != 0) return 1;
    return 0;
}
