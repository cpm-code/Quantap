#include "NativeTestAssert.hpp"
#include "PipeModeDoor.h"
#include "TrackRateNotify.h"
#include "AudioDeadlinePolicy.h"

#include <cmath>

namespace {

void testHandoffGates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_source_rate_confirmed(1, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_source_rate_confirmed(1, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_source_rate_confirmed(0, kPCMRate44100), 0);
    uint64_t timeoutNs = 0;
    uint64_t periodNs = 0;
    quantap_pipe_mode_source_wait_budget(&timeoutNs, &periodNs);
    QUANTAP_NATIVE_EXPECT_EQ(timeoutNs, 3ull * 1000ull * 1000ull * 1000ull);
    QUANTAP_NATIVE_EXPECT_EQ(periodNs, 50ull * 1000ull * 1000ull);
    quantap_pipe_mode_source_wait_budget(nullptr, nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_configure_on(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_configure_on(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_configure_without_source(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_configure_without_source(1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_arms_session_before_source_confirm(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_arms_session_before_source_confirm(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_arms_session_before_source_confirm(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_arms_session_before_source_confirm(1, 0, 0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_open(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_open(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_open(1, 1), 1);
}

void testMayPerform() {
    uint32_t done = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepWaitSourceRate, done, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepConfigure, done, 1, 0), 0);

    done |= (1u << quantapPipeModeStepWaitSourceRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepConfigure, done, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepConfigure, done, 1, 0), 1);

    done |= (1u << quantapPipeModeStepConfigure);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepWaitDACReadyHeld, done, 0, 0), 1);

    done |= (1u << quantapPipeModeStepWaitDACReadyHeld);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepPlayZeroWipeOpen, done, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_perform(quantapPipeModeStepPlayZeroWipeOpen, done, 0, 1), 1);
}

void testEgress() {
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_pipe_mode_egress_rate(kPCMRate44100, 4, 0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_pipe_mode_egress_rate(kPCMRate44100, 4, 1), kPCMRate176400);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_pipe_mode_egress_rate(kPCMRate44100, 1, 1), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_pipe_mode_egress_rate(0.0, 4, 1), 0.0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_rates_match(kPCMRate48000, 48000.999), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_rates_match(kPCMRate48000, 48001.0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_all_match(kPCMRate44100, kPCMRate44100, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_all_match(kPCMRate44100, kPCMRate44100, kPCMRate48000, kPCMRate44100), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_should_assert_ready_quad(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_should_assert_ready_quad(-1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_should_assert_ready_quad(kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_should_assert_ready_quad(0, kPCMRate44100), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_programmed_triple_matches(kPCMRate44100, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_programmed_triple_matches(0.0, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_programmed_triple_matches(kPCMRate44100, kPCMRate48000, kPCMRate44100), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_request_confirm_adopt_egress(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_request_confirm_adopt_egress(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_request_confirm_adopt_egress(0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_program_pipe_ready_usb(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_may_program_pipe_ready_usb(1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_restore_playback_after_ready(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_restore_playback_after_ready(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_may_restore_playback_after_ready(0, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_ignores_duplicate_click(1, quantapPipeModeTransitioningOn), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_ignores_duplicate_click(0, quantapPipeModeTransitioningOff), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_ignores_duplicate_click(1, quantapPipeModeMixReady), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_ignores_duplicate_click(0, quantapPipeModeTransitioningOn), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_code_from_product(quantapPipeModeTransitioningOn),
        quantapPipeModeTransitioningOn);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_product_from_code(quantapPipeModeMixTimesLReady),
        quantapPipeModeMixTimesLReady);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_code_from_product(99), quantapPipeModeMixReady);

    (void)quantap_pcm_min_rate;
}

} // namespace

void testDSPOffRestampBudget() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_pipe_ready_off_play_usb_sets(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_rebuild_usb_sets(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_rebuild_usb_sets(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_rebuild_usb_sets(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_rebuild_usb_sets(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_usb_sets_per_off_toggle(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_usb_sets_across_generations(3, 1), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_off_restamp_usb_sets_across_generations(-1, 1), 0);
}

void testRemoteProfileDSPIntentAndTruth() {
    int show = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_profile_dsp_intent_resolve(1, 1, 0, &show), quantapRemoteProfileDSPIntentOn);
    QUANTAP_NATIVE_EXPECT_EQ(show, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_profile_dsp_intent_resolve(1, 1, 1, &show), quantapRemoteProfileDSPIntentKeep);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_profile_dsp_intent_resolve(0, 1, 1, &show), quantapRemoteProfileDSPIntentOff);
    QUANTAP_NATIVE_EXPECT_EQ(show, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_profile_dsp_intent_resolve(0, 0, 0, &show), quantapRemoteProfileDSPIntentKeep);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_persisted_want_on(1, 1, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_persisted_want_on(0, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_persisted_want_on(0, 0, 0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_persisted_want_on(0, 1, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_persisted_want_on(0, 0, 0, 0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_uid_needs_heal(1, 0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_uid_needs_heal(0, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_ready_mirrors_match(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_ready_mirrors_match(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_intent_ready_mirrors_match(1, 1, 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(0, 0, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(1, 0, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(0, 1, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(0, 0, 1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(0, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_cold_start_dac_usb_should_defer(0, 0, 0, 1, 1), 0);
}

void testExecNextAndDecide() {
    int32_t step = -1;
    int32_t point = -1;
    // On, not streaming: mute then straight to prepare (no Source wait).
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_exec_next(1, 1, 0, 0, &step, &point), 4);
    QUANTAP_NATIVE_EXPECT_EQ(step, quantapPipeModeExecStepPrepareOn);
    // Revert / hold at configure ends the plan.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_next(1, 3, 1, quantapPipeModeExecActionRevertOn, &step, &point), -1);
    QUANTAP_NATIVE_EXPECT_EQ(step, quantapPipeModeExecStepNone);

    const int32_t cfg = quantapPipeModeExecPointConfigure;
    const int32_t commit = quantapPipeModeExecPointCommit;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(cfg, 1, 2, 2, 1, 0), quantapPipeModeExecActionConfigureOn);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(cfg, 1, 2, 2, 0, 0), quantapPipeModeExecActionRevertOn);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(cfg, 1, 2, 3, 0, 0), quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(cfg, 1, 2, 3, 1, 0), quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 1, 2, 2, 1, 1), quantapPipeModeExecActionCommitReady);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 1, 2, 2, 1, 0), quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 1, 2, 3, 1, 1), quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 0, 2, 2, 0, 0), quantapPipeModeExecActionCommitReady);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 0, 2, 2, 0, 1), quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide(commit, 0, 2, 3, 0, 0), quantapPipeModeExecActionHoldDownstream);
}

void testExecDecidePlanDuties() {
    QuantapPipeModeActionPlan plan{};
    const int32_t cfg = quantapPipeModeExecPointConfigure;
    const int32_t commit = quantapPipeModeExecPointCommit;

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(cfg, 1, 2, 2, 1, 0, 0, &plan),
        quantapPipeModeExecActionConfigureOn);
    uint32_t onBody = quantapPipeModeActionDutySetUpsampling;
    onBody |= quantapPipeModeActionDutyAllowOversampledClock;
    onBody |= quantapPipeModeActionDutyApplyDSPMultiplier;
    onBody |= quantapPipeModeActionDutyRefreshTapEgressLead;
    onBody |= quantapPipeModeActionDutyAdoptDSPLastStage;
    onBody |= quantapPipeModeActionDutyPushDSPSettings;
    onBody |= quantapPipeModeActionDutyApplyRememberedMusicChain;
    onBody |= quantapPipeModeActionDutyTryApplyOutputVolume;
    onBody |= quantapPipeModeActionDutyApplyLiveBuffer;
    QUANTAP_NATIVE_EXPECT_EQ(plan.duties, onBody);
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeMode, 0);

    // deferShrink drops live-buffer duty only.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(cfg, 1, 2, 2, 1, 0, 1, &plan),
        quantapPipeModeExecActionConfigureOn);
    QUANTAP_NATIVE_EXPECT_EQ(plan.duties, onBody & ~uint32_t(quantapPipeModeActionDutyApplyLiveBuffer));

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(cfg, 1, 2, 2, 0, 0, 0, &plan),
        quantapPipeModeExecActionRevertOn);
    uint32_t revertBody = quantapPipeModeActionDutyClearUpsampling;
    revertBody |= quantapPipeModeActionDutyArmOffOversampleGate;
    revertBody |= quantapPipeModeActionDutySetMultiplierOne;
    revertBody |= quantapPipeModeActionDutyBumpPipeGeneration;
    revertBody |= quantapPipeModeActionDutySetPipeMode;
    revertBody |= quantapPipeModeActionDutySetHoldCauseMixHuntWait;
    revertBody |= quantapPipeModeActionDutyHoldDownstream;
    revertBody |= quantapPipeModeActionDutyPushDSPSettings;
    QUANTAP_NATIVE_EXPECT_EQ(plan.duties, revertBody);
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeMode, quantapPipeModeMixReady);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(cfg, 1, 2, 3, 1, 0, 0, &plan),
        quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(plan.duties, uint32_t(quantapPipeModeActionDutyHoldDownstream));
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeMode, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(commit, 1, 2, 2, 1, 1, 0, &plan),
        quantapPipeModeExecActionCommitReady);
    QUANTAP_NATIVE_EXPECT_EQ(
        plan.duties,
        uint32_t(quantapPipeModeActionDutyCommitPipeMode | quantapPipeModeActionDutyLogCommit));
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeMode, quantapPipeModeMixTimesLReady);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(commit, 0, 2, 2, 0, 0, 0, &plan),
        quantapPipeModeExecActionCommitReady);
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeMode, quantapPipeModeMixReady);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_decide_plan(commit, 1, 2, 2, 1, 0, 0, &plan),
        quantapPipeModeExecActionHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(plan.duties, uint32_t(quantapPipeModeActionDutyHoldDownstream));
}

int runPipeModeDoorPolicyTestsMore();

QUANTAP_NATIVE_BELT(PipeModeDoorPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testHandoffGates();
    testMayPerform();
    testEgress();
    testDSPOffRestampBudget();
    testRemoteProfileDSPIntentAndTruth();
    testExecNextAndDecide();
    testExecDecidePlanDuties();
    if (runPipeModeDoorPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testSourceSnapshot() {
    QuantapPipeSourceSnapshot snapshot{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_phase(&snapshot), quantapTrackRatePhaseIdle);
    // Lock-owning phases with a live rate confirm; hunting / held do not.
    quantap_pipe_source_snapshot_publish(&snapshot, quantapTrackRatePhasePlaying, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_phase(&snapshot), quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_locked_hz(&snapshot), 96000.0);
    quantap_pipe_source_snapshot_publish(&snapshot, quantapTrackRatePhaseHandingOff, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 1);
    quantap_pipe_source_snapshot_publish(&snapshot, quantapTrackRatePhaseHunting, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 0);
    quantap_pipe_source_snapshot_publish(&snapshot, quantapTrackRatePhaseHeld, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 0);
    quantap_pipe_source_snapshot_publish(&snapshot, quantapTrackRatePhasePlaying, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_source_snapshot_confirmed(&snapshot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(snapshot.sequence % 2, 0u);
}

void testDACFailLeavesALiveHandoff() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(0, 1, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 0, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, kPCMRate705600), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, kPCMRate88200), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate48000, kPCMRate192000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, kPCMRate352800), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, kPCMRate96000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, kPCMRate44100, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_dac_fail_leaves_live(1, 1, 0.0, kPCMRate44100), 0);
}

void testPipeProcessHopForPipe() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_process_hop_for_pipe(0, 0), quantapPipeProcessHopDirect);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_process_hop_for_pipe(1, 0), quantapPipeProcessHopDirect);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_process_hop_for_pipe(0, 1), quantapPipeProcessHopNoop);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_process_hop_for_pipe(1, 1), quantapPipeProcessHopDSP);
}

} // namespace

int runPipeModeDoorPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSourceSnapshot();
    testDACFailLeavesALiveHandoff();
    testPipeProcessHopForPipe();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runPipeModeDoorPolicyTestsMore() { return more_section::runPipeModeDoorPolicyTestsMore(); }
