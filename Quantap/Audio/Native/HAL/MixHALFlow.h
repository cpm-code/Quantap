#pragma once

#include <stdint.h>

#include "MixClockControl.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapMixHALHijackMissing = 0,
    quantapMixHALHijackOk = 1
};

enum { quantapMixHALNameCap = 128 };

typedef struct QuantapMixHALEngineIds {
    uint32_t loopback;
    uint32_t outputDevice;
    uint32_t localDAC;
    uint32_t tapDevice;
    uint32_t tapProcessID;
    uint32_t localDACClock;
    double tapASBDHz;
    int32_t processTapCapture;
    int32_t outputIsWireless;
    int32_t musicSharesLocalDAC;
    int32_t tapIOStartArmed;
    int32_t tapBoundOrMinted;
    int32_t sourceToSinkOwnsMusic;
} QuantapMixHALEngineIds;

typedef struct QuantapMixHALHijackResult {
    int32_t kind;
    uint32_t loopback;
    char name[quantapMixHALNameCap];
    int32_t isLoopbackDriver;
    int32_t systemOutputIsLoopback;
    int32_t skippedAfterAllow;
    double loopbackHz;
} QuantapMixHALHijackResult;

typedef struct QuantapMixHALAlignResult {
    int32_t routed;
    int32_t musicSharesLocalDAC;
    uint32_t outputDevice;
    char outputName[quantapMixHALNameCap];
    char musicMixName[quantapMixHALNameCap];
    double loopbackHz;
    int32_t setCount;
} QuantapMixHALAlignResult;

int32_t quantap_control_mix_hal_hijack_loopback(
    QuantapControl* _Nullable loop,
    uint32_t preferred,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_control_mix_hal_remember_loopback(
    QuantapControl* _Nullable loop,
    uint32_t device,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out);
#endif

int32_t quantap_control_mix_hal_adopt_launch_loopback(
    QuantapControl* _Nullable loop,
    uint32_t preferred,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out);

/// Sets `out->skippedAfterAllow = 1` when Allow-once locks identity.
int32_t quantap_control_mix_hal_select_loopback(
    QuantapControl* _Nullable loop,
    uint32_t device,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out);

typedef void (*QuantapMixHALListenerCallback)(void* _Nullable context, double hz);

int32_t quantap_mix_hal_listener_install(
    uint32_t loopback,
    QuantapControl* _Nullable loop,
    QuantapMixHALListenerCallback _Nullable callback,
    void* _Nullable context);

void quantap_mix_hal_listener_remove(void);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Fills `route->devices` from live mix HAL facts. 0 if the device list cannot be copied.
int32_t quantap_mix_hal_fill_clock_route_devices(QuantapMixClockRoute* _Nullable route);
#endif

#if defined(QUANTAP_TEST_HOOKS)
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_mix_hal_listener_test_fire(double simulatedHz);
#endif
#endif

QUANTAP_C_BRIDGE_END
