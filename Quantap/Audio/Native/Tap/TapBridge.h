#pragma once

/// Tap C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "TapGridBins.h"
#include "TapHALDoor.h"
#include "TapInstallDescription.h"
#include "TapDepthDoor.h"
#include "TapGridWindowVoterDoor.h"
#include "TapHuntGridDoor.h"
#include "SyntheticPatternDoor.h"
#include "TapSlidingGrid.h"
