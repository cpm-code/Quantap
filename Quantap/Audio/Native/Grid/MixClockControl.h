#pragma once

#include <stdint.h>

#include "Control.h"
#include "PolicyTables.h"

/// Control.h includes this header before its own typedef.
typedef struct QuantapControl QuantapControl;

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapMixClockMaxDevices = 8,
    quantapMixClockMaxRates = 24,
    quantapMixClockLedgerSlots = 16,
    quantapMixHopStampSlots = 8
};

enum {
    quantapMixClockStatusAborted = -2,
    quantapMixClockStatusThrottled = -3,
    quantapMixClockStatusNeedsRoute = -4
};

typedef struct QuantapMixClockDeviceFacts {
    uint32_t id;
    int32_t isLoopback;
    int32_t isBuiltin;
    int32_t isWireless;
    int32_t looksLikeExternalDAC;
    int32_t outputChannels;
    int32_t rateCount;
    double rates[quantapMixClockMaxRates];
} QuantapMixClockDeviceFacts;

typedef struct QuantapMixClockRoute {
    uint32_t loopback;
    uint32_t outputDevice;
    uint32_t localDAC;
    uint32_t tapDevice;
    uint32_t tapProcessID;
    double tapASBDHz;
    int32_t processTapCapture;
    int32_t outputIsWireless;
    int32_t musicSharesLocalDAC;
    int32_t mayMoveDefault;
    int32_t tapIOStartArmed;
    int32_t tapBoundOrMinted;
    int32_t deviceCount;
    QuantapMixClockDeviceFacts devices[quantapMixClockMaxDevices];
} QuantapMixClockRoute;

typedef struct QuantapTapSourceSnapshot {
    int32_t hasMusicIO;
    int32_t musicRunningOutput;
    uint32_t stream0;
    double physHz;
    int32_t physBits;
} QuantapTapSourceSnapshot;

typedef struct QuantapMixHopVisit {
    int32_t index;
    int32_t firstVisit;
} QuantapMixHopVisit;

typedef struct QuantapMixClockSnapshot {
    uint64_t runs;
    double lastWant;
    double lastMix;
    int32_t lastDidSet;
    int32_t lastAuthority;
    int32_t lastNeedsRoute;
    int32_t lastStatus;
    uint64_t mixSetHostNs;
    uint32_t hopsSinceStart;
    uint32_t visitedCount;
    int32_t visitedHz[quantapMixClockLedgerSlots];
    int32_t hasLastVisit;
    QuantapMixHopVisit lastVisit;
    QuantapTapSourceSnapshot sourceAtMixSet;
    uint64_t hopStamps[quantapMixHopStampSlots];
    uint32_t ioBufferFrames;
    int32_t ioBufferStatus;
} QuantapMixClockSnapshot;

typedef struct QuantapControlMixClockRequestPayload {
    double rate;
    uint64_t huntEpoch;
    int32_t authority;
    int32_t path; // quantapMixPath* (PolicyTables.h), or -1 for none.
} QuantapControlMixClockRequestPayload;

void quantap_control_mix_clock_set_route(QuantapControl* _Nullable loop, const QuantapMixClockRoute* route);
void quantap_control_mix_clock_note_loopback_hz(QuantapControl* _Nullable loop, double hz);
double quantap_control_mix_clock_loopback_hz(QuantapControl* _Nullable loop);
uint64_t quantap_control_mix_clock_mint_hunt_epoch(QuantapControl* _Nullable loop);
uint64_t quantap_control_mix_clock_hunt_epoch(QuantapControl* _Nullable loop);

int32_t quantap_control_post_mix_clock_request(
    QuantapControl* _Nullable loop,
    const QuantapControlMixClockRequestPayload* payload,
    uint64_t token);
int32_t quantap_control_post_mix_clock_bind_tap(
    QuantapControl* _Nullable loop, uint64_t tapPath, uint64_t token);
int32_t quantap_control_post_mix_clock_tap_native_hz(
    QuantapControl* _Nullable loop, double hz, double guardHz, uint64_t token);
int32_t quantap_control_post_mix_clock_reset_ledger(QuantapControl* _Nullable loop, uint64_t token);

double quantap_tap_path_hunt_tap_native_hz(const struct QuantapTapPath* path);

#ifdef __cplusplus
void pushMixClockNote(const char* text);
#endif

QUANTAP_C_BRIDGE_END
