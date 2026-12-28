#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapStreamMode {
    double sampleRate;
    int bitDepth;
    int channels;
} QuantapStreamMode;

enum {
    quantapHopWidthUnknown = 0,
    quantapHopWidthInt16 = 1,
    quantapHopWidthInt24 = 2,
    quantapHopWidthInt16in24 = 3,
    quantapHopWidthInt16in32 = 4,
    quantapHopWidthInt24in32 = 5,
    quantapHopWidthInt32 = 6,
    quantapHopWidthFloat32 = 7,
    quantapHopWidthFloat64 = 8
};

enum {
    quantapDACMatchNil = -1,
    quantapDACMatchMatch = 0,
    quantapDACMatchSrc = 1,
    quantapDACMatchMismatch = 2
};

#if defined(__cplusplus) || !defined(__OBJC__)
/// USB container word, or -1 for none.
int quantap_hop_usb_word(int bits, int containerBytes);
#endif

/// Decode physical hop from ASBD, or -1 to fall back to HAL device-hop path.
int quantap_hop_width_physical(
    int isFloat, int planar, int channels, int bytesPerFrame,
    int bitsPerChannel, int softwareVolume);

int quantap_renderer_max_bit_depth(
    double rate,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_renderer_advertised_grid(
    int pcmRateOpen,
    int channels,
    const double* _Nullable rates,
    int rateCount,
    const int* _Nullable bitDepths,
    int depthCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    QuantapStreamMode* _Nullable outModes,
    int outCap);
#endif

void quantap_renderer_cap(
    double srcRate,
    int srcDepth,
    int srcChannels,
    int pcmRateOpen,
    int channels,
    const double* _Nullable rates,
    int rateCount,
    const int* _Nullable bitDepths,
    int depthCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    double* _Nonnull outRate,
    int* _Nonnull outDepth,
    int* _Nonnull outChannels);

/// 1 when the play endpoint cannot carry wantedHz (capped rate strictly below).
int quantap_endpoint_limits_tap_rate(
    int capsUnknown,
    int pcmRateOpen,
    double wantedHz,
    double cappedHz,
    double minRate);

/// Exact advertised mode. Unknown accepts; noShared / empty grid reject.
int quantap_renderer_accepts(
    double rate,
    int depth,
    int channels,
    int isFloat,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* _Nullable rates,
    int rateCount,
    const int* _Nullable bitDepths,
    int depthCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount);

int quantap_renderer_intersect(
    int aUnknown,
    int aNoShared,
    int aPCMOpen,
    int aChannels,
    const double* _Nullable aRates,
    int aRateCount,
    const int* _Nullable aDepths,
    int aDepthCount,
    const double* _Nullable aModeRates,
    const int* _Nullable aModeDepths,
    int aModeCount,
    int bUnknown,
    int bNoShared,
    int bPCMOpen,
    int bChannels,
    const double* _Nullable bRates,
    int bRateCount,
    const int* _Nullable bDepths,
    int bDepthCount,
    const double* _Nullable bModeRates,
    const int* _Nullable bModeDepths,
    int bModeCount,
    int* _Nonnull outChannels,
    double* _Nullable outRates,
    int outRateCap,
    int* _Nonnull outRateCount,
    int* _Nullable outDepths,
    int outDepthCap,
    int* _Nonnull outDepthCount,
    QuantapStreamMode* _Nullable outModes,
    int outModeCap,
    int* _Nonnull outModeCount);

int quantap_renderer_parse_sink_protocol_info(
    const char* _Nullable raw,
    double* _Nullable outRates,
    int outRateCap,
    int* _Nonnull outRateCount,
    int* _Nullable outDepths,
    int outDepthCap,
    int* _Nonnull outDepthCount,
    QuantapStreamMode* _Nullable outModes,
    int outModeCap,
    int* _Nonnull outModeCount,
    int* _Nonnull outChannels,
    int* _Nonnull outPCMRateOpen);

/// USB user-ceiling grid. Writes rates/depths/modes; caller sets userCeiling.
int quantap_renderer_usb_grid(
    double maxRate,
    int maxDepth,
    double* _Nullable outRates,
    int outRateCap,
    int* _Nonnull outRateCount,
    int* _Nullable outDepths,
    int outDepthCap,
    int* _Nonnull outDepthCount,
    QuantapStreamMode* _Nullable outModes,
    int outModeCap,
    int* _Nonnull outModeCount);

int quantap_packed_native_bits(int musicBits, int tapBits);
int quantap_packed_always24_rebuilds(int dspOn);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_packed_always32_rebuilds(int dspOn);
#endif
int quantap_packed_always32_allowed(int rendererMax);
int quantap_packed_handoff_widened(int nativeBits, int handoffBits, int lock24);
int quantap_packed_native_matches_pipe(
    double nativeRate,
    int nativeDepth,
    int nativeChannels,
    double pipeRate,
    int pipeDepth,
    int pipeChannels,
    int always24);
double quantap_packed_play_rate(double capture, int dspL);
int quantap_packed_play_rate_matches_capture(
    double pipe, double mix, double tap, int dspL);
int quantap_packed_mix_hal_writes_local_dac(
    int loopbackPresent, int musicSharesLocalDAC);

/// DACMatch code, or quantapDACMatchNil.
int quantap_packed_dac_match(
    int hasPacked,
    double packedRate,
    int packedDepth,
    int packedChannels,
    double deviceHz,
    int capsUnknown,
    int capsNoShared,
    int capsPCMOpen,
    int capsChannels,
    const double* _Nullable rates,
    int rateCount,
    const int* _Nullable bitDepths,
    int depthCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount);

/// Packed-pipe native bit depth (`kind` is `quantapTapPayload*`; modified forces 24, INT16 is 16).
int quantap_packed_hop_native_bits(int kind, int confirmed, int modified, int musicBits);

int quantap_hop_width_native(int bits);

int quantap_hop_width_packed_container(int nativeBits, int handoffBits);

int quantap_hop_width_tap_identified(int modified, int nativeBits);

int quantap_usb_matrix_packed(int pipeBits);
int quantap_usb_matrix_auhal(int pipeBits, int deviceBits);
int quantap_usb_matrix_device_hop(int deviceBits);

/// Returns 24 or 0; `depthConfirmed` is `CaptureChrome.isDepthConfirmed`.
int quantap_source_pack_widened_music_bits(
    int musicBits, int kind, int depthConfirmed, int modified, int playing);

int quantap_needs_packed_pipe_rebuild(int dspEnabled, int always24, int always32);

int quantap_renderer_sink_protocol_info(
    int channels,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const double* _Nullable rates,
    int rateCount,
    const int* _Nullable bitDepths,
    int depthCount,
    char* _Nullable out,
    int cap);

typedef struct QuantapRendererCapsLabelFacts {
    int32_t isUnknown;
    int32_t noSharedModes;
    int32_t userCeiling;
    int32_t pcmRateOpen;
    const double* _Nullable rates;
    int32_t rateCount;
    const int32_t* _Nullable bitDepths;
    int32_t depthCount;
    const int32_t* _Nullable modeDepths;
    int32_t modeCount;
} QuantapRendererCapsLabelFacts;

typedef struct QuantapRendererCapsLabelPresentation {
    char summary[192];
    char hopCapsLabel[80];
    char capsHover[1024];
    char hopDepthToken[32];
    char hopRateToken[48];
    int32_t hasHopRateToken;
    char detailLabel[384];
    int32_t accepts24;
} QuantapRendererCapsLabelPresentation;

void quantap_renderer_caps_label_presentation(
    const QuantapRendererCapsLabelFacts* _Nullable facts,
    QuantapRendererCapsLabelPresentation* _Nullable out);

QUANTAP_C_BRIDGE_END
