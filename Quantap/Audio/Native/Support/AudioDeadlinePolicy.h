#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapPCMIntRate44100 = 44100,
    quantapPCMIntRate48000 = 48000,
    quantapPCMIntRate88200 = 88200,
    quantapPCMIntRate96000 = 96000,
    quantapPCMIntRate176400 = 176400,
    quantapPCMIntRate192000 = 192000,
    quantapPCMIntRate352800 = 352800,
    quantapPCMIntRate384000 = 384000,
    quantapPCMIntRate705600 = 705600,
    quantapPCMIntRate768000 = 768000,
    quantapPCMIntMinRate = quantapPCMIntRate44100,
    quantapPCMIntMaxRate = quantapPCMIntRate768000
};

double quantap_pcm_min_rate(void);
#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_pcm_max_rate(void);
int quantap_pcm_rate_count(void);
#endif
double quantap_pcm_rate_at(int index);
double quantap_pcm_live_rate_or(double rate, double fallback);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_max_slice_frames(void);
#endif
double quantap_sanitized_rate(double rate, double fallback);
void quantap_rate_label(double sampleRate, int framesPerSecond, char* buf, int cap);
int quantap_pcm_width(int bits);
int quantap_tap_width(int bits);

double quantap_stream_cap_rate(double source, const double* _Nullable available, int count);
int quantap_stream_cap_depth(int source, const int* _Nullable available, int count);
int quantap_dsp_output_allowed(int rendererMax, int* _Nullable out, int cap);
int quantap_dsp_is_follow(int bits);
int quantap_dsp_output_following(int rendererMax);
int quantap_dsp_output_clamp(int pick, int rendererMax);
int quantap_dsp_picker_choices(int rendererMax, int* _Nullable out, int cap);
int quantap_dsp_is_enabled(int bits, int rendererMax);
/// Pass resolved content bits (liveDSPOutputBits); ring stays int32.
int quantap_dsp_live_emit_bits(int isFloat, int bitDepth);
int quantap_packed_content_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits);
int quantap_sink_content_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits,
    int always32);
int quantap_packed_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_egress_ring_bytes_per_frame(
    int musicBits,
    int rendererMaxBits,
    int dspOutputBits);
int quantap_dac_endpoint_container_bytes(int endpointBits);
/// Capture uses renderer capability for packed_depth, not USB endpoint width (e.g. 16-bit FiiO + MixxL still uses int32 egress).
int quantap_sourcesink_dsp_renderer_ceiling_bits(int endpointBits, int multiplier);
double quantap_sourcesink_dsp_publish_rate_hz(double parkHz);
int quantap_sourcesink_park_play_ring_bytes_per_frame(int musicBits, int endpointBits);

int quantap_sourcesink_park_ring_container_bytes(int musicBits, int endpointBits);
int quantap_sourcesink_listen_egress_multiplier(int dspPackedEgress, int settingsMultiplier);
int quantap_dsp_egress_deadline_aligned_high(int ringBytesPerFrame, int emitBits);
#endif
int quantap_packed_hop_code(
    int nativeBits,
    int dspOn,
    int lock24,
    int rendererMax,
    int dspOutputBits);
int quantap_held_same_rate_keep_live(
    double liveRate,
    double nextRate,
    int streaming);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_source_depth_held24(int playing, int atStart, int held24, int confirmBits);
int quantap_source_depth_for_play(int playing, int atStart, int held24, int confirmBits);
#endif

const char* quantap_always24_help(void);
const char* quantap_always24_help_for_dsp(int dspOn);
const char* quantap_always32_help_for_dsp(int dspOn);

int32_t quantap_always24_log_format(int32_t on, int32_t dspOn, char* buf, int32_t cap);
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_always32_log_format(int32_t on, int32_t dspOn, char* buf, int32_t cap);
#endif

int quantap_format_contains_rate(
    double rate,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* _Nullable rates,
    int rateCount,
    const double* _Nullable modeRates,
    int modeCount,
    int depthCount);

int quantap_format_accepts24(
    double rate,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* _Nullable rates,
    int rateCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount);

int quantap_legal_multipliers(
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* _Nullable allowed,
    int allowedCount,
    const double* _Nullable rates,
    int rateCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount,
    int* _Nullable out,
    int outCap);

int quantap_multiplier_resolved(
    int factorOrZero,
    const int* _Nullable legal,
    int legalCount,
    int minLive);

int quantap_resolved_multiplier(
    int typed,
    int factorOrZero,
    int rawMode,
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* _Nullable allowed,
    int allowedCount,
    int minLive,
    const double* _Nullable rates,
    int rateCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount);

int quantap_dac_is_follow(int bits);

int quantap_dac_allowed(
    const int* _Nullable advertised,
    int advertisedCount,
    int packedBits,
    int* _Nullable out,
    int cap);

int quantap_dac_following(int packedBits, const int* _Nullable advertised, int advertisedCount);

int quantap_dac_clamp(
    int pick,
    const int* _Nullable advertised,
    int advertisedCount,
    int packedBits);

int quantap_dac_match_pipe(int packedBits, int deviceBits);
int quantap_dac_drops_dsp32_to_24(int wireBits, int dspBits, int dspAllows24);
int quantap_dac_tracks_dsp_output(int wireBits);

int quantap_dac_picker_choices(
    const int* _Nullable advertised,
    int advertisedCount,
    int packedBits,
    int* _Nullable out,
    int cap);

int quantap_dac_is_enabled(
    int bits,
    const int* _Nullable advertised,
    int advertisedCount,
    int packedBits);

int quantap_dsp_output_ceiling(
    int rendererMax, int localDAC, int wireFollowsInput, int pinnedWireBits);

int quantap_dac_advertised(
    int isUnknown, const int* _Nullable depths, int depthCount, int* _Nullable out, int cap);

int quantap_dac_input_bits(int hopWidthCode);

int quantap_renderer_ceiling_sanitize(
    double rate, int depth, double* _Nullable outRate, int* _Nullable outDepth);

typedef struct QuantapStreamFormatFields {
    double sampleRate;
    int bitDepth;
    int channels;
    int isFloat;
} QuantapStreamFormatFields;

void quantap_stream_format_sanitize(
    double sampleRate, int bitDepth, int channels, int isFloat,
    QuantapStreamFormatFields* _Nonnull out);

int quantap_stream_bytes_per_frame(int channels, int bitDepth);
int quantap_stream_frames_per_second(double sampleRate);
int quantap_stream_rate_is_live(double rate);
void quantap_stream_dlna_mime(
    int bitDepth, int framesPerSecond, int channels, char* _Nonnull buf, int cap);

QUANTAP_C_BRIDGE_END
