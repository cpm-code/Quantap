#pragma once

/// HAL C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#import "DACDeadline.h"
#import "MixHALDoor.h"
#import "OutputRestoreDoor.h"
#import "DACControl.h"
#import "DACQuitClose.h"
#import "EgressRateDoor.h"
#import "USBPhysicalFormatDoor.h"
#import "USBChainDoor.h"
#import "DACCardDoor.h"
#import "DeviceWatchDoor.h"
#import "DACAUHALDoor.h"
#import "PlayPathFacts.h"
#import "PlayPathDoor.h"
#import "MixHALFlow.h"
#import "OutputPolicyDoor.h"
#import "DACClockIntent.h"
#import "HALPressureDoor.h"
#import "HALPropertyDoor.h"
