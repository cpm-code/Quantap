#pragma once

/// Support C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#import "PCMRingDoor.h"
#import "PCMRingMeterDoor.h"
#import "QuantapRTLog.h"
#import "QuantapRTLogDrainDoor.h"
#import "AudioDeadline.h"
#import "AudioTimingDoor.h"
#import "PolicyTables.h"
#import "PolicyTablesAudio.h"
#import "PCMRateConverter.h"
#import "QuantapVersionDoor.h"
#import "QuantapTestHooks.h"
