#pragma once

/// Support C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "PCMRingDoor.h"
#include "PCMRingMeterDoor.h"
#include "QuantapRTLog.h"
#include "QuantapRTLogDrainDoor.h"
#include "AudioDeadline.h"
#include "AudioTimingDoor.h"
#include "PolicyTables.h"
#include "PolicyTablesAudio.h"
#include "PCMRateConverter.h"
#include "QuantapVersionDoor.h"
#include "QuantapTestHooks.h"
