#pragma once

/// HTTP, SSDP, and UPnP bridges. The audio bridging header imports this once.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
/// Includes are same-dir so `check-naming.py` bridged_headers() resolves them.
/// The non-Music resampler stays on the audio header (`PCMRateConverter.h`).
#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "HTTPFetchBridge.h"
#include "UPnPControlBridge.h"
#include "SSDPWireBridge.h"
#include "HTTPStreamMath.h"
#include "UPnPBridge.h"
#include "RendererCapabilitiesBridge.h"
#include "HTTPIdleRearm.h"
#include "HTTPStreamPresentationBridge.h"
