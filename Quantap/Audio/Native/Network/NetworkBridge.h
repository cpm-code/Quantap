#pragma once

/// HTTP, SSDP, and UPnP doors. The audio bridging header imports this once.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
/// Includes are same-dir so `check-naming.py` bridged_headers() resolves them.
/// The non-Music resampler stays on the audio header (`PCMRateConverter.h`).
#import "HTTPServeDoor.h"
#import "HTTPWireDoor.h"
#import "HTTPFetchDoor.h"
#import "UPnPControlDoor.h"
#import "SSDPWireDoor.h"
#import "HTTPStreamMath.h"
#import "UPnPDoor.h"
#import "RendererCapabilitiesDoor.h"
#import "HTTPIdleRearm.h"
#import "HTTPStreamPaintDoor.h"
