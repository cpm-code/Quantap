#pragma once

#include "PipeModePlanApply.h"

void quantap_pipe_mode_plan_exec_duties(
    QuantapPipeModeExecStepSession* session,
    const QuantapPipeModeActionPlan* plan,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result);

void quantap_pipe_mode_plan_hop_duties(
    const QuantapPipeModeHopEffect* effect,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result);
