#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "ID3v2Parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace quantap::file {
namespace {

uint16_t readLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint64_t readLE64(const uint8_t* p) {
    return static_cast<uint64_t>(readLE32(p)) |
           (static_cast<uint64_t>(readLE32(p + 4)) << 32);
}

bool isExtensiblePCM(const uint8_t* subFormat) {
    static const uint8_t kSubPCM[16] = {
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
        0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    return std::memcmp(subFormat, kSubPCM, 16) == 0;
}

bool isExtensibleFloat(const uint8_t* subFormat) {
    static const uint8_t kSubFloat[16] = {
        0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
        0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    return std::memcmp(subFormat, kSubFloat, 16) == 0;
}

std::string trimNullTerminated(const uint8_t* data, size_t len) {
    size_t end = len;
    while (end > 0 && data[end - 1] == '\0') {
        --end;
    }
    return std::string(reinterpret_cast<const char*>(data), end);
}

void parseInfoChunk(FILE* fp, uint64_t size, AudioFileMetadata& meta) {
    uint64_t remaining = size;
    while (remaining >= 8) {
        uint8_t hdr[8]{};
        if (std::fread(hdr, 1, 8, fp) != 8) {
            return;
        }
        remaining -= 8;
        const uint64_t subSize = readLE32(hdr + 4);
        const uint64_t padded = subSize + (subSize & 1u);
        if (padded > remaining) {
            return;
        }
        if (subSize > kMaxMetaFieldBytes) {
            if (fseeko(fp, static_cast<off_t>(padded), SEEK_CUR) != 0) {
                return;
            }
            remaining -= padded;
            continue;
        }
        std::vector<uint8_t> buf(static_cast<size_t>(subSize));
        if (subSize > 0 && std::fread(buf.data(), 1, static_cast<size_t>(subSize), fp) != subSize) {
            return;
        }
        if ((subSize & 1u) != 0) {
            (void)fseeko(fp, 1, SEEK_CUR);
        }
        remaining -= padded;
        const std::string val = trimNullTerminated(buf.data(), buf.size());
        if (std::memcmp(hdr, "INAM", 4) == 0 && meta.title.empty()) {
            meta.title = val;
        } else if (std::memcmp(hdr, "IART", 4) == 0 && meta.artist.empty()) {
            meta.artist = val;
        } else if (std::memcmp(hdr, "IPRD", 4) == 0 && meta.album.empty()) {
            meta.album = val;
        } else if (std::memcmp(hdr, "ICRD", 4) == 0 && meta.year.empty()) {
            meta.year = val;
        } else if (std::memcmp(hdr, "IGNR", 4) == 0 && meta.genre.empty()) {
            meta.genre = val;
        } else if (std::memcmp(hdr, "ITRK", 4) == 0 && meta.trackNumber == 0) {
            meta.trackNumber = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        }
    }
}

class WAVDecoder final : public AudioDecoder {
  public:
    WAVDecoder(
        FILE* fp,
        AudioFileInfo info,
        AudioFileMetadata meta,
        uint64_t dataOffset,
        uint16_t bytesPerSample,
        uint16_t blockAlign,
        bool isFloat)
        : mFile(fp),
          mInfo(info),
          mMeta(std::move(meta)),
          mDataOffset(dataOffset),
          mBytesPerSample(bytesPerSample),
          mBlockAlign(blockAlign),
          mIsFloat(isFloat) {}

    ~WAVDecoder() override {
        if (mFile != nullptr) {
            std::fclose(mFile);
            mFile = nullptr;
        }
    }

    WAVDecoder(const WAVDecoder&) = delete;
    WAVDecoder& operator=(const WAVDecoder&) = delete;

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFile == nullptr || outInterleaved == nullptr || frames == 0 || mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t toRead = std::min(frames, mInfo.totalFrames - mFrame);
        const size_t totalBytes = static_cast<size_t>(toRead) * mBlockAlign;
        if (mScratch.size() < totalBytes) {
            mScratch.resize(totalBytes);
        }
        const size_t gotBytes = std::fread(mScratch.data(), 1, totalBytes, mFile);
        const uint64_t gotFrames = gotBytes / mBlockAlign;
        const uint16_t ch = mInfo.channels;
        for (uint64_t f = 0; f < gotFrames; ++f) {
            const uint8_t* framePtr = mScratch.data() + static_cast<size_t>(f) * mBlockAlign;
            for (uint16_t c = 0; c < ch; ++c) {
                const uint8_t* s = framePtr + static_cast<size_t>(c) * mBytesPerSample;
                int32_t v = 0;
                if (mIsFloat && mBytesPerSample == 4) {
                    float flt = 0.0f;
                    std::memcpy(&flt, s, 4);
                    v = floatToS32(flt);
                } else if (mBytesPerSample == 2) {
                    const uint32_t u = static_cast<uint32_t>(s[0]) | (static_cast<uint32_t>(s[1]) << 8);
                    v = static_cast<int32_t>(u << 16);
                } else if (mBytesPerSample == 3) {
                    const uint32_t u = static_cast<uint32_t>(s[0]) |
                                       (static_cast<uint32_t>(s[1]) << 8) |
                                       (static_cast<uint32_t>(s[2]) << 16);
                    v = static_cast<int32_t>(u << 8);
                } else if (mBytesPerSample == 4) {
                    v = static_cast<int32_t>(readLE32(s));
                }
                outInterleaved[static_cast<size_t>(f) * ch + c] = v;
            }
        }
        mFrame += gotFrames;
        return gotFrames;
    }

    bool seekToFrame(uint64_t frame) override {
        if (mFile == nullptr) {
            return false;
        }
        const uint64_t clamped = std::min(frame, mInfo.totalFrames);
        const auto pos = static_cast<off_t>(mDataOffset + clamped * mBlockAlign);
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
    bool mIsFloat = false;
    uint64_t mFrame = 0;
    std::vector<uint8_t> mScratch;
};

bool supportsWAVExtension(const char* ext) {
    return ext != nullptr && (std::strcmp(ext, "wav") == 0 || std::strcmp(ext, "wave") == 0);
}

std::unique_ptr<AudioDecoder> openWAVFile(const char* path, bool loadMetadata, bool loadCover) {
    if (path == nullptr || path[0] == '\0') {
        return nullptr;
    }
    FILE* fp = std::fopen(path, "rb");
    if (fp == nullptr) {
        return nullptr;
    }
    if (fseeko(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return nullptr;
    }
    const off_t fileEnd = ftello(fp);
    if (fileEnd < 12 || fseeko(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return nullptr;
    }
    const uint64_t fileSize = static_cast<uint64_t>(fileEnd);

    uint8_t riff[12]{};
    const bool isRiff = std::fread(riff, 1, 12, fp) == 12 &&
                        std::memcmp(riff, "RIFF", 4) == 0 &&
                        std::memcmp(riff + 8, "WAVE", 4) == 0;
    const bool isRF64 = !isRiff &&
                        std::memcmp(riff, "RF64", 4) == 0 &&
                        std::memcmp(riff + 8, "WAVE", 4) == 0;
    if (!isRiff && !isRF64) {
        std::fclose(fp);
        return nullptr;
    }

    bool haveFmt = false;
    bool haveData = false;
    bool haveDs64 = false;
    bool isFloat = false;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    uint16_t blockAlign = 0;
    uint64_t dataOffset = 0;
    uint64_t dataSize = 0;
    uint64_t ds64DataSize = 0;
    AudioFileMetadata meta;

    while (true) {
        uint8_t hdr[8]{};
        if (std::fread(hdr, 1, 8, fp) != 8) {
            break;
        }
        const uint32_t chunkSize32 = readLE32(hdr + 4);
        const off_t bodyStartOff = ftello(fp);
        if (bodyStartOff < 0 || static_cast<uint64_t>(bodyStartOff) > fileSize) {
            break;
        }
        const uint64_t bodyStart = static_cast<uint64_t>(bodyStartOff);
        const uint64_t remainingFile = fileSize - bodyStart;

        uint64_t chunkSize = chunkSize32;
        if (isRF64 && std::memcmp(hdr, "data", 4) == 0 && chunkSize32 == 0xFFFFFFFFu && haveDs64) {
            chunkSize = ds64DataSize;
        }

        if (isRF64 && std::memcmp(hdr, "ds64", 4) == 0 && chunkSize >= 28 && remainingFile >= 28) {
            uint8_t ds64[28]{};
            if (std::fread(ds64, 1, 28, fp) == 28) {
                ds64DataSize = readLE64(ds64 + 8);
                haveDs64 = true;
            }
        } else if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16) {
            const size_t toRead = static_cast<size_t>(std::min<uint64_t>({chunkSize, remainingFile, 4096u}));
            if (toRead < 16) {
                std::fclose(fp);
                return nullptr;
            }
            std::vector<uint8_t> fmt(toRead);
            if (std::fread(fmt.data(), 1, toRead, fp) != toRead) {
                std::fclose(fp);
                return nullptr;
            }
            const uint16_t tag = readLE16(fmt.data());
            channels = readLE16(fmt.data() + 2);
            sampleRate = readLE32(fmt.data() + 4);
            blockAlign = readLE16(fmt.data() + 12);
            bitsPerSample = readLE16(fmt.data() + 14);
            if (tag == 1) {
                isFloat = false;
                haveFmt = true;
            } else if (tag == 3) {
                isFloat = true;
                haveFmt = true;
            } else if (tag == 0xFFFE && toRead >= 40) {
                if (isExtensiblePCM(fmt.data() + 24)) {
                    isFloat = false;
                    haveFmt = true;
                } else if (isExtensibleFloat(fmt.data() + 24)) {
                    isFloat = true;
                    haveFmt = true;
                }
            }
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataOffset = bodyStart;
            dataSize = std::min<uint64_t>(chunkSize, remainingFile);
            haveData = true;
        } else if (loadMetadata && std::memcmp(hdr, "LIST", 4) == 0 && chunkSize >= 4 && remainingFile >= 4) {
            uint8_t listType[4]{};
            if (std::fread(listType, 1, 4, fp) == 4 && std::memcmp(listType, "INFO", 4) == 0) {
                const uint64_t infoBytes = std::min<uint64_t>(chunkSize - 4, remainingFile - 4);
                parseInfoChunk(fp, infoBytes, meta);
            }
        } else if (
            loadMetadata &&
            (std::memcmp(hdr, "id3 ", 4) == 0 || std::memcmp(hdr, "ID3 ", 4) == 0) &&
            chunkSize >= 10 &&
            chunkSize <= kMaxID3ChunkBytes &&
            chunkSize <= remainingFile) {
            std::vector<uint8_t> id3(static_cast<size_t>(chunkSize));
            if (std::fread(id3.data(), 1, id3.size(), fp) == id3.size()) {
                parseID3v2(id3.data(), id3.size(), loadCover, meta);
            }
        }

        if (chunkSize > remainingFile) {
            break;
        }
        const uint64_t padded = chunkSize + (chunkSize & 1u);
        if (padded > remainingFile) {
            break;
        }
        const uint64_t nextPos = bodyStart + padded;
        if (nextPos >= fileSize || fseeko(fp, static_cast<off_t>(nextPos), SEEK_SET) != 0) {
            break;
        }
    }

    const uint16_t bytesPerSample = static_cast<uint16_t>(bitsPerSample / 8);
    if (!haveFmt || !haveData || channels == 0 || bytesPerSample < 2 || bytesPerSample > 4 ||
        (isFloat && bytesPerSample != 4) || blockAlign < channels * bytesPerSample) {
        std::fclose(fp);
        return nullptr;
    }

    AudioFileInfo info{};
    info.sampleRate = sampleRate;
    info.bitsPerSample = bitsPerSample;
    info.channels = channels;
    info.totalFrames = blockAlign > 0 ? dataSize / blockAlign : 0;
    std::strncpy(info.codec, "WAV", sizeof(info.codec) - 1);
    if (!info.isValid()) {
        std::fclose(fp);
        return nullptr;
    }

    if (fseeko(fp, static_cast<off_t>(dataOffset), SEEK_SET) != 0) {
        std::fclose(fp);
        return nullptr;
    }
    return std::make_unique<WAVDecoder>(fp, info, std::move(meta), dataOffset, bytesPerSample, blockAlign, isFloat);
}

} // namespace

const AudioDecoderBackend& wavBackend() {
    static const AudioDecoderBackend kBackend{
        "quantap-wav",
        supportsWAVExtension,
        openWAVFile,
    };
    return kBackend;
}

} // namespace quantap::file
