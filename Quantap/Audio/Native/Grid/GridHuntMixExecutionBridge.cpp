#include "GridHuntMixExecutionBridge.h"

#include "MixClockWriteExecutionBridge.h"
#include "MixPlaybackBridge.h"
#include "StartIngestExecutionBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRun.h"

#include <cstring>

namespace {

void push(QuantapGridHuntMixExecutionPlan* plan, int op) {
    if (plan == nullptr || plan->count >= quantapGridHuntMixExecMaxOps) {
        return;
    }
    plan->ops[plan->count++] = op;
}

void resetPlan(QuantapGridHuntMixExecutionPlan* plan, double hz) {
    std::memset(plan, 0, sizeof(*plan));
    plan->hz = hz;
}

int planHasOp(const QuantapGridHuntMixExecutionPlan* plan, int32_t op) {
    if (plan == nullptr) {
        return 0;
    }
    for (int32_t index = 0; index < plan->count; ++index) {
        if (plan->ops[index] == op) {
            return 1;
        }
    }
    return 0;
}

} // namespace

extern "C" {

int32_t quantap_grid_hunt_mix_plan_contains_finish_op(
    const QuantapGridHuntMixExecutionPlan* plan) {
    if (plan == nullptr) {
        return 0;
    }
    if (plan->hasFinishCase != 0) {
        return 1;
    }
    return planHasOp(plan, quantapGridHuntMixOpFinishMixClockCase);
}

int32_t quantap_grid_hunt_mix_plan_is_step_shell(
    const QuantapGridHuntMixExecutionPlan* plan) {
    if (plan == nullptr) {
        return 0;
    }
    if (plan->shellKind != 0) {
        return plan->shellKind == 2 ? 1 : 0;
    }
    return planHasOp(plan, quantapGridHuntMixOpGateDownstreamStep);
}

int32_t quantap_grid_hunt_mix_plan_is_park_shell(const QuantapGridHuntMixExecutionPlan* plan) {
    if (plan == nullptr) {
        return 0;
    }
    if (plan->shellKind != 0) {
        return plan->shellKind == 1 ? 1 : 0;
    }
    if (planHasOp(plan, quantapGridHuntMixOpGateDownstreamStep) != 0) {
        return 0;
    }
    return planHasOp(plan, quantapGridHuntMixOpSetDedupedSameRateRepark) != 0 ||
           planHasOp(plan, quantapGridHuntMixOpHoldDownstreamDedup) != 0 ||
           (planHasOp(plan, quantapGridHuntMixOpResetGridRamp) != 0 &&
            planHasOp(plan, quantapGridHuntMixOpWriteMixClock) != 0);
}

int32_t quantap_grid_hunt_mix_may_push_finish_case(
    const QuantapGridHuntMixExecutionPlan* plan) {
    if (plan == nullptr) {
        return 0;
    }
    if (plan->count >= quantapGridHuntMixExecMaxOps) {
        return 0;
    }
    if (quantap_grid_hunt_mix_plan_is_park_shell(plan) != 0 &&
        quantap_grid_hunt_mix_may_append_park_finish_case() == 0) {
        return 0;
    }
    return 1;
}

void quantap_grid_hunt_mix_execution_plan_park(
    int skipsFade,
    double candidateHz,
    QuantapGridHuntMixExecutionPlan* outPlan) {
    resetPlan(outPlan, candidateHz);
    outPlan->shellKind = 1;
    outPlan->armListenTriedMask = 0;
    if (skipsFade != 0) {
        push(outPlan, quantapGridHuntMixOpHoldDownstreamDedup);
    } else {
        push(outPlan, quantapGridHuntMixOpMuteFadeHold);
        push(outPlan, quantapGridHuntMixOpHoldDownstream);
    }
    push(outPlan, quantapGridHuntMixOpWriteMixClock);
    push(outPlan, quantapGridHuntMixOpResetGridRamp);
    push(outPlan, quantapGridHuntMixOpRebuildPack);
    push(outPlan, quantapGridHuntMixOpRefreshTapNative);
    push(outPlan, quantapGridHuntMixOpArmListen);
    push(outPlan, quantapGridHuntMixOpSetDedupedSameRateRepark);
}

void quantap_grid_hunt_mix_execution_plan_step(
    double candidateHz,
    QuantapGridHuntMixExecutionPlan* outPlan) {
    resetPlan(outPlan, candidateHz);
    outPlan->shellKind = 2;
    outPlan->armListenTriedMask = -1; // host reads tried_mask from hunt at arm time
    push(outPlan, quantapGridHuntMixOpMuteFadeHold);
    push(outPlan, quantapGridHuntMixOpHoldDownstream);
    push(outPlan, quantapGridHuntMixOpGateDownstreamStep);
    push(outPlan, quantapGridHuntMixOpWriteMixClock);
    push(outPlan, quantapGridHuntMixOpRebuildPack);
    push(outPlan, quantapGridHuntMixOpRefreshTapNative);
    push(outPlan, quantapGridHuntMixOpResetGridRamp);
    push(outPlan, quantapGridHuntMixOpArmListen);
}

void quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
    double candidateHz,
    int action,
    int skipped,
    QuantapGridHuntMixExecutionPlan* outPlan) {
    quantap_grid_hunt_mix_execution_plan_step(candidateHz, outPlan);
    quantap_grid_hunt_mix_execution_plan_push_finish_case(outPlan, action, skipped);
}

int32_t quantap_grid_hunt_mix_may_append_park_finish_case(void) {
    return 0;
}

int32_t quantap_grid_hunt_mix_may_append_finish_for_playback(void) {
    return 0;
}

void quantap_grid_hunt_mix_execution_plan_step_for_playback(
    double candidateHz,
    int32_t playback_action,
    int32_t skipped,
    QuantapGridHuntMixExecutionPlan* outPlan) {
    if (outPlan == nullptr) {
        return;
    }
    if (quantap_grid_hunt_mix_may_append_finish_for_playback() != 0) {
        quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
            candidateHz, playback_action, skipped, outPlan);
        return;
    }
    quantap_grid_hunt_mix_execution_plan_step(candidateHz, outPlan);
}

void quantap_grid_hunt_mix_execution_plan_step_for_live_session(
    double candidateHz,
    int32_t streaming,
    int32_t tap_io_armed,
    int32_t playback_action,
    int32_t skipped,
    QuantapGridHuntMixExecutionPlan* outPlan) {
    if (outPlan == nullptr) {
        return;
    }
    if (streaming != 0 && tap_io_armed != 0 && quantap_play_path_is_published() != 0 &&
        quantap_grid_hunt_mix_may_append_finish_for_playback() != 0) {
        quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
            candidateHz, playback_action, skipped, outPlan);
        return;
    }
    quantap_grid_hunt_mix_execution_plan_step(candidateHz, outPlan);
}

void quantap_grid_hunt_mix_execution_plan_push_finish_case(
    QuantapGridHuntMixExecutionPlan* plan,
    int action,
    int skipped) {
    if (plan == nullptr) {
        return;
    }
    if (quantap_grid_hunt_mix_may_push_finish_case(plan) == 0) {
        return;
    }
    plan->shouldFinishCase = 1;
    plan->finishAction = action;
    plan->finishSkipped = skipped != 0 ? 1 : 0;
    if (plan->hasFinishCase != 0 || planHasOp(plan, quantapGridHuntMixOpFinishMixClockCase) != 0) {
        plan->hasFinishCase = 1;
        return;
    }
    plan->hasFinishCase = 1;
    push(plan, quantapGridHuntMixOpFinishMixClockCase);
}

int32_t quantap_grid_hunt_mix_may_use_allow_once_mix_start(
    const QuantapGridHuntMixExecutionPlan* parent) {
    if (parent != nullptr && parent->shouldFinishCase != 0 &&
        quantap_grid_hunt_mix_plan_contains_finish_op(parent) != 0) {
        return 0;
    }
    return 1;
}

void quantap_grid_hunt_mix_clock_write_plan_fill(
    const QuantapGridHuntMixExecutionPlan* parent,
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* outPlan) {
    if (outPlan == nullptr) {
        return;
    }
    if (parent != nullptr && parent->shouldFinishCase != 0 &&
        quantap_grid_hunt_mix_plan_contains_finish_op(parent) == 0) {
        quantap_write_mix_clock_execution_plan_for_playback(authorityCode, outPlan);
        return;
    }
    quantap_write_mix_clock_execution_plan(
        authorityCode, outPlan);
}

} // extern "C"
