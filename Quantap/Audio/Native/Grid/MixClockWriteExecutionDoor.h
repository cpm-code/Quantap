#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapMixClockWriteOpOpenCase = 1,
    quantapMixClockWriteOpWriteMixClock = 2,
    quantapMixClockWriteOpFinishCase = 3
};

enum { quantapMixClockWriteExecMaxOps = 4 };

typedef struct QuantapMixClockWriteExecutionPlan {
    int32_t count;
    int32_t ops[quantapMixClockWriteExecMaxOps];
    int32_t maySetAuthority;
    int32_t shouldOpenCase;
    int32_t shouldFinishCase;
    int32_t finishAction;
    int32_t finishSkipped;
} QuantapMixClockWriteExecutionPlan;

void quantap_write_mix_clock_execution_plan(
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* outPlan);

void quantap_write_mix_clock_execution_plan_for_playback(
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* outPlan);

void quantap_mix_clock_write_execution_plan_push_finish_case(void);

typedef struct QuantapMixClockLogState {
    double lastWant;
    double lastMix;
    int32_t lastAuthority;
    int32_t lastDidSet;
} QuantapMixClockLogState;

/// Returns 1 and updates `state` when the log line should emit.
int quantap_mix_clock_log_due(
    QuantapMixClockLogState* _Nonnull state,
    int maySetAuthority,
    int didSet,
    double want,
    double mix,
    int authorityCode);

enum {
    quantapMixNominalWriteAlreadyMatches = 0,
    quantapMixNominalWriteRefusedUnavailable = 1,
    quantapMixNominalWriteWrite = 2
};

typedef struct QuantapMixNominalWritePlan {
    int32_t kind;
    double target;
    double requested;
} QuantapMixNominalWritePlan;

/// `hasCurrent` 0 when Nominal Get failed. Empty `available` never refuses.
void quantap_mix_nominal_write_plan(
    int hasCurrent,
    double currentRate,
    double requested,
    const double* _Nullable available,
    int availableCount,
    QuantapMixNominalWritePlan* _Nonnull outPlan);

typedef struct QuantapMixClockFollowState {
    int32_t followsMusic;
} QuantapMixClockFollowState;

void quantap_mix_clock_follow_publish(QuantapMixClockFollowState* _Nonnull state, int followsMusic);
int quantap_mix_clock_follow_reads(const QuantapMixClockFollowState* _Nonnull state);
void quantap_mix_clock_follow_bind(QuantapMixClockFollowState* _Nullable state);
void quantap_mix_clock_follow_unbind(QuantapMixClockFollowState* _Nullable state);
int quantap_mix_clock_follow_bound_reads(void);

QUANTAP_C_BRIDGE_END
