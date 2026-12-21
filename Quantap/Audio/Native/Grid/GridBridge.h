#pragma once

/// Grid and MixPlayback C ABI doors. Imported once by Quantap-Bridging-Header.h.
/// `scripts/check-swift-c-calls.py` reads these doors through the umbrella.
#include "GridHuntListen.h"
#include "MixClockControl.h"
#include "GridHuntKeep.h"
#include "GridHuntAllowanceDoor.h"
#include "TrackRateNotify.h"
#include "TrackRateStoreDoor.h"
#include "GridSessionDoor.h"
#include "MixPlaybackDoor.h"
#include "HuntPackRebuildDoor.h"
#include "HuntPackFormat.h"
#include "HuntPackEngineLive.h"
#include "HuntPackHostControl.h"
#include "GridHuntOrderPresetDoor.h"
#include "AlbumBadgeHuntHintDoor.h"
