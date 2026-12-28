#pragma once

/// Play-path facts and formats shared by Source→Sink, the play-path bridge and
/// the session execution chrome. One read of the session; C++ branches on it.

#include <stdint.h>

#include "PolicyTables.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// SessionPhase CaseIterable order.
enum {
    quantapMixFollowSessionIdle = 0,
    quantapMixFollowSessionMonitoring = 1,
    quantapMixFollowSessionPreparing = 2,
    quantapMixFollowSessionPlaying = 3,
    quantapMixFollowSessionFailed = 4
};

typedef struct QuantapMixFollowFormat {
    double sampleRate;
    int bits;
    int channels;
    int isFloat;
} QuantapMixFollowFormat;

/// One read of the session. C++ branches on this; the host does not.
typedef struct QuantapMixFollowFacts {
    int bitExactActive;
    int usesLoopback;
    int mixClockFollowsMusic;
    int musicSource;
    int streaming;
    int captureRunning;
    int tapHALBusy;
    int bindInProgress;
    int alignInProgress;
    int upsamplingEnabled;
    int dspAdoptInFlight;
    int sessionPhase;
    int publishedReclockPhase;
    int gridPhase;
    int holdCause;
    int holdIsHolding;
    int gatePhase;
    uint64_t gateGeneration;
    double gateTarget;
    QuantapTapLifeSnap tapLife;
    QuantapMixFollowFormat session;
    QuantapMixFollowFormat http;
    QuantapMixFollowFormat dlna;
    int hasDlna;
    QuantapMixFollowFormat native;
    QuantapMixFollowFormat pipe;
    QuantapMixFollowFormat pack;
    QuantapMixFollowFormat ring;
    double loopbackRate;
    double tapRate;
    double cadenceHz;
    int cadenceLost;
    double tapHuntNativeHz;
    int tapIOArmed;
    int dacLive;
    int monitorLive;
    int digitallySilent;
    double dspRingHz;
    int dspLiveMultiplier;
    int wantMultiplier;
    int hasLastKick;
    double secondsSinceKick;
    int parkJobInFlight;
} QuantapMixFollowFacts;

QUANTAP_C_BRIDGE_END
