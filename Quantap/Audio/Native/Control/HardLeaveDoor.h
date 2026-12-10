#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapHardLeaveTickNoop = 0,
    quantapHardLeaveTickHold = 1,
    quantapHardLeaveTickCommit = 2
};

/// Commit choreography order: mute → fanout.stop → wipe → gate.
enum {
    quantapHardLeaveCommitMute = 0,
    quantapHardLeaveCommitFanoutStop = 1,
    quantapHardLeaveCommitWipe = 2,
    quantapHardLeaveCommitGate = 3
};

int quantap_hard_leave_may_arm(int ownsLock, uint64_t armedEpoch);

/// Keep-prove release only (not musicCardNotify).
int quantap_hard_leave_may_abort_keep_prove(int proveKind, int32_t verdict);

int quantap_hard_leave_commit_hold_ticks(double sampleRate);

int quantap_hard_leave_tick_action(
    uint64_t armedEpoch,
    int ticksRemaining,
    int* _Nonnull outNextTicks);

int quantap_hard_leave_may_commit(int ownsLock);

int quantap_hard_leave_commit_phase_count(void);
int quantap_hard_leave_commit_phase_at(int index);

double quantap_hard_leave_arm_hold_sample_rate(double lockedHz, double candidateHz);

int quantap_hard_leave_force_commit_needs_mint(uint64_t armedEpoch);

enum {
    quantapHardLeaveWalkNoop = 0,
    quantapHardLeaveWalkClear = 1,
    quantapHardLeaveWalkSameRate = 2
};
int quantap_hard_leave_walk_relock_action(double fromHz, double landedHz);

enum {
    quantapHardLeaveAfterNone = 0,
    quantapHardLeaveAfterPark = 1,
    quantapHardLeaveAfterHuntStep = 2
};

enum {
    quantapHardLeaveLogArm = 0,
    quantapHardLeaveLogAbort = 1,
    quantapHardLeaveLogMute = 2,
    quantapHardLeaveLogFanoutStop = 3,
    quantapHardLeaveLogWipe = 4,
    quantapHardLeaveLogGate = 5,
    quantapHardLeaveLogWalkSameRate = 6,
    quantapHardLeaveLogNotifyKeep = 7
};

typedef struct QuantapHardLeaveState {
    uint64_t epoch;
    uint64_t armedEpoch;
    int32_t commitTicksRemaining;
    int32_t cutFrames;
    int32_t afterCommitKind;
    int32_t afterParkColdStart;
    double afterParkPreselectedHz;
    int32_t afterParkHasPreselected;
    double afterStepHz;
    uint64_t afterStepEpoch;
    int32_t committed;
    double walkFromHz;
} QuantapHardLeaveState;

typedef struct QuantapHardLeaveCommitPlan {
    int32_t clearedOnly;
    int32_t cutFrames;
    int32_t walkFromStored;
    double walkFromHz;
} QuantapHardLeaveCommitPlan;

typedef struct QuantapHardLeaveAfterCommitJob {
    int32_t kind;
    int32_t parkColdStart;
    double parkPreselectedHz;
    int32_t parkHasPreselected;
    double stepHz;
    uint64_t stepEpoch;
} QuantapHardLeaveAfterCommitJob;

void quantap_hard_leave_state_zero(QuantapHardLeaveState* state);

const char* quantap_hard_leave_log_token(int which);

int quantap_hard_leave_orchestrate_tick(
    QuantapHardLeaveState* state, int32_t* outNextTicks);

int quantap_hard_leave_orchestrate_walk_relock(
    QuantapHardLeaveState* state,
    double landedHz,
    int* outLogSameRate);

enum {
    quantapHardLeaveNotifyMixNominal = 0,
    quantapHardLeaveNotifyMonitorGone = 1,
    quantapHardLeaveNotifyMonitorBack = 2
};

enum {
    quantapHardLeaveNotifyNoop = 0,
    quantapHardLeaveNotifyProceed = 1,
    quantapHardLeaveNotifyKeep = 2
};

/// Mix Nominal never aborts (often our own write echo); MonitorGone aborts so unplug owns DAC teardown.
int quantap_hard_leave_notify_decide(
    uint64_t armedEpoch, int ownsLock, int notifyKind);

enum { quantapHardLeaveCommitExecMaxOps = 4 };

typedef struct QuantapHardLeaveCommitExecutionPlan {
    int32_t count;
    int32_t ops[quantapHardLeaveCommitExecMaxOps];
    int32_t cutFrames;
    int32_t clearedOnly;
} QuantapHardLeaveCommitExecutionPlan;

void quantap_hard_leave_commit_execution_plan(
    int ownsLock,
    int32_t cutFrames,
    QuantapHardLeaveCommitExecutionPlan* outPlan);

enum {
    quantapHardLeaveAfterJobOpSubmitPark = 1,
    quantapHardLeaveAfterJobOpSubmitStep = 2
};

enum { quantapHardLeaveAfterJobExecMaxOps = 2 };

typedef struct QuantapHardLeaveAfterCommitJobExecutionPlan {
    int32_t count;
    int32_t ops[quantapHardLeaveAfterJobExecMaxOps];
    int32_t forceColdStart;
    double stepHz;
    uint64_t stepEpoch;
    double preselectedHz;
    int32_t hasPreselected;
} QuantapHardLeaveAfterCommitJobExecutionPlan;

QUANTAP_C_BRIDGE_END
