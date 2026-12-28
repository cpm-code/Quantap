#include "FileDecodeEncodeBridge.h"
#include "QuantapPCMWord.hpp"
#include <AudioToolbox/AudioConverter.h>
#include <CoreAudio/AudioHardware.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include "FileDecodePackWide.hpp"
#include "QuantapWAVHeader.hpp"
#include "AudioDeadlinePolicy.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include "AudioDeadlineShared.h"

namespace {

AudioStreamBasicDescription makeIntegerPCMASBD(
    double sampleRate,
    UInt32 channels,
    UInt32 bitsPerChannel,
    bool packed) {
    AudioStreamBasicDescription asbd{};
    asbd.mSampleRate = sampleRate;
    asbd.mFormatID = kAudioFormatLinearPCM;
    AudioFormatFlags flags =
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsSignedInteger) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    if (packed) {
        flags |= static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked);
    }
    asbd.mFormatFlags = flags;
    asbd.mBitsPerChannel = bitsPerChannel;
    asbd.mChannelsPerFrame = channels;
    asbd.mFramesPerPacket = 1;
    const UInt32 bytesPerSample =
        packed ? (bitsPerChannel + 7u) / 8u : 4u;
    asbd.mBytesPerFrame = bytesPerSample * channels;
    asbd.mBytesPerPacket = asbd.mBytesPerFrame;
    return asbd;
}

AudioStreamBasicDescription makeInterleavedFloat32ASBD(
    double sampleRate,
    UInt32 channels) {
    AudioStreamBasicDescription asbd{};
    asbd.mSampleRate = sampleRate;
    asbd.mFormatID = kAudioFormatLinearPCM;
    asbd.mFormatFlags =
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsFloat) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    asbd.mBitsPerChannel = 32;
    asbd.mChannelsPerFrame = channels;
    asbd.mFramesPerPacket = 1;
    asbd.mBytesPerFrame = 4u * channels;
    asbd.mBytesPerPacket = asbd.mBytesPerFrame;
    return asbd;
}

AudioConverterRef tryCreateConverter(
    AudioStreamBasicDescription source,
    AudioStreamBasicDescription dest) {
    AudioConverterRef converter = nullptr;
    const OSStatus status = AudioConverterNew(&source, &dest, &converter);
    if (status == noErr && converter != nullptr) {
        return converter;
    }
    return nullptr;
}

} // namespace

extern "C" OSStatus quantap_audio_converter_new_integer_to_float(
    double sample_rate,
    uint32_t channels,
    int32_t bits_per_channel,
    AudioConverterRef* out_converter,
    int32_t* out_packed) {
    if (out_converter == nullptr || out_packed == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *out_converter = nullptr;
    *out_packed = 0;
    if (!std::isfinite(sample_rate) || !(sample_rate > 0.0) || channels == 0 || bits_per_channel <= 0) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    const UInt32 ch = channels;
    const AudioStreamBasicDescription dest =
        makeInterleavedFloat32ASBD(sample_rate, ch);
    const AudioStreamBasicDescription packed = makeIntegerPCMASBD(
        sample_rate,
        ch,
        static_cast<UInt32>(bits_per_channel),
        true);
    if (AudioConverterRef conv = tryCreateConverter(packed, dest)) {
        *out_converter = conv;
        *out_packed = 1;
        return noErr;
    }
    if (bits_per_channel == 24) {
        AudioStreamBasicDescription unpacked =
            makeIntegerPCMASBD(sample_rate, ch, 24, false);
        unpacked.mFormatFlags |= kAudioFormatFlagIsAlignedHigh;
        unpacked.mBytesPerFrame = 4u * ch;
        unpacked.mBytesPerPacket = unpacked.mBytesPerFrame;
        if (AudioConverterRef conv = tryCreateConverter(unpacked, dest)) {
            *out_converter = conv;
            *out_packed = 0;
            return noErr;
        }
    }
    return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
}

extern "C" OSStatus quantap_audio_converter_dispose(
    AudioConverterRef converter) {
    if (converter == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    return AudioConverterDispose(converter);
}

extern "C" OSStatus quantap_audio_converter_convert_pcm(
    AudioConverterRef converter,
    UInt32 frames,
    const void* source,
    UInt32 in_bytes,
    UInt32 channels,
    float* interleaved_out,
    UInt32 dest_float_count) {
    if (converter == nullptr || source == nullptr || interleaved_out == nullptr || frames == 0 || channels == 0) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    const uint64_t needed = static_cast<uint64_t>(frames) * static_cast<uint64_t>(channels);
    const uint64_t outBytes64 = static_cast<uint64_t>(dest_float_count) * static_cast<uint64_t>(sizeof(float));
    if (needed > UINT32_MAX || static_cast<uint64_t>(dest_float_count) < needed || outBytes64 > UINT32_MAX) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    const UInt32 outBytes = static_cast<UInt32>(outBytes64);
    AudioBufferList inList{};
    inList.mNumberBuffers = 1;
    inList.mBuffers[0].mNumberChannels = channels;
    inList.mBuffers[0].mDataByteSize = in_bytes;
    inList.mBuffers[0].mData = const_cast<void*>(source);

    AudioBufferList outList{};
    outList.mNumberBuffers = 1;
    outList.mBuffers[0].mNumberChannels = channels;
    outList.mBuffers[0].mDataByteSize = outBytes;
    outList.mBuffers[0].mData = interleaved_out;

    (void)AudioConverterReset(converter);
    OSStatus status = AudioConverterConvertComplexBuffer(
        converter,
        frames,
        &inList,
        &outList);
    if (status != noErr) {
        UInt32 outSize = outBytes;
        status = AudioConverterConvertBuffer(
            converter,
            in_bytes,
            source,
            &outSize,
            interleaved_out);
    }
    return status;
}

extern "C" OSStatus quantap_audio_converter_convert_packed_to_planar(
    AudioConverterRef converter,
    int32_t uses_packed_source,
    int32_t bits_per_channel,
    uint32_t channels,
    const void* packed_source,
    UInt32 frames,
    float* left,
    float* right,
    float* interleaved_scratch,
    UInt32 scratch_floats,
    int32_t* unpack_scratch,
    UInt32 unpack_capacity) {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    if (converter == nullptr || packed_source == nullptr || left == nullptr || right == nullptr || interleaved_scratch == nullptr || frames == 0 || channels == 0 || bits_per_channel <= 0) {
        return illegal;
    }
    const uint64_t needed64 = static_cast<uint64_t>(frames) * static_cast<uint64_t>(channels);
    if (needed64 > UINT32_MAX || static_cast<uint64_t>(scratch_floats) < needed64) return illegal;
    const UInt32 needed = static_cast<UInt32>(needed64);

    const void* source = packed_source;
    UInt32 inBytes = 0;
    if (uses_packed_source != 0) {
        const uint64_t bytesPerSample =
            (static_cast<uint64_t>(bits_per_channel) + 7u) / 8u;
        const uint64_t inBytes64 = needed64 * bytesPerSample;
        if (inBytes64 > UINT32_MAX) return illegal;
        inBytes = static_cast<UInt32>(inBytes64);
    } else {
        if (bits_per_channel != 24) return illegal;
        const uint64_t inBytes64 = needed64 * static_cast<uint64_t>(sizeof(int32_t));
        if (unpack_scratch == nullptr || static_cast<uint64_t>(unpack_capacity) < needed64 || inBytes64 > UINT32_MAX) {
            return illegal;
        }
        const auto* packedBytes =
            static_cast<const uint8_t*>(packed_source);
        for (UInt32 i = 0; i < needed; ++i) {
            unpack_scratch[i] = quantap::pcm::loadLJ(packedBytes + static_cast<size_t>(i) * 3u, 3);
        }
        source = unpack_scratch;
        inBytes = static_cast<UInt32>(inBytes64);
    }

    const OSStatus status = quantap_audio_converter_convert_pcm(
        converter,
        frames,
        source,
        inBytes,
        channels,
        interleaved_scratch,
        needed);
    if (status != noErr) return status;

    const size_t stride = channels;
    for (UInt32 i = 0; i < frames; ++i) {
        left[i] = interleaved_scratch[static_cast<size_t>(i) * stride];
        right[i] = stride > 1
                       ? interleaved_scratch[static_cast<size_t>(i) * stride + 1u]
                       : left[i];
    }
    return noErr;
}

extern "C" int32_t quantap_bitexact_file_load(
    const char* path,
    uint8_t* out,
    int64_t out_cap,
    int64_t* out_count) {
    if (out_count == nullptr) return -1;
    *out_count = 0;
    if (path == nullptr || path[0] == '\0') return -1;
    struct stat st{};
    if (stat(path, &st) != 0) return -1;
    if (!S_ISREG(st.st_mode) || st.st_size < 0) return -1;
    const int64_t size = static_cast<int64_t>(st.st_size);
    if (out == nullptr) {
        *out_count = size;
        return 0;
    }
    if (out_cap < size) return -1;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int64_t total = 0;
    while (total < size) {
        const ssize_t n = read(fd, out + total, static_cast<size_t>(size - total));
        if (n < 0) {
            close(fd);
            return -1;
        }
        if (n == 0) break;
        total += static_cast<int64_t>(n);
    }
    close(fd);
    if (total != size) return -1;
    *out_count = total;
    return 0;
}

namespace {

using quantap::pcm::kFourCCData;
using quantap::pcm::kFourCCFmt;
using quantap::pcm::kFourCCRiff;
using quantap::pcm::kFourCCWave;
using quantap::pcm::loadU16;
using quantap::pcm::loadU32;

// WAVEFORMATEXTENSIBLE PCM GUID {00000001-0000-0010-8000-00AA00389B71}
constexpr uint8_t kPCMSubFormat[16] = {
    0x01,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x10,
    0x00,
    0x80,
    0x00,
    0x00,
    0xAA,
    0x00,
    0x38,
    0x9B,
    0x71,
};
// IEEE float GUID {00000003-0000-0010-8000-00AA00389B71}
constexpr uint8_t kFloatSubFormat[16] = {
    0x03,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x10,
    0x00,
    0x80,
    0x00,
    0x00,
    0xAA,
    0x00,
    0x38,
    0x9B,
    0x71,
};

void clearFmt(QuantapBitExactWAVFmt* out) {
    out->sampleRate = 0;
    out->channels = 0;
    out->validBits = 0;
    out->containerBytes = 0;
    out->dataOffset = 0;
    out->dataByteCount = 0;
    out->detail = 0;
}

int parseWAVFmtChunk(
    const uint8_t* chunk,
    int size,
    QuantapBitExactWAVFmt* out,
    int* outIsFloat,
    int* outChannels,
    int* outContainerBytes,
    int* outValidBits,
    double* outRate) {
    if (size < 16) {
        return quantapBitExactWAVNotWAV;
    }
    const int audioFormat = static_cast<int>(loadU16(chunk));
    const int channels = static_cast<int>(loadU16(chunk + 2));
    const uint32_t sampleRateU32 = loadU32(chunk + 4);
    const double rate = static_cast<double>(sampleRateU32);
    const int blockAlign = static_cast<int>(loadU16(chunk + 12));
    const int containerBits = static_cast<int>(loadU16(chunk + 14));
    if (channels != 2) {
        out->detail = channels;
        return quantapBitExactWAVNotStereo;
    }
    if (sampleRateU32 == 0 || containerBits <= 0) {
        return quantapBitExactWAVNotWAV;
    }
    const int minBlockAlign = channels * ((containerBits + 7) / 8);
    if (blockAlign < minBlockAlign) {
        return quantapBitExactWAVNotWAV;
    }
    int isFloat = 0;
    int validBits = containerBits;
    switch (audioFormat) {
    case 1:
        break;
    case 3:
        isFloat = 1;
        break;
    case 0xFFFE: {
        if (size < 40) {
            return quantapBitExactWAVNotWAV;
        }
        const uint8_t* guid = chunk + 24;
        if (std::memcmp(guid, kFloatSubFormat, 16) == 0 ||
            std::memcmp(guid, kPCMSubFormat, 16) != 0) {
            return quantapBitExactWAVNotIntegerPCM;
        }
        const int reportedValid = static_cast<int>(loadU16(chunk + 18));
        if (reportedValid > 0) {
            validBits = reportedValid;
        }
        break;
    }
    default:
        return quantapBitExactWAVNotIntegerPCM;
    }
    *outIsFloat = isFloat;
    *outChannels = channels;
    *outValidBits = validBits;
    *outRate = rate;
    *outContainerBytes = blockAlign / channels;
    return quantapBitExactWAVOk;
}

} // namespace

int quantap_bitexact_wav_parse(
    const uint8_t* bytes,
    int count,
    QuantapBitExactWAVFmt* out) {
    if (out == nullptr) {
        return quantapBitExactWAVNotWAV;
    }
    clearFmt(out);
    if (bytes == nullptr || count < 44) {
        return quantapBitExactWAVNotWAV;
    }
    if (loadU32(bytes) != kFourCCRiff || loadU32(bytes + 8) != kFourCCWave) {
        return quantapBitExactWAVNotWAV;
    }

    int cursor = 12;
    int haveFmt = 0;
    int sawData = 0;
    int isFloat = 0;
    int channels = 0;
    int containerBytes = 0;
    int validBits = 0;
    double rate = 0;

    while (cursor <= count - 8) {
        const uint32_t id = loadU32(bytes + cursor);
        const int size = static_cast<int>(loadU32(bytes + cursor + 4));
        cursor += 8;
        if (size < 0 || size > count - cursor) {
            break;
        }
        if (id == kFourCCFmt) {
            const int status = parseWAVFmtChunk(
                bytes + cursor, size, out, &isFloat, &channels, &containerBytes, &validBits, &rate);
            if (status != quantapBitExactWAVOk) {
                return status;
            }
            haveFmt = 1;
        } else if (id == kFourCCData) {
            out->dataOffset = cursor;
            out->dataByteCount = size;
            sawData = 1;
        }
        if (haveFmt && sawData) {
            break;
        }
        const int64_t next = static_cast<int64_t>(cursor) + size + (size & 1);
        if (next > count) {
            break;
        }
        cursor = static_cast<int>(next);
    }

    if (!haveFmt || !sawData) {
        return quantapBitExactWAVNotWAV;
    }
    if (isFloat) {
        return quantapBitExactWAVNotIntegerPCM;
    }
    if (validBits != 16 && validBits != 24) {
        out->detail = validBits;
        return quantapBitExactWAVUnsupportedDepth;
    }
    if (out->dataByteCount <= 0) {
        return quantapBitExactWAVEmpty;
    }

    out->sampleRate = rate;
    out->channels = channels;
    out->validBits = validBits;
    out->containerBytes = containerBytes;
    return quantapBitExactWAVOk;
}

int quantap_bitexact_wav_is_high_aligned(
    const uint8_t* pcm,
    int samples,
    int containerBytes) {
    if (pcm == nullptr || samples <= 0 || containerBytes != 4) {
        return 0;
    }
    int seen = 0;
    int lowZero = 0;
    for (int i = 0; i < samples && seen < 512; ++i) {
        const uint8_t* w = pcm + static_cast<size_t>(i) * 4u;
        if ((w[0] | w[1] | w[2] | w[3]) == 0) {
            continue;
        }
        ++seen;
        if (w[0] == 0) {
            ++lowZero;
        }
    }
    if (seen == 0) {
        return 1;
    }
    return (lowZero * 4 >= seen * 3) ? 1 : 0;
}

int quantap_bitexact_wav_pack_integer_pcm(
    const uint8_t* pcm,
    int pcmCount,
    int channels,
    int containerBytes,
    int validBits,
    uint8_t* out,
    int outCap,
    int* outCount) {
    if (outCount == nullptr) {
        return quantapBitExactWAVEmpty;
    }
    *outCount = 0;
    if (pcm == nullptr || pcmCount <= 0) {
        return quantapBitExactWAVEmpty;
    }
    const int packedBytes = (validBits + 7) / 8;
    const int ch = std::max(channels, 1);
    const int container = std::max(containerBytes, packedBytes);
    if (container == packedBytes) {
        if (out == nullptr || outCap < pcmCount) {
            return quantapBitExactWAVEmpty;
        }
        std::memcpy(out, pcm, static_cast<size_t>(pcmCount));
        *outCount = pcmCount;
        return quantapBitExactWAVOk;
    }
    if (container != 4 || (packedBytes != 2 && packedBytes != 3)) {
        return quantapBitExactWAVUnsupportedDepth;
    }
    const int frameBytes = container * ch;
    if (frameBytes <= 0 || pcmCount < frameBytes) {
        return quantapBitExactWAVEmpty;
    }
    const int samples = pcmCount / container;
    const int need = samples * packedBytes;
    if (out == nullptr || outCap < need) {
        return quantapBitExactWAVEmpty;
    }
    const int highAligned =
        quantap_bitexact_wav_is_high_aligned(pcm, samples, container);
    file_decode_pack::packContainer32(pcm, samples, packedBytes, highAligned, out);
    *outCount = need;
    return quantapBitExactWAVOk;
}

int quantap_bitexact_wav_encode_header(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    uint32_t dataSize) {
    if (out == nullptr || outCap < 44) {
        return 0;
    }
    return quantap::wav::storePCMHeader(
        out, outCap, channels, framesPerSecond, bytesPerFrame, bitDepth, dataSize);
}

void quantap_bitexact_pattern_decide(
    int depthBitsIn,
    double sampleRateIn,
    double secondsIn,
    double defaultSeconds,
    QuantapBitExactPatternDecide* out) {
    if (out == nullptr) return;
    out->depthBits = (depthBitsIn == 32) ? 24 : depthBitsIn;
    out->sampleRate = quantap_sanitized_rate(sampleRateIn, kPCMMinRate);
    const double safeDefault =
        (std::isfinite(defaultSeconds) && defaultSeconds > 0.0) ? defaultSeconds : 1.0;
    if (std::isfinite(secondsIn) && secondsIn > 0.0) {
        out->seconds = std::min(secondsIn, 30.0);
    } else {
        out->seconds = safeDefault;
    }
    out->seconds = std::min(out->seconds, 3600.0);
    const double frames = std::ceil(out->seconds * out->sampleRate);
    const double clampedFrames =
        std::isfinite(frames) ? std::min(frames, static_cast<double>(INT_MAX)) : 1.0;
    out->frames = std::max(static_cast<int>(clampedFrames), 1);
}
