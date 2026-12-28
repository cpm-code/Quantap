#pragma once

/// Control and Session Execution C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "SessionExecutionABI.h"
#include "Control.h"
#include "KeepLeaveBridge.h"
#include "HardLeaveBridge.h"
#include "SessionOrchestrationBridge.h"
