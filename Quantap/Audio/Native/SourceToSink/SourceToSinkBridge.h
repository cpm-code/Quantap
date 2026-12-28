#pragma once

/// SourceToSink C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "SourceToSink.h"
#include "SourceToSinkLiveDSP.h"
#include "SilenceKindBridge.h"
