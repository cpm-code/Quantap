#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `LocalDACHoldCause` / `quantapMusicPostLockHold*` order.
enum {
    quantapCaptureHoldNone = 0,
    quantapCaptureHoldMixHuntWait = 1,
    quantapCaptureHoldStartHog = 2,
    quantapCaptureHoldWaitExpired = 3,
    quantapCaptureHoldKeepProve = 4
};

enum {
    quantapCaptureRateOriginDB = 0,
    quantapCaptureRateOriginDiscovered = 1,
    quantapCaptureRateOriginFile = 2
};

/// `MenuBarStatus.Grid` CaseIterable order.
enum {
    quantapCaptureMenuGridIdle = 0,
    quantapCaptureMenuGridConfirming = 1,
    quantapCaptureMenuGridSilent = 2,
    quantapCaptureMenuGridHolding = 3,
    quantapCaptureMenuGridHeld = 4,
    quantapCaptureMenuGridOffUnitDyadic = 5,
    quantapCaptureMenuGridBitPerfect = 6
};

/// `TapPCMTraceWaiting` CaseIterable order.
enum {
    quantapCaptureTracePaused = 0,
    quantapCaptureTraceTapZeros = 1,
    quantapCaptureTraceWaitingPCM = 2,
    quantapCaptureTraceSourceFailed = 3,
    quantapCaptureTraceSourceNotInstalled = 4
};

QUANTAP_C_BRIDGE_END
