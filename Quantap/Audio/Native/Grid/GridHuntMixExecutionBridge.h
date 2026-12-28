#pragma once

#include <stdint.h>

#include "MixClockWriteExecutionBridge.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QuantapSessionExecutionRunHandle QuantapSessionExecutionRunHandle;

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Opcode order for hunt park/step mix HAL; the host runs the ops.
enum {
    quantapGridHuntMixOpNone = 0,
    quantapGridHuntMixOpHoldDownstreamDedup = 1,
    quantapGridHuntMixOpMuteFadeHold = 2,
    quantapGridHuntMixOpHoldDownstream = 3,
    quantapGridHuntMixOpGateDownstreamStep = 10,
    quantapGridHuntMixOpWriteMixClock = 4,
    quantapGridHuntMixOpResetGridRamp = 5,
    quantapGridHuntMixOpRebuildPack = 6,
    quantapGridHuntMixOpRefreshTapNative = 7,
    quantapGridHuntMixOpArmListen = 8,
    quantapGridHuntMixOpSetDedupedSameRateRepark = 9,
    quantapGridHuntMixOpFinishMixClockCase = 11
};

enum { quantapGridHuntMixExecMaxOps = 12 };

typedef struct QuantapGridHuntMixExecutionPlan {
    int32_t count;
    int32_t ops[quantapGridHuntMixExecMaxOps];
    double hz;
    int32_t armListenTriedMask;
    int32_t shouldFinishCase;
    int32_t finishAction;
    int32_t finishSkipped;
    int32_t shellKind;
    int32_t hasFinishCase;
} QuantapGridHuntMixExecutionPlan;

void quantap_grid_hunt_mix_execution_plan_park(
    int skipsFade,
    double candidateHz,
    QuantapGridHuntMixExecutionPlan* outPlan);

void quantap_grid_hunt_mix_execution_plan_step(
    double candidateHz,
    QuantapGridHuntMixExecutionPlan* outPlan);

/// Step shell only; park shells reject finish append via `may_push_finish_case`.
void quantap_grid_hunt_mix_execution_plan_step_with_finish_case(
    double candidateHz,
    int action,
    int skipped,
    QuantapGridHuntMixExecutionPlan* _Nullable outPlan);

/// 1 when a step shell may append finish for this mix-follow playback action.
int32_t quantap_grid_hunt_mix_may_append_finish_for_playback(void);

/// Step shell; appends finish only when `may_append_finish_for_playback`.
void quantap_grid_hunt_mix_execution_plan_step_for_playback(
    double candidateHz,
    int32_t playback_action,
    int32_t skipped,
    QuantapGridHuntMixExecutionPlan* _Nullable outPlan);

/// Step shell; finishes only when streaming, TAP armed, play path published, and playback allows.
void quantap_grid_hunt_mix_execution_plan_step_for_live_session(
    double candidateHz,
    int32_t streaming,
    int32_t tap_io_armed,
    int32_t playback_action,
    int32_t skipped,
    QuantapGridHuntMixExecutionPlan* _Nullable outPlan);

void quantap_grid_hunt_mix_execution_plan_push_finish_case(
    QuantapGridHuntMixExecutionPlan* _Nullable plan,
    int action,
    int skipped);

/// 1 when plan already includes `quantapGridHuntMixOpFinishMixClockCase`.
int32_t quantap_grid_hunt_mix_plan_contains_finish_op(
    const QuantapGridHuntMixExecutionPlan* _Nullable plan);

/// 1 for step shells (`GateDownstreamStep`); park shells are identified by re-park op.
int32_t quantap_grid_hunt_mix_plan_is_step_shell(
    const QuantapGridHuntMixExecutionPlan* _Nullable plan);

int32_t quantap_grid_hunt_mix_plan_is_park_shell(
    const QuantapGridHuntMixExecutionPlan* _Nullable plan);

int32_t quantap_grid_hunt_mix_may_append_park_finish_case(void);

/// Honors `quantap_grid_hunt_mix_may_append_park_finish_case` on park shells.
int32_t quantap_grid_hunt_mix_may_push_finish_case(
    const QuantapGridHuntMixExecutionPlan* _Nullable plan);

/// 0 when parent grid-hunt mix plan already carries a finish op (use nested mix write).
int32_t quantap_grid_hunt_mix_may_use_allow_once_mix_start(
    const QuantapGridHuntMixExecutionPlan* _Nullable parent);

/// Nested `WriteMixClock` segment: `write_for_playback` only when parent has finish
/// fields but no `FinishMixClockCase` op (else plain write — finish op owns mailbox).
void quantap_grid_hunt_mix_clock_write_plan_fill(
    const QuantapGridHuntMixExecutionPlan* _Nullable parent,
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* _Nullable outPlan);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
