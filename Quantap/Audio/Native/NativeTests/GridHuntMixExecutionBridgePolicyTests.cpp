#include "DACDeadline.h"
#include "GridHuntMixExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "StartIngestExecutionBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunHandle.h"
#include "NativeTestAssert.hpp"
#include "GridHuntTestHelpers.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "TapGridBins.h"
#include <cmath>

namespace sub_0 {
namespace {

int mixPlanHasFinishOp(const QuantapMixClockWriteExecutionPlan* plan) {
    if (plan == nullptr) {
        return 0;
    }
    for (int32_t index = 0; index < plan->count; ++index) {
        if (plan->ops[index] == quantapMixClockWriteOpFinishCase) {
            return 1;
        }
    }
    return 0;
}

void testParkPlanWithFade() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_park(0, kPCMRate44100, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 8);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntMixOpMuteFadeHold);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[1], quantapGridHuntMixOpHoldDownstream);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[2], quantapGridHuntMixOpWriteMixClock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[7], quantapGridHuntMixOpSetDedupedSameRateRepark);
    QUANTAP_NATIVE_EXPECT_EQ(plan.hz, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(plan.armListenTriedMask, 0);
}

void testParkPlanHeadroomForFinishOp() {
    QuantapGridHuntMixExecutionPlan faded{};
    quantap_grid_hunt_mix_execution_plan_park(0, kPCMRate48000, &faded);
    QUANTAP_NATIVE_EXPECT(faded.count + 1 <= quantapGridHuntMixExecMaxOps);
    QuantapGridHuntMixExecutionPlan deduped{};
    quantap_grid_hunt_mix_execution_plan_park(1, 96000.0, &deduped);
    QUANTAP_NATIVE_EXPECT(deduped.count + 1 <= quantapGridHuntMixExecMaxOps);
}

void testParkPlanSkipsFade() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_park(1, 96000.0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 7);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntMixOpHoldDownstreamDedup);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[1], quantapGridHuntMixOpWriteMixClock);
}

void testPushFinishCaseAppendsOp() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step(kPCMRate48000, &plan);
    const int32_t before = plan.count;
    quantap_grid_hunt_mix_execution_plan_push_finish_case(
        &plan, quantapMixSwitchRestoreLevel, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, before + 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[plan.count - 1], quantapGridHuntMixOpFinishMixClockCase);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.finishAction, quantapMixSwitchRestoreLevel);
    quantap_grid_hunt_mix_execution_plan_push_finish_case(
        &plan, quantapMixSwitchKeepPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, before + 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.finishAction, quantapMixSwitchKeepPlaying);
    QUANTAP_NATIVE_EXPECT_EQ(plan.finishSkipped, 0);
}

void testParkPlanShellAndRejectsFinishPush() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_park(0, kPCMRate44100, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_park_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_is_step_shell(&plan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
    const int32_t before = plan.count;
    quantap_grid_hunt_mix_execution_plan_push_finish_case(
        &plan, quantapMixSwitchKeepPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, before);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 0);
}

void testStepPlanForPlaybackSkipsFinishOnHoldMuted() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_mix_may_append_finish_for_playback(), 0);
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_for_playback(
        kPCMRate48000, quantapMixSwitchHoldMuted, 0, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 0);
}

// Source→Sink records no mix-clock case, so Restore does not append a finish.
void testStepPlanForPlaybackSkipsFinishOnRestore() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_mix_may_append_finish_for_playback(), 0);
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_for_playback(
        kPCMRate44100, quantapMixSwitchRestoreLevel, 1, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 0);
}

void testStepPlanWithFinishCaseBridge() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
        kPCMRate44100, quantapMixSwitchRestoreLevel, 1, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_contains_finish_op(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.shouldFinishCase, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.finishAction, quantapMixSwitchRestoreLevel);
    QUANTAP_NATIVE_EXPECT_EQ(plan.finishSkipped, 1);
    QuantapGridHuntMixExecutionPlan park{};
    quantap_grid_hunt_mix_execution_plan_park(0, kPCMRate48000, &park);
    quantap_grid_hunt_mix_execution_plan_push_finish_case(
        &park, quantapMixSwitchKeepPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(park.shouldFinishCase, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&park), 0);
}

void testStepPlanShellAllowsFinishPush() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step(kPCMRate48000, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_is_park_shell(&plan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_may_push_finish_case(&plan), 1);
}

void testStepPlanOrder() {
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step(kPCMRate48000, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 8);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapGridHuntMixOpMuteFadeHold);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[2], quantapGridHuntMixOpGateDownstreamStep);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[3], quantapGridHuntMixOpWriteMixClock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[7], quantapGridHuntMixOpArmListen);
    QUANTAP_NATIVE_EXPECT_EQ(plan.armListenTriedMask, -1);
}

void testGridHuntMayUseAllowOnceMixStartWhenNoFinishOp() {
    QuantapGridHuntMixExecutionPlan parent{};
    quantap_grid_hunt_mix_execution_plan_step(kPCMRate48000, &parent);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_may_use_allow_once_mix_start(&parent), 1);
    quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
        kPCMRate48000, quantapMixSwitchRestoreLevel, 0, &parent);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_may_use_allow_once_mix_start(&parent), 0);
}

void testNestedMixClockWritePlanSkipsFinishWhenParentHasFinishOp() {
    QuantapGridHuntMixExecutionPlan parent{};
    quantap_grid_hunt_mix_execution_plan_step_for_playback(
        kPCMRate48000, quantapMixSwitchRestoreLevel, 1, &parent);
    QuantapMixClockWriteExecutionPlan mix{};
    quantap_grid_hunt_mix_clock_write_plan_fill(
        &parent, quantapMixAuthorityGridHunt, &mix);
    QUANTAP_NATIVE_EXPECT_EQ(mix.shouldFinishCase, 0);
    QUANTAP_NATIVE_EXPECT_EQ(mixPlanHasFinishOp(&mix), 0);
}

void testStepPlanForLiveSessionSkipsFinishWithoutPublishedPlayPath() {
    quantap_play_path_clear();
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_for_live_session(
        kPCMRate48000, 1, 1, quantapMixSwitchRestoreLevel, 0, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
}

void testStepPlanForLiveSessionSkipsFinishWhenPublished() {
    quantap_play_path_clear();
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = deadline;
    quantap_play_path_publish(&bindings);
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_for_live_session(
        kPCMRate48000, 1, 1, quantapMixSwitchRestoreLevel, 1, &plan);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_mix_plan_is_step_shell(&plan) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(deadline);
}

void testStepPlanForLiveSessionSkipsFinishOnHoldMuted() {
    quantap_play_path_clear();
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = deadline;
    quantap_play_path_publish(&bindings);
    QuantapGridHuntMixExecutionPlan plan{};
    quantap_grid_hunt_mix_execution_plan_step_for_live_session(
        kPCMRate48000, 1, 1, quantapMixSwitchHoldMuted, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_mix_plan_contains_finish_op(&plan), 0);
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(deadline);
}

void testNestedMixClockWritePlanDropsFinishFieldsOnly() {
    QuantapGridHuntMixExecutionPlan parent{};
    quantap_grid_hunt_mix_execution_plan_step(kPCMRate48000, &parent);
    parent.shouldFinishCase = 1;
    parent.finishAction = quantapMixSwitchKeepPlaying;
    parent.finishSkipped = 1;
    QuantapMixClockWriteExecutionPlan mix{};
    quantap_grid_hunt_mix_clock_write_plan_fill(
        &parent, quantapMixAuthorityGridHunt, &mix);
    QUANTAP_NATIVE_EXPECT_EQ(mix.shouldFinishCase, 0);
    QUANTAP_NATIVE_EXPECT(mix.count > 0);
    QUANTAP_NATIVE_EXPECT(mix.ops[mix.count - 1] != quantapMixClockWriteOpFinishCase);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(GridHuntMixExecutionBridgePolicyTests) {
    testParkPlanWithFade();
    testParkPlanHeadroomForFinishOp();
    testParkPlanSkipsFade();
    testParkPlanShellAndRejectsFinishPush();
    testStepPlanForPlaybackSkipsFinishOnHoldMuted();
    testStepPlanForPlaybackSkipsFinishOnRestore();
    testStepPlanWithFinishCaseBridge();
    testStepPlanShellAllowsFinishPush();
    testStepPlanOrder();
    testGridHuntMayUseAllowOnceMixStartWhenNoFinishOp();
    testNestedMixClockWritePlanSkipsFinishWhenParentHasFinishOp();
    testNestedMixClockWritePlanDropsFinishFieldsOnly();
    testStepPlanForLiveSessionSkipsFinishWithoutPublishedPlayPath();
    testStepPlanForLiveSessionSkipsFinishWhenPublished();
    testStepPlanForLiveSessionSkipsFinishOnHoldMuted();
    testPushFinishCaseAppendsOp();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::grid_hunt_test;

constexpr uint64_t kStartNs = 1000000000000ull;

QuantapGridHuntDecision feedLockedSlidingOffDwell(QuantapGridHunt* hunt, double lockedHz, uint64_t startNs) {
    const int need = depthWindowProcs(lockedHz);
    uint64_t seq = 1;
    uint64_t now = startNs;
    QuantapGridHuntSensors sensors = parkSensors(lockedHz, now, seq, 1);
    for (int i = 0; i < 8; ++i) {
        if (quantap_grid_hunt_cadence_ready(hunt) == 1) {
            break;
        }
        seq += 1;
        sensors.cadenceSeq = seq;
        sensors.nowNs = now;
        now += 20000000ull;
        quantap_grid_hunt_on_window(hunt, sensors);
    }
    sensors.slidingOff = 1;
    sensors.slidingOn = 0;
    sensors.ioprocBudget = 64;
    sensors.ioprocBadCount = kPin;
    sensors.ioprocFrames = kPin;
    sensors.ioprocFirstOff = 0;
    QuantapGridHuntDecision d{};
    for (int n = 1; n <= need; ++n) {
        seq += 1;
        sensors.cadenceSeq = seq;
        sensors.nowNs = now;
        now += 30000000ull;
        d = quantap_grid_hunt_on_window(hunt, sensors);
        if (n < need) {
            QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
            QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    return d;
}

double otherWalkRate(double hz) {
    constexpr double rates[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    for (double r : rates) {
        if (std::fabs(r - hz) > 1.0) {
            return r;
        }
    }
    return 0.0;
}

double higherWalkRate(double hz) {
    constexpr double rates[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    for (double r : rates) {
        if (r > hz + 1.0) {
            return r;
        }
    }
    return 0.0;
}

void testOpeningPrePlayOneExtraDepthWindowEveryRate() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    constexpr double rates[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    for (double hz : rates) {
        const int quantum = quantap_tap_read_quantum(hz);
        const int windowFrames = quantap_grid_depth_window_frames(hz);
        QUANTAP_NATIVE_EXPECT(quantum > 0);
        QUANTAP_NATIVE_EXPECT_EQ(windowFrames, 8 * quantum);
        const int clearOut = quantap_grid_hunt_src_clear_out_windows(hz);
        QUANTAP_NATIVE_EXPECT_EQ(clearOut, quantap_grid_ioproc_count(hz, quantapIOProcDialHuntWait));
        expectCleanDialMatchesDepthWindow(hz);

        GridHuntScope messyThenClean;
        if (!messyThenClean) {
            return;
        }
        uint64_t now = kStartNs;
        uint64_t seq = 0;
        quantap_grid_hunt_arm(
            messyThenClean, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
        openCadencePark(messyThenClean, hz, now, seq);
        QuantapGridHuntDecision first{};
        for (int n = 1; n < clearOut; ++n) {
            seq += 1;
            now += (uint64_t)((double)kPin / hz * 1e9);
            QuantapGridHuntSensors s = parkSensors(hz, now, seq, 1);
            stampDirtyParkListen(s);
            first = quantap_grid_hunt_on_window(messyThenClean, s);
            QUANTAP_NATIVE_EXPECT_EQ(first.action, quantapGridHuntActionWait);
            QUANTAP_NATIVE_EXPECT_EQ(first.apply, 0);
        }
        auto playedEarly = cleanParkWindow(messyThenClean, hz, now, seq);
        QUANTAP_NATIVE_EXPECT_EQ(playedEarly.action, quantapGridHuntActionPlay);
        QUANTAP_NATIVE_EXPECT_EQ(playedEarly.apply, 1);
        GridHuntScope field;
        if (!field) {
            return;
        }
        now = kStartNs;
        seq = 0;
        quantap_grid_hunt_arm(field, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
        openCadencePark(field, hz, now, seq);
        for (int n = 1; n < clearOut; ++n) {
            seq += 1;
            now += (uint64_t)((double)kPin / hz * 1e9);
            QuantapGridHuntSensors s = parkSensors(hz, now, seq, 1);
            stampDirtyParkListen(s);
            auto d = quantap_grid_hunt_on_window(field, s);
            QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
            QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        }
        auto played = cleanParkWindow(field, hz, now, seq);
        QUANTAP_NATIVE_EXPECT_EQ(played.action, quantapGridHuntActionPlay);
        QUANTAP_NATIVE_EXPECT_EQ(played.apply, 1);
        GridHuntScope stuck;
        if (!stuck) {
            return;
        }
        now = kStartNs;
        seq = 0;
        quantap_grid_hunt_arm(stuck, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
        openCadencePark(stuck, hz, now, seq);
        const auto stepped = feedOffUntilStep(stuck, hz, seq, now, 24);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.why, quantapGridHuntWhyGridOff);
        QUANTAP_NATIVE_EXPECT_EQ(stepped.apply, 1);
        const double otherHz = otherWalkRate(hz);
        QUANTAP_NATIVE_EXPECT(otherHz > 0.0);
        GridHuntScope rung;
        if (!rung) {
            return;
        }
        const uint32_t mask = quantap_grid_hunt_mask_insert(0, otherHz);
        quantap_grid_hunt_arm(
            rung, quantapGridHuntStateHunting, hz, hz, mask, kStartNs, 0, 24);
        now = kStartNs;
        seq = 0;
        openCadencePark(rung, hz, now, seq);
        QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_tried_mask(rung) != 0);
        const auto rungStep = feedOffUntilStep(rung, hz, seq, now, 24);
        QUANTAP_NATIVE_EXPECT_EQ(rungStep.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(rungStep.why, quantapGridHuntWhyGridOff);
        GridHuntScope locked;
        if (!locked) {
            return;
        }
        quantap_grid_hunt_set_proven_rate(locked, hz);
        auto left = feedLockedSlidingOffDwell(locked, hz, kStartNs);
        QUANTAP_NATIVE_EXPECT_EQ(left.why, quantapGridHuntWhyGridOff);
        GridHuntScope miss;
        if (!miss) {
            return;
        }
        const double higher = higherWalkRate(hz);
        if (higher > 0.0) {
            quantap_grid_hunt_arm(miss, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
            QuantapGridHuntSensors s = parkSensors(hz, kStartNs, 1, 1);
            s.measuredHz = higher;
            auto jump = quantap_grid_hunt_on_window(miss, s);
            QUANTAP_NATIVE_EXPECT_EQ(jump.action, quantapGridHuntActionStep);
            QUANTAP_NATIVE_EXPECT_EQ(jump.why, quantapGridHuntWhyWrongHz);
            QUANTAP_NATIVE_EXPECT_EQ(jump.apply, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(jump.nextHz, higher);
        } else {
            quantap_grid_hunt_arm(miss, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
            QuantapGridHuntSensors s = parkSensors(hz, kStartNs, 1, 1);
            s.measuredHz = kPCMRate44100;
            auto jumpDown = quantap_grid_hunt_on_window(miss, s);
            QUANTAP_NATIVE_EXPECT_EQ(jumpDown.action, quantapGridHuntActionStep);
            QUANTAP_NATIVE_EXPECT_EQ(jumpDown.why, quantapGridHuntWhyWrongHz);
            QUANTAP_NATIVE_EXPECT_EQ(jumpDown.apply, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(jumpDown.nextHz, kPCMRate44100);
            // Proven leave still jumps either way (re-arm after Cadence-miss Step).
            quantap_grid_hunt_arm(miss, quantapGridHuntStateHunting, hz, hz, 0, kStartNs, 0, 24);
            quantap_grid_hunt_set_proven_rate(miss, hz);
            s = parkSensors(hz, kStartNs, 2, 1);
            s.measuredHz = 96000.0;
            s.musicIO = 1;
            auto leave = quantap_grid_hunt_on_window(miss, s);
            QUANTAP_NATIVE_EXPECT_EQ(leave.action, quantapGridHuntActionStep);
            QUANTAP_NATIVE_EXPECT_EQ(leave.why, quantapGridHuntWhyWrongHz);
            QUANTAP_NATIVE_EXPECT_EQ(leave.apply, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(leave.nextHz, 96000.0);
        }
    }
}

// Never sit: with Music playing, any unlocked hunting state steps within 10 s (idle Music may wait).
void testHuntNeverSitsWhileMusicPlays() {
    uint32_t triedAll = 0;
    for (double hz : {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000}) {
        triedAll = quantap_grid_hunt_mask_insert(triedAll, hz);
    }
    struct Row {
        double candidate, measured;
        uint32_t tried;
        int musicIO;
        uint64_t stepByNs;
    };
    const Row rows[] = {
        {96000.0, 96000.0, 0, 1, 10500000000ull},                     // cadence never tightens at the candidate
        {kPCMRate192000, kPCMRate44100, triedAll, 1, 10500000000ull}, // kicked back to an already-tried rate at the top rung
        {kPCMRate48000, kPCMRate44100, triedAll, 1, 10500000000ull},  // rate mismatch with the sweep exhausted
        {96000.0, 96000.0, 0, 0, 0},                                  // Music idle: waiting is fine
    };
    for (const Row& r : rows) {
        GridHuntScope hunt;
        if (!hunt) return;
        quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, r.candidate, r.candidate, r.tried, kStartNs, 0, 24);
        uint64_t stepAt = 0;
        for (uint64_t t = 0; t <= 30000000000ull && stepAt == 0; t += 250000000ull) {
            QuantapGridHuntSensors s = parkSensors(r.measured, kStartNs + t, 1, r.musicIO);
            s.ioprocBudget = 0;
            s.ioprocFrames = 0;
            const QuantapGridHuntDecision d = quantap_grid_hunt_on_window(hunt, s);
            if (d.action == quantapGridHuntActionStep && d.apply == 1) stepAt = t == 0 ? 1 : t;
        }
        if (r.stepByNs == 0) {
            QUANTAP_NATIVE_EXPECT_EQ(stepAt, uint64_t{0});
        } else {
            QUANTAP_NATIVE_EXPECT(stepAt != 0);
            QUANTAP_NATIVE_EXPECT(stepAt <= r.stepByNs);
        }
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(GridHuntOpeningPrePlayPolicyTests) {
    testOpeningPrePlayOneExtraDepthWindowEveryRate();
    testHuntNeverSitsWhileMusicPlays();
}

} // namespace sub_1
