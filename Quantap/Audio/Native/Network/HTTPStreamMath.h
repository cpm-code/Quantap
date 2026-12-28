#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// WAV RIFF sizes and HTTP GET pace; never recompute `0x7FFF_FFF0` or `Int(product)` in Swift.

enum { quantapWAVHeaderBytes = 44 };

/// Finite `data` size (~2 GiB) accepted by renderers like Rendu SE (not `0xFFFFFFFF`).
uint32_t quantap_wav_finite_data_size(void);

uint32_t quantap_wav_data_size(int unknownLength);

/// Unknown length is `0xFFFFFFFF` without adding 36 (avoids overflow to 35).
uint32_t quantap_wav_riff_size(int unknownLength);
#if defined(__cplusplus) || !defined(__OBJC__)
int64_t quantap_http_stream_advance_bytes_sent(int64_t currentSent, int32_t chunkBytes);
#endif

int quantap_wav_header_write(
    uint8_t* _Nullable out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    int unknownLength);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_wav_header_write_ieee_float(
    uint8_t* _Nullable out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    int unknownLength);
#endif

double quantap_http_pace_loopback_lead_seconds(void);

double quantap_http_pace_lan_lead_seconds(void);

/// Realtime GET byte budget; guards non-finite inputs against `Int(.infinity)`.
int64_t quantap_http_pace_allowed_bytes(
    double elapsed,
    double bytesPerSecond,
    int64_t alreadySent,
    double leadSeconds);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Parse RIFF WAVE header: 0 = incomplete, 1 = ready (`*consumedBytes` = 0 for raw PCM; populates fmt if present).
int quantap_wav_consume_header(
    const uint8_t* _Nullable bytes,
    int count,
    int* _Nonnull consumedBytes,
    int* _Nonnull outHasFmt,
    int* _Nonnull outChannels,
    uint32_t* _Nonnull outRate,
    int* _Nonnull outDepth);
#endif

enum {
    quantapHTTPStreamBodyWAV = 0,
    quantapHTTPStreamBodyLPCM = 1
};

int quantap_http_stream_body_sends_wav_header(int body);
int quantap_http_stream_body_stream_path(int body, char* _Nullable out, int cap);
int quantap_http_stream_body_content_type(
    int body, const char* _Nullable dlnaMime, char* _Nullable out, int cap);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_http_lpcm_content_type_parse(
    const char* _Nullable head, int* _Nullable outBps, double* _Nullable outRate, int* _Nullable outChannels);
int quantap_http_pull_content_type_allows_audio(const char* _Nullable head);
#endif
int quantap_http_stream_body_protocol_info(
    int body, const char* _Nullable dlnaMime, char* _Nullable out, int cap);
int quantap_http_stream_body_didl_lite(
    int body,
    const char* _Nullable streamURL,
    const char* _Nullable dlnaMime,
    const char* _Nullable title,
    const char* _Nullable artist,
    char* _Nullable out,
    int cap);

QUANTAP_C_BRIDGE_END
