#pragma once

/// Tap C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "TapGridBins.h"
#include "TapHALBridge.h"
#include "TapInstallDescription.h"
#include "TapDepthBridge.h"
#include "TapGridWindowVoterBridge.h"
#include "TapHuntGridBridge.h"
#include "SyntheticPatternBridge.h"
#include "TapSlidingGrid.h"
