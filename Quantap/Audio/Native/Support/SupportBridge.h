#pragma once

/// Support C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "PCMRingBridge.h"
#include "PCMRingMeterBridge.h"
#include "QuantapRTLog.h"
#include "QuantapRTLogDrainBridge.h"
#include "AudioDeadline.h"
#include "AudioTimingBridge.h"
#include "PolicyTables.h"
#include "PolicyTablesAudio.h"
#include "PCMRateConverter.h"
#include "QuantapVersionBridge.h"
#include "QuantapTestHooks.h"
