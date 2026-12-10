#pragma once

/// Tap C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#import "TapGridBins.h"
#import "TapHALDoor.h"
#import "TapInstallDescription.h"
#import "TapDepthDoor.h"
#import "TapGridWindowVoterDoor.h"
#import "TapHuntGridDoor.h"
#import "SyntheticPatternDoor.h"
#import "TapSlidingGrid.h"
