#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "DSDDecimator.hpp"
#include "ID3v2Parser.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <sys/types.h>
#include <vector>

namespace quantap::file {
namespace {

constexpr uint64_t kMaxDSFBlockSize = 1048576ULL;
constexpr uint32_t kMaxDFFChunks = 256u;

bool match4(const uint8_t* p, const char* id) {
    return std::memcmp(p, id, 4) == 0;
}

bool readExact(std::FILE* f, void* dst, size_t n) {
    return n == 0 || std::fread(dst, 1, n, f) == n;
}

bool seekAbs(std::FILE* f, uint64_t pos) {
    if (pos > static_cast<uint64_t>(std::numeric_limits<off_t>::max())) {
        return false;
    }
    return fseeko(f, static_cast<off_t>(pos), SEEK_SET) == 0;
}

uint64_t fileSizeOf(std::FILE* f) {
    if (fseeko(f, 0, SEEK_END) != 0) {
        return 0;
    }
    const off_t pos = ftello(f);
    return pos > 0 ? static_cast<uint64_t>(pos) : 0;
}

void readID3At(std::FILE* f, uint64_t offset, uint64_t maxBytes, bool loadCover, AudioFileMetadata& meta) {
    if (maxBytes == 0 || maxBytes > kMaxID3ChunkBytes) {
        return;
    }
    if (!seekAbs(f, offset)) {
        return;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(maxBytes));
    const size_t got = std::fread(buf.data(), 1, buf.size(), f);
    if (got >= 10) {
        parseID3v2(buf.data(), got, loadCover, meta);
    }
}

struct FileCloser {
    void operator()(std::FILE* f) const {
        if (f != nullptr) {
            std::fclose(f);
        }
    }
};

using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

class DSDDecoder final : public AudioDecoder {
  public:
    DSDDecoder(
        FilePtr file,
        const AudioFileInfo& info,
        AudioFileMetadata metadata,
        uint32_t dsdRate,
        uint32_t decimationRatio,
        uint64_t dataOffset,
        uint64_t dataBytes,
        bool isDSF,
        uint32_t blockSizePerChannel,
        bool lsbFirst,
        bool dopMode)
        : mFile(std::move(file)),
          mInfo(info),
          mMetadata(std::move(metadata)),
          mDataOffset(dataOffset),
          mDataBytes(dataBytes),
          mIsDSF(isDSF),
          mBlockSizePerChannel(blockSizePerChannel),
          mLSBFirst(lsbFirst),
          mDoPMode(dopMode) {
        mBlockBuf.assign(
            static_cast<size_t>(mIsDSF ? mBlockSizePerChannel * mInfo.channels : 4096u * mInfo.channels),
            kDSDSilenceByte);
        if (!mDoPMode) {
            mDecimator.emplace(dsdRate, decimationRatio, info.channels, dsdPCMLowPassHz(), dsdPCMGainDb());
            mDecimator->setFullPrecision32(true);
            const size_t chunkBytes = static_cast<size_t>(DSDDecimator::kBlockChunkFrames) * mDecimator->bytesPerStep();
            mChunkCh0.assign(chunkBytes, kDSDSilenceByte);
            if (info.channels > 1u) {
                mChunkCh1.assign(chunkBytes, kDSDSilenceByte);
            }
        }
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMetadata; }
    uint64_t currentFrame() const override { return mCurrentFrame; }
    bool nextDoPMarkerToggle() const override { return mDoPMarkerToggle; }
    void setDoPMarkerToggle(bool toggle) override { mDoPMarkerToggle = toggle; }

    bool seekToFrame(uint64_t frame) override {
        const uint64_t clamped = std::min(frame, mInfo.totalFrames);
        mCurrentFrame = clamped;
        if (mDoPMode) {
            mCurrentDSDByte = clamped * 2u;
            mDoPMarkerToggle = (clamped & 1u) != 0u;
        } else {
            mCurrentDSDByte = clamped * mDecimator->bytesPerStep();
            mDecimator->reset();
        }
        return true;
    }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (outInterleaved == nullptr || frames == 0 || mCurrentFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t remaining = mInfo.totalFrames - mCurrentFrame;
        const uint64_t toRead = std::min(frames, remaining);
        const uint32_t chCount = mInfo.channels;
        const uint64_t totalBytesPerCh = mDataBytes / chCount;

        if (mDoPMode) {
            for (uint64_t f = 0; f < toRead; ++f) {
                for (uint32_t ch = 0; ch < chCount; ++ch) {
                    const uint64_t idx0 = mCurrentDSDByte;
                    const uint64_t idx1 = mCurrentDSDByte + 1u;
                    uint8_t b0 = idx0 < totalBytesPerCh ? readChannelByte(ch, idx0) : kDSDSilenceByte;
                    uint8_t b1 = idx1 < totalBytesPerCh ? readChannelByte(ch, idx1) : kDSDSilenceByte;
                    if (mLSBFirst) {
                        b0 = reverseDSDBits(b0);
                        b1 = reverseDSDBits(b1);
                    }
                    outInterleaved[static_cast<size_t>(f) * chCount + ch] =
                        packDoP11Sample(b0, b1, mDoPMarkerToggle);
                }
                // Toggle once per frame so L and R carry identical DoP 1.1 markers.
                mDoPMarkerToggle = !mDoPMarkerToggle;
                mCurrentDSDByte += 2u;
                ++mCurrentFrame;
            }
            return toRead;
        }

        const uint32_t stepBytes = mDecimator->bytesPerStep();
        uint64_t done = 0u;
        while (done < toRead) {
            const uint64_t chunkFrames = std::min<uint64_t>(toRead - done, DSDDecimator::kBlockChunkFrames);
            const size_t chunkBytes = static_cast<size_t>(chunkFrames) * stepBytes;
            for (size_t i = 0u; i < chunkBytes; ++i) {
                const uint64_t byteIdx = mCurrentDSDByte + i;
                mChunkCh0[i] = byteIdx < totalBytesPerCh ? readChannelByte(0u, byteIdx) : kDSDSilenceByte;
            }
            if (mLSBFirst) {
                reverseDSDBitsBlock(mChunkCh0.data(), mChunkCh0.data(), chunkBytes);
            }
            if (chCount == 2u) {
                for (size_t i = 0u; i < chunkBytes; ++i) {
                    const uint64_t byteIdx = mCurrentDSDByte + i;
                    mChunkCh1[i] = byteIdx < totalBytesPerCh ? readChannelByte(1u, byteIdx) : kDSDSilenceByte;
                }
                if (mLSBFirst) {
                    reverseDSDBitsBlock(mChunkCh1.data(), mChunkCh1.data(), chunkBytes);
                }
                mDecimator->processStereoBlock(
                    mChunkCh0.data(), mChunkCh1.data(), chunkFrames, outInterleaved + done * 2u);
            } else {
                mDecimator->processMonoBlock(mChunkCh0.data(), chunkFrames, outInterleaved + done);
            }
            mCurrentDSDByte += chunkBytes;
            mCurrentFrame += chunkFrames;
            done += chunkFrames;
        }
        return toRead;
    }

  private:
    uint8_t readChannelByte(uint32_t ch, uint64_t byteIdx) {
        if (mIsDSF) {
            const uint64_t blockIdx = byteIdx / mBlockSizePerChannel;
            const uint64_t inBlock = byteIdx % mBlockSizePerChannel;
            const uint64_t absOffset = mDataOffset +
                                       blockIdx * (static_cast<uint64_t>(mBlockSizePerChannel) * mInfo.channels) +
                                       static_cast<uint64_t>(ch) * mBlockSizePerChannel + inBlock;
            if (!mCacheValid || absOffset < mCacheStart || absOffset >= mCacheStart + mCacheLen) {
                const uint64_t blockStart = mDataOffset +
                                            blockIdx * (static_cast<uint64_t>(mBlockSizePerChannel) * mInfo.channels);
                loadCache(blockStart, static_cast<size_t>(mBlockSizePerChannel) * mInfo.channels);
            }
            if (absOffset >= mCacheStart && absOffset < mCacheStart + mCacheLen) {
                return mBlockBuf[static_cast<size_t>(absOffset - mCacheStart)];
            }
            return kDSDSilenceByte;
        }

        const uint64_t absOffset = mDataOffset + byteIdx * mInfo.channels + ch;
        if (!mCacheValid || absOffset < mCacheStart || absOffset >= mCacheStart + mCacheLen) {
            const uint64_t chunkBase = absOffset;
            loadCache(chunkBase, mBlockBuf.size());
        }
        if (absOffset >= mCacheStart && absOffset < mCacheStart + mCacheLen) {
            return mBlockBuf[static_cast<size_t>(absOffset - mCacheStart)];
        }
        return kDSDSilenceByte;
    }

    void loadCache(uint64_t absOffset, size_t maxBytes) {
        const uint64_t endLimit = mDataOffset + mDataBytes;
        if (absOffset >= endLimit) {
            mCacheValid = false;
            mCacheLen = 0;
            return;
        }
        const size_t blockCap = std::min<size_t>(maxBytes, mBlockBuf.size());
        const size_t want = static_cast<size_t>(std::min<uint64_t>(blockCap, endLimit - absOffset));
        if (!seekAbs(mFile.get(), absOffset)) {
            mCacheValid = false;
            mCacheLen = 0;
            return;
        }
        const size_t got = std::fread(mBlockBuf.data(), 1, want, mFile.get());
        if (got == 0) {
            mCacheValid = false;
            mCacheLen = 0;
            return;
        }
        if (mIsDSF && got < blockCap) {
            // Pad truncated final DSF block with silence to avoid per-byte fseek/fread thrashing.
            std::fill_n(mBlockBuf.data() + got, blockCap - got, kDSDSilenceByte);
            mCacheLen = blockCap;
        } else {
            mCacheLen = got;
        }
        mCacheStart = absOffset;
        mCacheValid = true;
    }

    FilePtr mFile;
    AudioFileInfo mInfo{};
    AudioFileMetadata mMetadata{};
    std::optional<DSDDecimator> mDecimator;
    uint64_t mDataOffset = 0;
    uint64_t mDataBytes = 0;
    bool mIsDSF = false;
    uint32_t mBlockSizePerChannel = 0;
    bool mLSBFirst = false;
    bool mDoPMode = false;
    bool mDoPMarkerToggle = false;
    uint64_t mCurrentFrame = 0;
    uint64_t mCurrentDSDByte = 0;
    std::vector<uint8_t> mBlockBuf;
    std::vector<uint8_t> mChunkCh0;
    std::vector<uint8_t> mChunkCh1;
    uint64_t mCacheStart = 0;
    size_t mCacheLen = 0;
    bool mCacheValid = false;
};

std::unique_ptr<AudioDecoder> openDSF(FilePtr file, uint64_t fileSize, bool loadMetadata, bool loadCover, bool dopEnabled) {
    if (fileSize < 92) {
        return nullptr;
    }
    uint8_t hdr[92]{};
    if (!seekAbs(file.get(), 0) || !readExact(file.get(), hdr, sizeof(hdr))) {
        return nullptr;
    }
    if (!match4(hdr, "DSD ") || !match4(hdr + 28, "fmt ") || !match4(hdr + 80, "data")) {
        return nullptr;
    }
    const uint64_t dsdChunkSize = readLE64(hdr + 4);
    const uint64_t metadataOffset = readLE64(hdr + 20);
    const uint64_t fmtChunkSize = readLE64(hdr + 32);
    const uint32_t formatVersion = readLE32(hdr + 40);
    const uint32_t formatID = readLE32(hdr + 44);
    const uint32_t channelNum = readLE32(hdr + 52);
    const uint32_t dsdRate = readLE32(hdr + 56);
    const uint32_t bitsPerSample = readLE32(hdr + 60);
    const uint64_t sampleCount = readLE64(hdr + 64);
    const uint32_t blockSize = readLE32(hdr + 72);
    const uint64_t dataChunkSize = readLE64(hdr + 84);

    if (dsdChunkSize != 28 || fmtChunkSize != 52 || formatVersion != 1 || formatID != 0) {
        return nullptr;
    }
    if (channelNum < 1 || channelNum > 2 || (bitsPerSample != 1 && bitsPerSample != 8)) {
        return nullptr;
    }
    const uint32_t dopCarrier = dopEnabled ? dsdDoPCarrierRate(dsdRate) : 0u;
    const bool dopMode = dopCarrier != 0u;
    const uint32_t ratio = dsdDecimationRatio(dsdRate);
    if ((!dopMode && ratio == 0) || blockSize == 0 || blockSize > kMaxDSFBlockSize || sampleCount == 0) {
        return nullptr;
    }
    if (dataChunkSize <= 12) {
        return nullptr;
    }
    const uint64_t dataOffset = 92;
    const uint64_t dataBytes = dataChunkSize - 12;
    if (dataBytes > fileSize - dataOffset) {
        return nullptr;
    }

    const uint64_t maxBytesPerCh = dataBytes / channelNum;
    const uint64_t maxSamples = maxBytesPerCh > (std::numeric_limits<uint64_t>::max() / 8ULL)
                                    ? std::numeric_limits<uint64_t>::max()
                                    : (maxBytesPerCh * 8ULL);
    const uint64_t effectiveSampleCount = std::min(sampleCount, maxSamples);

    AudioFileInfo info{};
    info.sampleRate = dopMode ? dopCarrier : (dsdRate / ratio);
    info.bitsPerSample = dopMode ? 24 : 32;
    info.channels = static_cast<uint16_t>(channelNum);
    info.totalFrames = dopMode ? (effectiveSampleCount / 16u) : (effectiveSampleCount / ratio);
    info.isDoP = dopMode;
    std::snprintf(info.codec, sizeof(info.codec), "%s", dsdCodecName(dsdRate));
    if (!info.isValid() || info.totalFrames == 0) {
        return nullptr;
    }

    AudioFileMetadata meta{};
    if (loadMetadata && metadataOffset >= dataOffset + dataBytes && metadataOffset < fileSize) {
        readID3At(file.get(), metadataOffset, fileSize - metadataOffset, loadCover, meta);
    }

    return std::make_unique<DSDDecoder>(
        std::move(file),
        info,
        std::move(meta),
        dsdRate,
        ratio,
        dataOffset,
        dataBytes,
        true,
        blockSize,
        bitsPerSample == 1,
        dopMode);
}

std::unique_ptr<AudioDecoder> openDFF(FilePtr file, uint64_t fileSize, bool loadMetadata, bool loadCover, bool dopEnabled) {
    if (fileSize < 16) {
        return nullptr;
    }
    uint8_t top[16]{};
    if (!seekAbs(file.get(), 0) || !readExact(file.get(), top, sizeof(top))) {
        return nullptr;
    }
    if (!match4(top, "FRM8") || !match4(top + 12, "DSD ")) {
        return nullptr;
    }
    const uint64_t formSize = readBE64(top + 4);
    const uint64_t formEnd = (formSize > fileSize - 12) ? fileSize : (12 + formSize);

    uint32_t dsdRate = 0;
    uint16_t channels = 0;
    bool hasUncompressed = false;
    uint64_t dataOffset = 0;
    uint64_t dataBytes = 0;
    uint64_t id3Offset = 0;
    uint64_t id3Bytes = 0;

    uint64_t pos = 16;
    for (uint32_t iter = 0; iter < kMaxDFFChunks && pos <= formEnd && formEnd - pos >= 12; ++iter) {
        uint8_t ch[12]{};
        if (!seekAbs(file.get(), pos) || !readExact(file.get(), ch, sizeof(ch))) {
            break;
        }
        const uint64_t size = readBE64(ch + 4);
        const uint64_t payload = pos + 12;
        if (size > formEnd - payload) {
            break;
        }
        if (match4(ch, "PROP") && size >= 4) {
            uint8_t propType[4]{};
            if (readExact(file.get(), propType, 4) && match4(propType, "SND ")) {
                uint64_t subPos = payload + 4;
                const uint64_t propEnd = payload + size;
                for (uint32_t s = 0; s < kMaxDFFChunks && subPos <= propEnd && propEnd - subPos >= 12; ++s) {
                    uint8_t sub[12]{};
                    if (!seekAbs(file.get(), subPos) || !readExact(file.get(), sub, sizeof(sub))) {
                        break;
                    }
                    const uint64_t subSize = readBE64(sub + 4);
                    const uint64_t subPayload = subPos + 12;
                    if (subSize > propEnd - subPayload) {
                        break;
                    }
                    if (match4(sub, "FS  ") && subSize >= 4) {
                        uint8_t b[4]{};
                        if (readExact(file.get(), b, 4)) {
                            dsdRate = readBE32(b);
                        }
                    } else if (match4(sub, "CHNL") && subSize >= 2) {
                        uint8_t b[2]{};
                        if (readExact(file.get(), b, 2)) {
                            channels = readBE16(b);
                        }
                    } else if (match4(sub, "CMPR") && subSize >= 4) {
                        uint8_t b[4]{};
                        if (readExact(file.get(), b, 4) && match4(b, "DSD ")) {
                            hasUncompressed = true;
                        }
                    }
                    subPos = subPayload + subSize;
                    if ((subSize & 1u) != 0 && subPos < propEnd) {
                        ++subPos;
                    }
                }
            }
        } else if (match4(ch, "DSD ")) {
            dataOffset = payload;
            dataBytes = size;
        } else if (match4(ch, "ID3 ")) {
            id3Offset = payload;
            id3Bytes = size;
        }
        pos = payload + size;
        if ((size & 1u) != 0 && pos < formEnd) {
            ++pos;
        }
    }

    if (!hasUncompressed || channels < 1 || channels > 2 || dataBytes == 0) {
        return nullptr;
    }
    const uint32_t dopCarrier = dopEnabled ? dsdDoPCarrierRate(dsdRate) : 0u;
    const bool dopMode = dopCarrier != 0u;
    const uint32_t ratio = dsdDecimationRatio(dsdRate);
    if (!dopMode && ratio == 0) {
        return nullptr;
    }
    const uint64_t totalFrames = dopMode ? ((dataBytes / channels) / 2u) : ((dataBytes / channels) / (ratio / 8u));
    if (totalFrames == 0) {
        return nullptr;
    }

    AudioFileInfo info{};
    info.sampleRate = dopMode ? dopCarrier : (dsdRate / ratio);
    info.bitsPerSample = dopMode ? 24 : 32;
    info.channels = channels;
    info.totalFrames = totalFrames;
    info.isDoP = dopMode;
    std::snprintf(info.codec, sizeof(info.codec), "%s", dsdCodecName(dsdRate));
    if (!info.isValid()) {
        return nullptr;
    }

    AudioFileMetadata meta{};
    if (loadMetadata && id3Offset > 0 && id3Bytes >= 10) {
        readID3At(file.get(), id3Offset, id3Bytes, loadCover, meta);
    }

    return std::make_unique<DSDDecoder>(
        std::move(file),
        info,
        std::move(meta),
        dsdRate,
        ratio,
        dataOffset,
        dataBytes,
        false,
        0,
        false,
        dopMode);
}

bool supportsDSDExt(const char* ext) {
    if (ext == nullptr) {
        return false;
    }
    return std::strcmp(ext, "dsf") == 0 || std::strcmp(ext, "dff") == 0;
}

std::unique_ptr<AudioDecoder> openDSDDoP(const char* path, bool loadMetadata, bool loadCover, bool dopEnabled) {
    if (path == nullptr || path[0] == '\0') {
        return nullptr;
    }
    FilePtr file(std::fopen(path, "rb"));
    if (!file) {
        return nullptr;
    }
    const uint64_t size = fileSizeOf(file.get());
    if (size < 16) {
        return nullptr;
    }
    uint8_t magic[4]{};
    if (!seekAbs(file.get(), 0) || !readExact(file.get(), magic, 4)) {
        return nullptr;
    }
    if (match4(magic, "DSD ")) {
        return openDSF(std::move(file), size, loadMetadata, loadCover, dopEnabled);
    }
    if (match4(magic, "FRM8")) {
        return openDFF(std::move(file), size, loadMetadata, loadCover, dopEnabled);
    }
    return nullptr;
}

std::unique_ptr<AudioDecoder> openDSD(const char* path, bool loadMetadata, bool loadCover) {
    return openDSDDoP(path, loadMetadata, loadCover, false);
}

} // namespace

namespace {

std::atomic<int32_t> gDSDPCMLowPassHz{0};
std::atomic<int32_t> gDSDPCMGainDb{0};

} // namespace

void setDSDPCMConfig(int32_t lowPassHz, int32_t gainDb) {
    // Negative lowPassHz encodes minimum-phase mode (-1 = Auto, -freq = cutoff Hz).
    int32_t clampedLP = 0;
    if (lowPassHz == -1) {
        clampedLP = -1;
    } else if (lowPassHz < -1) {
        const int64_t mag = -static_cast<int64_t>(lowPassHz);
        clampedLP = -static_cast<int32_t>(std::clamp<int64_t>(mag, 20000, 100000));
    } else if (lowPassHz > 0) {
        clampedLP = std::clamp<int32_t>(lowPassHz, 20000, 100000);
    }
    const int32_t clampedGain = std::clamp<int32_t>(gainDb, 0, 6);
    gDSDPCMLowPassHz.store(clampedLP, std::memory_order_release);
    gDSDPCMGainDb.store(clampedGain, std::memory_order_release);
}

int32_t dsdPCMLowPassHz() {
    return gDSDPCMLowPassHz.load(std::memory_order_acquire);
}

int32_t dsdPCMGainDb() {
    return gDSDPCMGainDb.load(std::memory_order_acquire);
}

const AudioDecoderBackend& dsdBackend() {
    static const AudioDecoderBackend kBackend{
        "DSD",
        supportsDSDExt,
        openDSD,
        openDSDDoP,
    };
    return kBackend;
}

} // namespace quantap::file
