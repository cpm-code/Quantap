#pragma once

#include <stdint.h>

#include "GridHuntMixExecutionBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Synchronous host table registered once at startup; callbacks run off-main (except stamp/hunt-native on HAL worker).

enum {
    quantapHuntPackFlowPark = 1,
    quantapHuntPackFlowArmMute = 2,
    quantapHuntPackFlowRebuild = 3,
    quantapHuntPackFlowStamp = 4,
    quantapHuntPackFlowApplyNative = 5,
    quantapHuntPackFlowRefreshTap = 6,
    quantapHuntPackFlowRefreshMusic = 7
};

typedef struct QuantapHuntPackFormat {
    double sampleRate;
    int32_t bitDepth;
    int32_t channels;
    int32_t isFloat;
} QuantapHuntPackFormat;

typedef struct QuantapHuntPackStampPlan {
    int32_t proceed;
    double want;
    int32_t setLoopback;
    int32_t setRequested;
    int32_t dspIngress;
    int32_t resetBuffer;
    int32_t ensureNoop;
    int32_t bufferBits;
    int32_t bufferChannels;
} QuantapHuntPackStampPlan;

typedef struct QuantapHuntPackParkArgs {
    double preselectedHz;
    int32_t hasPreselected;
    int32_t forceColdStart;
} QuantapHuntPackParkArgs;

typedef struct QuantapHuntPackRebuildArgs {
    double candidateHz;
    int32_t hasBitDepth;
    int32_t bitDepth;
    const char* _Nullable reason;
} QuantapHuntPackRebuildArgs;

typedef struct QuantapHuntPackStampArgs {
    double hz;
} QuantapHuntPackStampArgs;

typedef struct QuantapHuntPackNativeArgs {
    double hz;
    double candidateHz;
    int32_t hasCandidate;
} QuantapHuntPackNativeArgs;

typedef struct QuantapHuntPackRefreshTapArgs {
    double candidateHz;
    uint64_t minIntervalNs;
} QuantapHuntPackRefreshTapArgs;

typedef struct QuantapHuntPackRefreshMusicArgs {
    uint64_t minIntervalNs;
} QuantapHuntPackRefreshMusicArgs;

typedef struct QuantapHostHuntPack {
    void (*_Nullable logMixClock)(void* _Nullable ctx, int32_t amount, const char* _Nullable message);
    int32_t (*_Nullable followsMusic)(void* _Nullable ctx);
    void (*_Nullable cancelCadenceWait)(void* _Nullable ctx);
    uint64_t (*_Nullable mintMixEpoch)(void* _Nullable ctx);
    uint64_t (*_Nullable parkEpoch)(void* _Nullable ctx);
    void (*_Nullable clearPendingLock)(void* _Nullable ctx);
    int32_t (*_Nullable hasParkSeedChrome)(void* _Nullable ctx);
    void (*_Nullable resolveParkSeed)(
        void* _Nullable ctx,
        int32_t forceColdStart,
        double* _Nonnull outHz,
        int32_t* _Nonnull outSeeded);
    int32_t (*_Nullable gridHuntPhase)(void* _Nullable ctx);
    double (*_Nullable gridHuntCandidateHz)(void* _Nullable ctx);
    void (*_Nullable applyParkPhase)(void* _Nullable ctx, double hz);
    double (*_Nullable sessionLoopbackHz)(void* _Nullable ctx);
    void (*_Nullable clearHuntTask)(void* _Nullable ctx);
    void (*_Nullable setParkJobInFlight)(void* _Nullable ctx, int32_t on);
    void (*_Nullable noteMixHuntHold)(void* _Nullable ctx);
    int32_t (*_Nullable digitallySilent)(void* _Nullable ctx);
    void (*_Nullable muteFadeThenWipe)(void* _Nullable ctx);
    void (*_Nullable holdSilentOnEngine)(void* _Nullable ctx);
    void (*_Nullable holdDownstream)(void* _Nullable ctx);
    void (*_Nullable syncTapPackPlan)(void* _Nullable ctx);
    int32_t (*_Nullable upsamplingEnabled)(void* _Nullable ctx);
    int32_t (*_Nullable dspIngressPresent)(void* _Nullable ctx);
    double (*_Nullable dspTapRingHz)(void* _Nullable ctx);
    int32_t (*_Nullable dspLoopLive)(void* _Nullable ctx);
    void (*_Nullable bufferFormat)(void* _Nullable ctx, QuantapHuntPackFormat* _Nonnull out);
    void (*_Nullable requestedFormat)(void* _Nullable ctx, QuantapHuntPackFormat* _Nonnull out);
    void (*_Nullable nativeFormat)(
        void* _Nullable ctx,
        const QuantapHuntPackFormat* _Nonnull music,
        QuantapHuntPackFormat* _Nonnull out);
    void (*_Nullable pipeFormat)(
        void* _Nullable ctx,
        const QuantapHuntPackFormat* _Nonnull music,
        QuantapHuntPackFormat* _Nonnull out);
    void (*_Nullable adoptDSPTapClock)(void* _Nullable ctx, double hz);
    void (*_Nullable rebuildDownstream)(
        void* _Nullable ctx,
        const QuantapHuntPackFormat* _Nonnull target,
        const char* _Nullable reason);
    void (*_Nullable stampHuntMixPack)(void* _Nullable ctx, double hz);
    double (*_Nullable engineLoopbackHz)(void* _Nullable ctx);
    void (*_Nullable setEngineLoopbackHz)(void* _Nullable ctx, double hz);
    void (*_Nullable setRequestedFormat)(void* _Nullable ctx, double hz);
    void (*_Nullable stampDSPIngress)(void* _Nullable ctx, double hz);
    void (*_Nullable resetMixBuffer)(void* _Nullable ctx, double hz, int32_t bits, int32_t channels);
    void (*_Nullable ensureNoopIngress)(void* _Nullable ctx, double hz);
    double (*_Nullable tapHuntNativeHz)(void* _Nullable ctx);
    void (*_Nullable storeTapHuntNativeHz)(void* _Nullable ctx, double hz);
    uint64_t (*_Nullable nowNs)(void* _Nullable ctx);
    uint64_t (*_Nullable lastTapRefreshNs)(void* _Nullable ctx);
    void (*_Nullable setLastTapRefreshNs)(void* _Nullable ctx, uint64_t ns);
    uint64_t (*_Nullable lastMusicRefreshNs)(void* _Nullable ctx);
    void (*_Nullable setLastMusicRefreshNs)(void* _Nullable ctx, uint64_t ns);
    void (*_Nullable scheduleTapProbe)(void* _Nullable ctx, double want);
    void (*_Nullable scheduleMusicProbe)(void* _Nullable ctx);
} QuantapHostHuntPack;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_hunt_pack_register(const QuantapHostHuntPack* _Nullable table);
#endif

void quantap_hunt_pack_flow_run(int32_t kind, void* _Nullable ctx, void* _Nullable args);

/// Adopt when Mix ingress still lags, or the FIR thread is not live.
int quantap_hunt_pack_should_adopt_dsp(int mixPackOK, int dspLoopIsLive);

/// Mix-side pack sensor. DSP-on prefers the ingress ring; otherwise the buffer, then requested.
double quantap_hunt_pack_sensor_hz(
    int upsampling,
    int hasIngress,
    double dspTapRingHz,
    double bufferHz,
    double requestedHz);

#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 if `*outHz` should replace cached hunt-native rate (0 drops lagging/duplicate).
int quantap_hunt_pack_accept_native_hz(
    double hz,
    int hasCandidate,
    double candidateHz,
    double cachedHz,
    double* _Nullable outHz);

int quantap_hunt_pack_refresh_due(
    double candidateHz,
    double loopbackHz,
    double cachedNativeHz,
    uint64_t nowNs,
    uint64_t lastNs,
    uint64_t minIntervalNs,
    double* _Nullable outWant);

int quantap_hunt_pack_music_refresh_due(uint64_t nowNs, uint64_t lastNs, uint64_t minIntervalNs);

void quantap_hunt_pack_stamp_plan(
    double hz,
    double loopbackHz,
    double requestedHz,
    int requestedBits,
    double bufferHz,
    int bufferBits,
    int bufferChannels,
    int upsampling,
    QuantapHuntPackStampPlan* _Nonnull out);
#endif

QUANTAP_C_BRIDGE_END
