#pragma once

/// Spectrum and VU meter C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#import "SpectrumFFT.h"
#import "MeterSyntheticDoor.h"
#import "SharedMeterBufferDoor.h"
#import "SpectrumSharedBufferDoor.h"
#import "SpectrumTraceBuild.h"
#import "SpectrumPumpExecuteDoor.h"
#import "SpectrumPumpPublishDoor.h"
#import "AnalyserUtilityGatherDoor.h"
#import "SpectrumPolicyDoor.h"
#import "LiveMeterPaintDoor.h"
#import "SpectrumKnobPaintDoor.h"
