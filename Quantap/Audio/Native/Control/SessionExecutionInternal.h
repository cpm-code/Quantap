#pragma once

#include <stdint.h>

#include "GridHuntPlayExecutionBridge.h"
#include "SessionExecutionRunContext.h"
#include "SessionExecutionRunnerRun.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

void quantap_session_execution_run_grid_hunt_apply_wake(
    const QuantapGridHuntApplyWakePlan* _Nonnull plan,
    const QuantapSessionExecutionRunContext* _Nonnull runContext);

QUANTAP_C_BRIDGE_END
