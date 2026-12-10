#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Routed `quantap_host_perform` families (non-overlapping duty id ranges).
enum {
    quantapHostPipePerformFamilyUnknown = 0,
    quantapHostPipePerformFamilyDSPPrepareCommit = 7,
    quantapHostPipePerformFamilyPipeMuteSwitch = 8,
    quantapHostPipePerformFamilyPackedPipeRebuild = 9,
    quantapHostPipePerformFamilyDSPTapClockAdopt = 17,
    quantapHostPipePerformFamilyDSPMultiplier = 22,
    quantapHostPipePerformFamilyPipeCommit = 23,
    quantapHostPipePerformFamilyPipeReadyHandoff = 24,
    quantapHostPipePerformFamilyReadyOutput = 26,
    quantapHostPipePerformFamilyEgress = 27,
    quantapHostPipePerformFamilyPipeModeHop = 28,
    quantapHostPipePerformFamilyPipeModeExec = 29,
    /// Pipeline HTTP / downstream pipe / restore facts (no perform range).
    quantapHostPipePerformFamilySessionSampleAux = 35
};

int32_t quantap_host_pipe_perform_family(int32_t action);
/// Maps `quantapHostSample*` kind to the same family id as perform routing.
int32_t quantap_host_pipe_sample_family(int32_t kind);
/// 1 when the action is routed to a session `hostPerform*` family (not unknown).
int32_t quantap_host_pipe_session_perform_routed(int32_t action);
/// 1 when sample kind maps to a known host sample family.
int32_t quantap_host_pipe_sample_routed(int32_t kind);
/// 1 for PipeMode step host performs (918–922).
int32_t quantap_host_pipe_perform_is_pipe_mode_exec_step(int32_t action);
/// 1 for PipeMode exec duty host performs (900–917).
int32_t quantap_host_pipe_perform_is_pipe_mode_exec_duty(int32_t action);
/// 1 when the host `hostPerform` body is intentionally empty for this family.
int32_t quantap_host_pipe_perform_family_is_swift_no_op(int32_t family);
/// 1 when the host `hostPerform` may return without side effects for this opcode.
int32_t quantap_host_pipe_perform_action_is_swift_no_op(int32_t action);

QUANTAP_C_BRIDGE_END
