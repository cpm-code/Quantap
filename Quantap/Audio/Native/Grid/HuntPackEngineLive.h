#pragma once

#include <stdint.h>

#include "HostHuntPackCallbacks.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapHuntPackEngineLive {
    double loopbackHz;
    QuantapHuntPackFormat requested;
    QuantapHuntPackFormat buffer;
    int32_t upsampling;
    int32_t hasIngress;
    double dspRingHz;
    int32_t dspLive;
    double tapHuntNativeHz;
    uint32_t tapObject;
    uint32_t musicProcessObject;
    uint64_t lastTapRefreshNs;
    uint64_t lastMusicRefreshNs;
    void* _Nullable egressRing;
    void* _Nullable ingressRing;
    void* _Nullable tapPath;
    void* _Nullable hostSession;
    int32_t modified24;
    int32_t silent;
    double huntMessyRate;
    double huntMeanBest;
    int32_t musicIO;
    int32_t gridProve;
    int32_t gridSoftFeed;
    int32_t confirm16;
    int32_t confirm24;
} QuantapHuntPackEngineLive;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_pack_engine_live_note(const QuantapHuntPackEngineLive* _Nullable live);
int quantap_hunt_pack_engine_live_copy(QuantapHuntPackEngineLive* _Nullable out);

void quantap_hunt_pack_engine_live_note_requested(const QuantapHuntPackFormat* _Nullable format);
void quantap_hunt_pack_engine_live_note_loopback(double hz);
void quantap_hunt_pack_engine_live_store_tap_native(double hz);
void quantap_hunt_pack_engine_live_note_refresh(int32_t tap, uint64_t ns);

void quantap_hunt_pack_engine_live_note_from_plan(
    void* _Nullable tapPath,
    const struct QuantapTapPathPlan* _Nullable plan);
void quantap_hunt_pack_engine_live_clear_pointers(void);
#endif

/// Folds bit depth to 16 or 24 for pack comparison, or 0 if unknown.
int quantap_mix_hunt_pack_grid_bits(int bits);

/// Resolves live Mix-side pack rate: hunt vote, then DSP ingress, then egress.
double quantap_mix_hunt_pack_live_hz(
    double huntPackHz, double ingressHz, double egressHz, int dspOn);

int quantap_mix_hunt_pack_matches(
    double packHz, int packBits, double wantHz, int wantBits);

QUANTAP_C_BRIDGE_END
