#pragma once

#include "HardLeaveCommitExecution.h"
#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

void quantap_hard_leave_commit_apply_mute(
    const QuantapHardLeaveCommitBindings* _Nullable bindings,
    const char* _Nonnull reason);

void quantap_hard_leave_commit_apply_fanout_stop(
    const QuantapHardLeaveCommitBindings* _Nullable bindings);

void quantap_hard_leave_commit_apply_wipe(
    const QuantapHardLeaveCommitBindings* _Nullable bindings,
    int32_t cutFrames);

void quantap_hard_leave_commit_apply_gate(
    const QuantapHardLeaveCommitBindings* _Nullable bindings,
    const char* _Nonnull reason,
    QuantapHardLeaveCommitGateState* _Nullable outState);

QUANTAP_C_BRIDGE_END
