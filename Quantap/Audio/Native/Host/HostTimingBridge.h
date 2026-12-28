#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapHostWaitMusicLaunch = 0,
    quantapHostWaitDeviceRefresh = 1,
    quantapHostWaitLiveScrollTrackChange = 2,
    quantapHostWaitLiveScrollIdle = 3,
    quantapHostWaitLiveScrollWatchdog = 4
};

typedef struct QuantapHostWaitState {
    uint64_t delayNs;
    uint64_t remainingNs;
    int32_t isOver;
} QuantapHostWaitState;

/// Unknown `kind` returns zeros; `isOver` is set once `nowNs - startNs >= delayNs`.
QuantapHostWaitState quantap_host_wait_state(int32_t kind, uint64_t startNs, uint64_t nowNs);

QUANTAP_C_BRIDGE_END
