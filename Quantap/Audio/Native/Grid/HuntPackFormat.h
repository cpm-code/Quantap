#pragma once

#include <stdint.h>

#include "HostHuntPackCallbacks.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapHuntPackCapRates = 32,
    quantapHuntPackCapDepths = 8,
    quantapHuntPackCapModes = 64
};

/// Flattened renderer caps for hunt-pack native / pipe format.
typedef struct QuantapHuntPackCaps {
    int32_t isUnknown;
    int32_t pcmRateOpen;
    int32_t noSharedModes;
    int32_t channels;
    int32_t rateCount;
    double rates[quantapHuntPackCapRates];
    int32_t depthCount;
    int32_t depths[quantapHuntPackCapDepths];
    int32_t modeCount;
    double modeRates[quantapHuntPackCapModes];
    int32_t modeDepths[quantapHuntPackCapModes];
} QuantapHuntPackCaps;

typedef struct QuantapHuntPackFormatFactsLive {
    QuantapHuntPackCaps endpoint;
    QuantapHuntPackCaps dacPipe;
    QuantapHuntPackCaps remote;
    int32_t isUpsampling;
    int32_t upsampleMultiplier;
    int32_t upsampleTyped;
    int32_t upsampleFactorOrZero;
    int32_t upsampleRawMode;
    int32_t liveDSPOutputBits;
    int32_t always24;
    int32_t tapNativeBits;
    int32_t isLocalDACMode;
    int32_t isStreaming;
    int32_t usesRemoteHTTP;
    QuantapHuntPackFormat liveFormat;
} QuantapHuntPackFormatFactsLive;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_pack_caps_load(
    QuantapHuntPackCaps* _Nonnull out,
    int32_t isUnknown,
    int32_t pcmRateOpen,
    int32_t noSharedModes,
    int32_t channels,
    const double* _Nullable rates,
    int32_t rateCount,
    const int32_t* _Nullable depths,
    int32_t depthCount,
    const double* _Nullable modeRates,
    const int32_t* _Nullable modeDepths,
    int32_t modeCount);

void quantap_hunt_pack_format_facts_publish(const QuantapHuntPackFormatFactsLive* _Nullable facts);
int quantap_hunt_pack_format_facts_copy(QuantapHuntPackFormatFactsLive* _Nullable out);
#endif

typedef struct QuantapHuntPackCapsArgs {
    int32_t isUnknown;
    int32_t pcmRateOpen;
    int32_t noSharedModes;
    int32_t channels;
    const double* _Nullable rates;
    int32_t rateCount;
    const int32_t* _Nullable depths;
    int32_t depthCount;
    const double* _Nullable modeRates;
    const int32_t* _Nullable modeDepths;
    int32_t modeCount;
} QuantapHuntPackCapsArgs;

typedef struct QuantapHuntPackRemoteHTTPIdleFacts {
    int32_t usesRemoteHTTP;
    int32_t remoteCapsUnknown;
    int32_t acceptsPacked;
    QuantapHuntPackFormat packed;
} QuantapHuntPackRemoteHTTPIdleFacts;

void quantap_hunt_pack_native_format_bind(
    const QuantapHuntPackFormatFactsLive* _Nonnull flags,
    const QuantapHuntPackCapsArgs* _Nonnull endpoint,
    const QuantapHuntPackCapsArgs* _Nonnull dacPipe,
    const QuantapHuntPackCapsArgs* _Nonnull remote,
    const QuantapHuntPackFormat* _Nonnull music,
    QuantapHuntPackFormat* _Nonnull out);

void quantap_hunt_pack_pipe_format_bind(
    const QuantapHuntPackFormatFactsLive* _Nonnull flags,
    const QuantapHuntPackCapsArgs* _Nonnull endpoint,
    const QuantapHuntPackCapsArgs* _Nonnull dacPipe,
    const QuantapHuntPackCapsArgs* _Nonnull remote,
    const QuantapHuntPackFormat* _Nonnull music,
    int32_t holdLiveContainer,
    QuantapHuntPackFormat* _Nonnull out);

void quantap_hunt_pack_remote_http_idle_bind(
    const QuantapHuntPackFormatFactsLive* _Nonnull flags,
    const QuantapHuntPackCapsArgs* _Nonnull endpoint,
    const QuantapHuntPackCapsArgs* _Nonnull dacPipe,
    const QuantapHuntPackCapsArgs* _Nonnull remote,
    const QuantapHuntPackFormat* _Nonnull music,
    QuantapHuntPackRemoteHTTPIdleFacts* _Nonnull out);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_pack_native_format(
    const QuantapHuntPackFormatFactsLive* _Nonnull facts,
    const QuantapHuntPackFormat* _Nonnull music,
    QuantapHuntPackFormat* _Nonnull out);

void quantap_hunt_pack_packed_pipe(
    const QuantapHuntPackFormatFactsLive* _Nonnull facts,
    const QuantapHuntPackCaps* _Nonnull caps,
    const QuantapHuntPackFormat* _Nonnull music,
    QuantapHuntPackFormat* _Nonnull out);

void quantap_hunt_pack_pipe_format(
    const QuantapHuntPackFormatFactsLive* _Nonnull facts,
    const QuantapHuntPackFormat* _Nonnull music,
    int32_t holdLiveContainer,
    QuantapHuntPackFormat* _Nonnull out);

void quantap_hunt_pack_remote_http_idle(
    const QuantapHuntPackFormatFactsLive* _Nonnull facts,
    const QuantapHuntPackFormat* _Nonnull music,
    QuantapHuntPackRemoteHTTPIdleFacts* _Nonnull out);
#endif

QUANTAP_C_BRIDGE_END
