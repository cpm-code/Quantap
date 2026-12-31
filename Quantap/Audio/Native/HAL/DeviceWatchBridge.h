#pragma once

#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef void (*QuantapDeviceWatchCallback)(void* _Nullable context);

typedef struct QuantapDeviceWatch QuantapDeviceWatch;

OSStatus quantap_device_watch_start(
    QuantapDeviceWatchCallback _Nonnull callback,
    void* _Nullable context,
    QuantapDeviceWatch* _Nullable* _Nonnull out_watch);

OSStatus quantap_device_watch_stop(
    QuantapDeviceWatch* _Nullable watch);

QUANTAP_C_BRIDGE_END
