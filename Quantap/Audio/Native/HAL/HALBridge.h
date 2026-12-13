#pragma once

/// HAL C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "DACDeadline.h"
#include "MixHALDoor.h"
#include "OutputRestoreDoor.h"
#include "DACControl.h"
#include "DACQuitClose.h"
#include "EgressRateDoor.h"
#include "USBPhysicalFormatDoor.h"
#include "USBChainDoor.h"
#include "DACCardDoor.h"
#include "DeviceWatchDoor.h"
#include "DACAUHALDoor.h"
#include "PlayPathFacts.h"
#include "PlayPathDoor.h"
#include "MixHALFlow.h"
#include "OutputPolicyDoor.h"
#include "DACClockIntent.h"
#include "HALPressureDoor.h"
#include "HALPropertyDoor.h"
