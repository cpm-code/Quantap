#pragma once

/// Spectrum and VU meter C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "SpectrumFFT.h"
#include "MeterSyntheticBridge.h"
#include "SharedMeterBufferBridge.h"
#include "SpectrumSharedBufferBridge.h"
#include "SpectrumTraceBuild.h"
#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpPublishBridge.h"
#include "AnalyserUtilityGatherBridge.h"
#include "SpectrumPolicyBridge.h"
#include "LiveMeterPresentationBridge.h"
#include "SpectrumParameterPresentationBridge.h"
