#pragma once

#include <AudioToolbox/AudioConverter.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapBitExactWAVOk = 0,
    quantapBitExactWAVNotWAV = 1,
    quantapBitExactWAVNotIntegerPCM = 2,
    quantapBitExactWAVNotStereo = 3,
    quantapBitExactWAVUnsupportedDepth = 4,
    quantapBitExactWAVEmpty = 5
};

typedef struct QuantapBitExactWAVFmt {
    double sampleRate;
    int channels;
    int validBits;
    int containerBytes;
    int dataOffset;
    int dataByteCount;
    /// channels for NotStereo; depth for UnsupportedDepth; else 0.
    int detail;
} QuantapBitExactWAVFmt;

typedef struct QuantapBitExactPatternDecide {
    int depthBits;
    double sampleRate;
    double seconds;
    int frames;
} QuantapBitExactPatternDecide;

/// Parse RIFF/WAVE for BitExact diagnostic load (stereo integer 16/24 only, no PCM packing).
int quantap_bitexact_wav_parse(
    const uint8_t* _Nullable bytes,
    int count,
    QuantapBitExactWAVFmt* _Nonnull out);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Left-justified 24-in-32 has a zero LSByte. Right-justified uses low 24 bits.
int quantap_bitexact_wav_is_high_aligned(
    const uint8_t* _Nullable pcm,
    int samples,
    int containerBytes);
#endif

/// Pack 24-in-32 / 16-in-32 WAVEFORMATEXTENSIBLE to packed 24/16; returns error code.
int quantap_bitexact_wav_pack_integer_pcm(
    const uint8_t* _Nullable pcm,
    int pcmCount,
    int channels,
    int containerBytes,
    int validBits,
    uint8_t* _Nullable out,
    int outCap,
    int* _Nonnull outCount);

/// Classic 44-byte finite PCM WAV header with exact `dataSize` (not HTTP streaming ~2 GiB).
int quantap_bitexact_wav_encode_header(
    uint8_t* _Nullable out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    uint32_t dataSize);

/// Load file bytes (`out == nullptr` queries `*out_count` only). Returns 0 on success, -1 on error.
int32_t quantap_bitexact_file_load(
    const char* _Nullable path,
    uint8_t* _Nullable out,
    int64_t out_cap,
    int64_t* _Nonnull out_count);

/// Create integer→Float32 converter (tries packed ASBD, falls back to high-aligned Int32 on 24-bit failure).
OSStatus quantap_audio_converter_new_integer_to_float(
    double sample_rate,
    uint32_t channels,
    int32_t bits_per_channel,
    AudioConverterRef _Nullable* _Nonnull out_converter,
    int32_t* _Nonnull out_packed);

OSStatus quantap_audio_converter_dispose(AudioConverterRef _Nullable converter);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Reset + ConvertComplexBuffer (falls back to ConvertBuffer on failure).
OSStatus quantap_audio_converter_convert_pcm(
    AudioConverterRef _Nullable converter,
    UInt32 frames,
    const void* _Nonnull source,
    UInt32 in_bytes,
    UInt32 channels,
    float* _Nonnull interleaved_out,
    UInt32 dest_float_count);
#endif

/// Packed integer PCM → planar Float32 L/R (unpacks 24-bit LE via `unpack_scratch` when `uses_packed_source == 0`).
OSStatus quantap_audio_converter_convert_packed_to_planar(
    AudioConverterRef _Nullable converter,
    int32_t uses_packed_source,
    int32_t bits_per_channel,
    uint32_t channels,
    const void* _Nonnull packed_source,
    UInt32 frames,
    float* _Nonnull left,
    float* _Nonnull right,
    float* _Nonnull interleaved_scratch,
    UInt32 scratch_floats,
    int32_t* _Nullable unpack_scratch,
    UInt32 unpack_capacity);

/// quantapPattern coerce: int32→int24, sanitize rate, clamp seconds, frame count.
void quantap_bitexact_pattern_decide(
    int depthBitsIn,
    double sampleRateIn,
    double secondsIn,
    double defaultSeconds,
    QuantapBitExactPatternDecide* _Nonnull out);

QUANTAP_C_BRIDGE_END
