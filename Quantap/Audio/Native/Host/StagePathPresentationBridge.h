#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapTapIdentify {
    int32_t ingestCode;
    int32_t gridCode;
} QuantapTapIdentify;

typedef struct QuantapDSPHop {
    int32_t onCode;
    int32_t inputCode;
    int32_t processCode;
    int32_t outputCode;
    char inputRateBuf[40];
    char outputRateBuf[40];
    char inputHelpBuf[192];
    char processHelpBuf[192];
    char outputHelpBuf[192];
} QuantapDSPHop;

QuantapTapIdentify quantap_tap_identify(
    int32_t modified,
    int32_t isInt16,
    int32_t isInt24);

int32_t quantap_tap_given_help(
    int32_t lock24,
    const char* _Nullable nativeLabel,
    char* _Nullable buf,
    int32_t cap);

void quantap_dsp_hop_idle(QuantapDSPHop* _Nullable out);

void quantap_dsp_hop_live(
    int32_t ingestCode,
    const char* _Nullable ingestRate,
    const char* _Nullable ingestHelp,
    const char* _Nullable playRate,
    int32_t outputBits,
    QuantapDSPHop* _Nullable out);

typedef struct QuantapTapPayloadPresentation {
    char badge[8];
    char cleanHopWord[16];
    int32_t saveCaseBitDepth; /* -1 when nil (MOD24) */
    int32_t isInt16;
} QuantapTapPayloadPresentation;

QuantapTapPayloadPresentation quantap_tap_payload_presentation(int32_t bridgeCode);
int32_t quantap_tap_payload_native_bit_depth(int32_t bridgeCode, int32_t fallback);
int32_t quantap_tap_payload_from_badge(const char* _Nullable badge);

typedef struct QuantapTapHopChromeFacts {
    int32_t huntActive;
    int32_t gridOffMusicLive;
    int32_t streaming;
    int32_t musicPlaying;
    int32_t silent;
    int32_t slidingOn;
    int32_t slidingOff;
    int32_t slidingBuilding;
    int32_t endpointLimited;
    int32_t scrubProving;
    int32_t tapHasGridLock;
    int32_t isStreamingHunt;
    int32_t gridPhaseIdle;
    /// `quantap_silence_pack` verdict; its Source kinds override the grid label.
    int32_t silence;
    /// 1 when no Source PCM callbacks are arriving (unarmed, zero callbacks, or stalled).
    int32_t noData;
} QuantapTapHopChromeFacts;

typedef struct QuantapTapHopChromePresentation {
    int32_t mayPaintSliding;
    int32_t showsBitPerfect;
    int32_t huntCadenceHop;
    int32_t sourceGate; // 0 none, 1 provingSameRate, 2 reclocking
    int32_t tone;       // 0 secondary, 1 green, 2 orange, 3 red
    int32_t helpCode;   // 0 none, 1 gridOff, 2 cadence, 3 paused, 4 scrubProve, 5 silence bridge, 6 noData
    char label[32];
} QuantapTapHopChromePresentation;

void quantap_tap_hop_chrome_presentation(
    const QuantapTapHopChromeFacts* _Nullable facts,
    const char* _Nullable cleanWord,
    QuantapTapHopChromePresentation* _Nullable out);

int32_t quantap_source_ioproc_row_presentation(
    int32_t taken,
    int32_t used,
    int32_t budget,
    double measuredHz,
    double expectedHz,
    int32_t lost,
    char* _Nullable buf,
    int32_t cap);

QUANTAP_C_BRIDGE_END
