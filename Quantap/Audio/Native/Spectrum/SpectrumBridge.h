#pragma once

/// Spectrum and VU meter C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "SpectrumFFT.h"
#include "MeterSyntheticDoor.h"
#include "SharedMeterBufferDoor.h"
#include "SpectrumSharedBufferDoor.h"
#include "SpectrumTraceBuild.h"
#include "SpectrumPumpExecuteDoor.h"
#include "SpectrumPumpPublishDoor.h"
#include "AnalyserUtilityGatherDoor.h"
#include "SpectrumPolicyDoor.h"
#include "LiveMeterPaintDoor.h"
#include "SpectrumKnobPaintDoor.h"
