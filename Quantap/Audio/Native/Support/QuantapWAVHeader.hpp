#pragma once

#include "QuantapPCMWord.hpp"

#include <cstdint>
#include <cstring>

namespace quantap::wav {

inline constexpr int kHeaderBytes = 44;
inline constexpr uint16_t kPCMFormat = 1u;
inline constexpr uint16_t kIEEEFloatFormat = 3u;
inline constexpr uint32_t kFmtChunkSize = 16u;
inline constexpr uint32_t kRiffOverhead = 36u;

/// Classic 44-byte WAVE header. `formatTag` is PCM (1) or IEEE float (3).
/// `riffSize` is the RIFF chunk size (usually `kRiffOverhead + dataSize`;
/// HTTP live streams may pass the unknown-length sentinel instead).
inline int storePCMHeader(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    uint32_t dataSize,
    uint32_t riffSize,
    uint16_t formatTag = kPCMFormat) QUANTAP_RT {
    if (out == nullptr || outCap < kHeaderBytes) {
        return 0;
    }
    std::memset(out, 0, static_cast<size_t>(kHeaderBytes));
    quantap::pcm::storeFourCC(out + 0, "RIFF");
    quantap::pcm::storeU32(out + 4, riffSize);
    quantap::pcm::storeFourCC(out + 8, "WAVE");
    quantap::pcm::storeFourCC(out + 12, "fmt ");
    quantap::pcm::storeU32(out + 16, kFmtChunkSize);
    quantap::pcm::storeU16(out + 20, formatTag);
    quantap::pcm::storeU16(out + 22, static_cast<uint16_t>(channels));
    quantap::pcm::storeU32(out + 24, static_cast<uint32_t>(framesPerSecond));
    quantap::pcm::storeU32(
        out + 28,
        static_cast<uint32_t>(framesPerSecond) * static_cast<uint32_t>(bytesPerFrame));
    quantap::pcm::storeU16(out + 32, static_cast<uint16_t>(bytesPerFrame));
    quantap::pcm::storeU16(out + 34, static_cast<uint16_t>(bitDepth));
    quantap::pcm::storeFourCC(out + 36, "data");
    quantap::pcm::storeU32(out + 40, dataSize);
    return kHeaderBytes;
}

inline int storePCMHeader(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    uint32_t dataSize) QUANTAP_RT {
    return storePCMHeader(
        out,
        outCap,
        channels,
        framesPerSecond,
        bytesPerFrame,
        bitDepth,
        dataSize,
        kRiffOverhead + dataSize);
}

} // namespace quantap::wav
