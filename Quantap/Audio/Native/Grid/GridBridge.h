#pragma once

/// Grid and MixPlayback C ABI bridges. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these bridges through the umbrella.
#include "GridHuntListen.h"
#include "MixClockControl.h"
#include "GridHuntKeep.h"
#include "GridHuntAllowanceBridge.h"
#include "TrackRateNotify.h"
#include "TrackRateStoreBridge.h"
#include "GridSessionBridge.h"
#include "MixPlaybackBridge.h"
#include "HuntPackRebuildBridge.h"
#include "HuntPackFormat.h"
#include "HuntPackEngineLive.h"
#include "HuntPackHostControl.h"
#include "GridHuntOrderPresetBridge.h"
#include "AlbumBadgeHuntHintBridge.h"
