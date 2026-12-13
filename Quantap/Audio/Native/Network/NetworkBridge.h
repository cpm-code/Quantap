#pragma once

/// HTTP, SSDP, and UPnP doors. The audio bridging header imports this once.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
/// Includes are same-dir so `check-naming.py` bridged_headers() resolves them.
/// The non-Music resampler stays on the audio header (`PCMRateConverter.h`).
#include "HTTPServeDoor.h"
#include "HTTPWireDoor.h"
#include "HTTPFetchDoor.h"
#include "UPnPControlDoor.h"
#include "SSDPWireDoor.h"
#include "HTTPStreamMath.h"
#include "UPnPDoor.h"
#include "RendererCapabilitiesDoor.h"
#include "HTTPIdleRearm.h"
#include "HTTPStreamPaintDoor.h"
