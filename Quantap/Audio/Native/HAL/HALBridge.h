#pragma once

/// HAL C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "DACDeadline.h"
#include "MixHALBridge.h"
#include "OutputRestoreBridge.h"
#include "DACControl.h"
#include "DACQuitClose.h"
#include "EgressRateBridge.h"
#include "USBPhysicalFormatBridge.h"
#include "USBChainBridge.h"
#include "DACCardBridge.h"
#include "DeviceWatchBridge.h"
#include "DACAUHALBridge.h"
#include "PlayPathFacts.h"
#include "MixHALFlow.h"
#include "OutputPolicyBridge.h"
#include "DACClockIntent.h"
#include "HALPressureBridge.h"
#include "HALPropertyBridge.h"
