#pragma once

// Display-only silence classification; no control path reads the verdict.

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapSilenceKindNone = 0,
    quantapSilenceKindMuted = 1,
    quantapSilenceKindPaused = 2,
    quantapSilenceKindSwitching = 3,
    quantapSilenceKindNoInput = 4,
    quantapSilenceKindLost = 5,
    quantapSilenceKindZeros = 6
};

enum {
    quantapSilenceSubNone = 0,
    quantapSilenceSubSource = 1,
    quantapSilenceSubDSPNoInput = 2,
    quantapSilenceSubDSPIdle = 3,
    quantapSilenceSubDAC = 4
};

#if defined(__cplusplus) || !defined(__OBJC__)
static inline const char* quantap_silence_kind_label(int kind) {
    switch (kind) {
    case quantapSilenceKindNone:
        return "0-none";
    case quantapSilenceKindMuted:
        return "1-muted";
    case quantapSilenceKindPaused:
        return "2-paused";
    case quantapSilenceKindSwitching:
        return "3-switching";
    case quantapSilenceKindNoInput:
        return "4-noInput";
    case quantapSilenceKindLost:
        return "5-lost";
    case quantapSilenceKindZeros:
        return "6-zeros";
    default:
        return "?-unknown";
    }
}

static inline const char* quantap_silence_sub_label(int sub) {
    switch (sub) {
    case quantapSilenceSubNone:
        return "0-none";
    case quantapSilenceSubSource:
        return "1-source";
    case quantapSilenceSubDSPNoInput:
        return "2-dspNoInput";
    case quantapSilenceSubDSPIdle:
        return "3-dspIdle";
    case quantapSilenceSubDAC:
        return "4-dac";
    default:
        return "?-unknown";
    }
}
#endif

enum {
    quantapSilenceCardNone = 0,
    quantapSilenceCardSource = 1,
    quantapSilenceCardDSP = 2,
    quantapSilenceCardDAC = 3
};

enum {
    quantapSilenceToneSecondary = 0,
    quantapSilenceToneOrange = 2,
    quantapSilenceToneRed = 3
};

enum {
    quantapSilenceBitPlaying = 1 << 0,
    quantapSilenceBitMuted = 1 << 1,
    quantapSilenceBitPaused = 1 << 2,
    quantapSilenceBitSwitching = 1 << 3,
    quantapSilenceBitNoInput = 1 << 4,
    quantapSilenceBitLost = 1 << 5,
    quantapSilenceBitZeros = 1 << 6
};

typedef struct QuantapSilenceFacts {
    int32_t playing;
    int32_t musicRunningOutput;
    int32_t ioArmed;
    int32_t liveRateHandoff;
    int32_t holdCause;
    int32_t gridPhase;
    double parkHz;
    int32_t dspOn;
    double egressHz;
    uint64_t pathID;
    uint64_t handoffID;
    uint64_t dspID;
    uint64_t tapCallbacks;
    uint64_t tapDrops;
    int32_t writeSkip;
    int32_t processHop;
    uint32_t zeroRunFrames;
    double tapHz;
    uint64_t dspTapFrames;
    uint64_t dspEgressBytes;
    uint64_t ingressBytes;
    int32_t haveDAC;
    int32_t dacReason;
    int32_t egressAccepting;
    int32_t underrunStreak;
    float gain;
    float fadeTo;
    float volumeGain;
} QuantapSilenceFacts;

typedef struct QuantapSilenceBridgeState {
    int32_t seeded;
    int32_t kind;
    int32_t sub;
    int32_t skip;
    int32_t candKind;
    int32_t candSub;
    int32_t prevSwitching;
    int32_t prevSwitchingHeld;
    uint64_t candSinceNs;
    uint64_t shownSinceNs;
    uint64_t lastNs;
    uint64_t lastTransitionNs;
    uint64_t graceUntilNs;
    double keyParkHz;
    double keyEgressHz;
    int32_t keyDSPOn;
    int32_t keyHandoff;
    int32_t keyHoldCause;
    uint64_t pathID;
    uint64_t handoffID;
    uint64_t dspID;
    uint64_t tapCallbacks;
    uint64_t tapDrops;
    uint64_t dspTapFrames;
    uint64_t dspEgressBytes;
} QuantapSilenceBridgeState;

typedef struct QuantapSilenceVerdict {
    int32_t kind;
    int32_t card;
    int32_t sub;
    int32_t skip;
    int32_t tone;
} QuantapSilenceVerdict;

#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_silence_enter_ns(int32_t kind);
uint64_t quantap_silence_exit_ns(int32_t kind);
uint64_t quantap_silence_settle_cap_ns(void);
uint64_t quantap_silence_grace_ns(void);
uint64_t quantap_silence_red_after_ns(void);
double quantap_silence_zero_seconds(void);

int32_t quantap_silence_first_match(uint32_t bits);
#endif

int32_t quantap_silence_card(int32_t kind, int32_t sub);

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapSilenceVerdict quantap_silence_decide(
    const QuantapSilenceFacts* _Nullable facts,
    QuantapSilenceBridgeState* _Nullable state,
    uint64_t nowNs);
#endif

int32_t quantap_silence_pack(QuantapSilenceVerdict verdict);
#if defined(__cplusplus) || !defined(__OBJC__)
QuantapSilenceVerdict quantap_silence_unpack(int32_t code);

int32_t quantap_silence_label(int32_t kind, int32_t sub, char* _Nullable buf, int32_t cap);
int32_t quantap_silence_help(int32_t kind, int32_t sub, int32_t skip, char* _Nullable buf, int32_t cap);
#endif

/// Returns tone, or -1 when nothing paints on `card` (Paused is painted by Source hop).
int32_t quantap_silence_presentation(
    int32_t code,
    int32_t card,
    char* _Nullable label,
    int32_t labelCap,
    char* _Nullable help,
    int32_t helpCap);

QUANTAP_C_BRIDGE_END
