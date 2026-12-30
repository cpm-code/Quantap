#pragma once

#include "AudioDecoder.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace quantap::file {

inline constexpr size_t kMaxEmbeddedCoverBytes = 12u * 1024u * 1024u;

inline uint16_t readLE16(const uint8_t* p) {
    return quantap::pcm::loadU16(p);
}

inline uint32_t readLE32(const uint8_t* p) {
    return quantap::pcm::loadU32(p);
}

inline uint64_t readLE64(const uint8_t* p) {
    return static_cast<uint64_t>(readLE32(p)) |
           (static_cast<uint64_t>(readLE32(p + 4)) << 32);
}

inline uint16_t readBE16(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

inline uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

inline uint64_t readBE64(const uint8_t* p) {
    return (static_cast<uint64_t>(readBE32(p)) << 32) |
           static_cast<uint64_t>(readBE32(p + 4));
}

inline int32_t floatToS32(float f) {
    if (!std::isfinite(f)) {
        return 0;
    }
    const double clamped = std::max(-1.0, std::min(1.0, static_cast<double>(f)));
    if (clamped <= -1.0) {
        return quantap::pcm::kInt32Min;
    }
    if (clamped >= 1.0) {
        return quantap::pcm::kInt32Max;
    }
    return static_cast<int32_t>(std::llround(clamped * quantap::pcm::kInt32MaxD));
}

inline std::string trimNullTerminated(const uint8_t* data, size_t len) {
    size_t end = len;
    while (end > 0 && data[end - 1] == '\0') {
        --end;
    }
    return std::string(reinterpret_cast<const char*>(data), end);
}

inline uint32_t parseLeadingUint(const std::string& value) {
    if (value.empty()) {
        return 0;
    }
    const char* p = value.c_str();
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    if (*p == '-') {
        return 0u;
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(p, &end, 10);
    if (end == p) {
        return 0u;
    }
    if (errno == ERANGE || parsed > UINT32_MAX) {
        return UINT32_MAX;
    }
    return static_cast<uint32_t>(parsed);
}

inline void parseSlashPair(const std::string& raw, uint32_t& primary, uint32_t& total) {
    if (raw.empty()) {
        return;
    }
    const size_t slash = raw.find('/');
    const uint32_t first = parseLeadingUint(raw.substr(0, slash));
    if (first > 0 && first <= 65535) {
        primary = first;
    }
    if (slash != std::string::npos && slash + 1 < raw.size()) {
        const uint32_t second = parseLeadingUint(raw.substr(slash + 1));
        if (second > 0 && second <= 65535) {
            total = second;
        }
    }
}

class PCMFileDecoder final : public AudioDecoder {
  public:
    PCMFileDecoder(
        FILE* fp,
        AudioFileInfo info,
        AudioFileMetadata meta,
        uint64_t dataOffset,
        uint16_t bytesPerSample,
        uint16_t blockAlign,
        bool littleEndian,
        bool isFloat,
        uint16_t validBitsPerSample = 0)
        : mFile(fp),
          mInfo(info),
          mMeta(std::move(meta)),
          mDataOffset(dataOffset),
          mBytesPerSample(bytesPerSample),
          mBlockAlign(blockAlign),
          mLittleEndian(littleEndian),
          mIsFloat(isFloat),
          mValidBits(validBitsPerSample > 0 ? validBitsPerSample : static_cast<uint16_t>(bytesPerSample * 8u)) {}

    ~PCMFileDecoder() override {
        if (mFile != nullptr) {
            std::fclose(mFile);
            mFile = nullptr;
        }
    }

    PCMFileDecoder(const PCMFileDecoder&) = delete;
    PCMFileDecoder& operator=(const PCMFileDecoder&) = delete;

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        const uint16_t ch = mInfo.channels;
        if (mFile == nullptr || outInterleaved == nullptr || frames == 0 || mFrame >= mInfo.totalFrames ||
            ch == 0 || mBytesPerSample == 0 ||
            mBlockAlign < static_cast<uint32_t>(ch) * static_cast<uint32_t>(mBytesPerSample)) {
            return 0;
        }
        constexpr uint64_t kReadChunkFrames = 16384;
        const uint64_t totalToRead = std::min(frames, mInfo.totalFrames - mFrame);
        uint64_t totalGot = 0;
        while (totalGot < totalToRead) {
            const uint64_t chunkFrames = std::min(kReadChunkFrames, totalToRead - totalGot);
            const size_t chunkBytes = static_cast<size_t>(chunkFrames) * mBlockAlign;
            if (mScratch.size() < chunkBytes) {
                mScratch.resize(chunkBytes);
            }
            const size_t gotBytes = std::fread(mScratch.data(), 1, chunkBytes, mFile);
            const uint64_t gotFrames = gotBytes / mBlockAlign;
            if (gotFrames == 0) {
                break;
            }
            int32_t* dst = outInterleaved + static_cast<size_t>(totalGot) * ch;
            const size_t sampleCount = static_cast<size_t>(gotFrames) * ch;
            const uint32_t validMask =
                (!mIsFloat && mValidBits > 0 && mValidBits < 32u) ? (~0u << (32u - mValidBits)) : ~0u;
            if (mBlockAlign == static_cast<uint32_t>(ch) * static_cast<uint32_t>(mBytesPerSample)) {
                quantap::pcm::unpackPCMToLJ(
                    mScratch.data(), sampleCount, mBytesPerSample, mLittleEndian, mIsFloat, dst);
            } else {
                for (uint64_t f = 0; f < gotFrames; ++f) {
                    const uint8_t* framePtr = mScratch.data() + static_cast<size_t>(f) * mBlockAlign;
                    quantap::pcm::unpackPCMToLJ(
                        framePtr, ch, mBytesPerSample, mLittleEndian, mIsFloat, dst + static_cast<size_t>(f) * ch);
                }
            }
            if (validMask != ~0u) {
                const uint32x4_t vMask = vdupq_n_u32(validMask);
                size_t i = 0;
                for (; i + 4 <= sampleCount; i += 4) {
                    vst1q_s32(dst + i, vreinterpretq_s32_u32(vandq_u32(vreinterpretq_u32_s32(vld1q_s32(dst + i)), vMask)));
                }
                for (; i < sampleCount; ++i) {
                    dst[i] = static_cast<int32_t>(static_cast<uint32_t>(dst[i]) & validMask);
                }
            }
            totalGot += gotFrames;
            mFrame += gotFrames;
            if (gotFrames < chunkFrames) {
                break;
            }
        }
        return totalGot;
    }

    bool seekToFrame(uint64_t frame) override {
        if (mFile == nullptr || mBlockAlign == 0) {
            return false;
        }
        const uint64_t clamped = std::min(frame, mInfo.totalFrames);
        if (clamped > std::numeric_limits<uint64_t>::max() / mBlockAlign) {
            return false;
        }
        const uint64_t byteOff = clamped * static_cast<uint64_t>(mBlockAlign);
        constexpr uint64_t kMaxOff = static_cast<uint64_t>(std::numeric_limits<off_t>::max());
        if (byteOff > kMaxOff || mDataOffset > kMaxOff - byteOff) {
            return false;
        }
        const auto pos = static_cast<off_t>(mDataOffset + byteOff);
        if (fseeko(mFile, pos, SEEK_SET) != 0) {
            return false;
        }
        mFrame = clamped;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    FILE* mFile = nullptr;
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mDataOffset = 0;
    uint16_t mBytesPerSample = 0;
    uint16_t mBlockAlign = 0;
    bool mLittleEndian = true;
    bool mIsFloat = false;
    uint16_t mValidBits = 0;
    uint64_t mFrame = 0;
    std::vector<uint8_t> mScratch;
};

} // namespace quantap::file
