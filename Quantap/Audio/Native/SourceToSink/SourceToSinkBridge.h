#pragma once

/// SourceToSink C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "SourceToSink.h"
#include "SourceToSinkLiveDSP.h"
#include "SilenceKindDoor.h"
