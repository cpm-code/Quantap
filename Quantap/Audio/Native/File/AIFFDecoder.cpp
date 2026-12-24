#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "ID3v2Parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace quantap::file {
namespace {

uint16_t readBE16(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

double readIEEE80(const uint8_t* bytes) {
    const int sign = (bytes[0] & 0x80) != 0 ? -1 : 1;
    const int exp = (static_cast<int>(bytes[0] & 0x7F) << 8) | static_cast<int>(bytes[1]);
    uint64_t mant = 0;
    for (int i = 2; i < 10; ++i) {
        mant = (mant << 8) | static_cast<uint64_t>(bytes[i]);
    }
    if (exp == 0 && mant == 0) {
        return 0.0;
    }
    if (exp == 0x7FFF) {
        return 0.0;
    }
    return static_cast<double>(sign) * std::ldexp(static_cast<double>(mant), exp - 16383 - 63);
}

std::string trimNullTerminated(const uint8_t* data, size_t len) {
    size_t end = len;
    while (end > 0 && data[end - 1] == '\0') {
        --end;
    }
    return std::string(reinterpret_cast<const char*>(data), end);
}

class AIFFDecoder final : public AudioDecoder {
  public:
    AIFFDecoder(
        FILE* fp,
        AudioFileInfo info,
        AudioFileMetadata meta,
        uint64_t dataOffset,
        uint16_t bytesPerSample,
        bool littleEndian,
        bool isFloat)
        : mFile(fp),
          mInfo(info),
          mMeta(std::move(meta)),
          mDataOffset(dataOffset),
          mBytesPerSample(bytesPerSample),
          mBlockAlign(static_cast<uint16_t>(bytesPerSample * info.channels)),
          mLittleEndian(littleEndian),
          mIsFloat(isFloat) {}

    ~AIFFDecoder() override {
        if (mFile != nullptr) {
            std::fclose(mFile);
            mFile = nullptr;
        }
    }

    AIFFDecoder(const AIFFDecoder&) = delete;
    AIFFDecoder& operator=(const AIFFDecoder&) = delete;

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
                    const uint32_t bits = mLittleEndian ? readLE32(s) : readBE32(s);
                    float flt = 0.0f;
                    std::memcpy(&flt, &bits, 4);
                    v = floatToS32(flt);
                } else if (mBytesPerSample == 2) {
                    const uint32_t u = mLittleEndian
                                           ? (static_cast<uint32_t>(s[0]) | (static_cast<uint32_t>(s[1]) << 8))
                                           : ((static_cast<uint32_t>(s[0]) << 8) | static_cast<uint32_t>(s[1]));
                    v = static_cast<int32_t>(u << 16);
                } else if (mBytesPerSample == 3) {
                    const uint32_t u = mLittleEndian
                                           ? (static_cast<uint32_t>(s[0]) | (static_cast<uint32_t>(s[1]) << 8) | (static_cast<uint32_t>(s[2]) << 16))
                                           : ((static_cast<uint32_t>(s[0]) << 16) | (static_cast<uint32_t>(s[1]) << 8) | static_cast<uint32_t>(s[2]));
                    v = static_cast<int32_t>(u << 8);
                } else if (mBytesPerSample == 4) {
                    v = static_cast<int32_t>(mLittleEndian ? readLE32(s) : readBE32(s));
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
    bool mLittleEndian = false;
    bool mIsFloat = false;
    uint64_t mFrame = 0;
    std::vector<uint8_t> mScratch;
};

bool supportsAiffExtension(const char* ext) {
    return ext != nullptr &&
           (std::strcmp(ext, "aif") == 0 || std::strcmp(ext, "aiff") == 0 || std::strcmp(ext, "aifc") == 0);
}

std::unique_ptr<AudioDecoder> openAiffFile(const char* path, bool loadMetadata, bool loadCover) {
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

    uint8_t form[12]{};
    if (std::fread(form, 1, 12, fp) != 12 || std::memcmp(form, "FORM", 4) != 0) {
        std::fclose(fp);
        return nullptr;
    }
    const bool isAiff = std::memcmp(form + 8, "AIFF", 4) == 0;
    const bool isAifc = std::memcmp(form + 8, "AIFC", 4) == 0;
    if (!isAiff && !isAifc) {
        std::fclose(fp);
        return nullptr;
    }

    bool haveComm = false;
    bool haveSsnd = false;
    bool littleEndian = false;
    bool isFloat = false;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    uint64_t totalFrames = 0;
    uint64_t dataOffset = 0;
    uint64_t ssndPayloadBytes = 0;
    AudioFileMetadata meta;

    while (true) {
        uint8_t hdr[8]{};
        if (std::fread(hdr, 1, 8, fp) != 8) {
            break;
        }
        const uint64_t chunkSize = readBE32(hdr + 4);
        const uint64_t padded = chunkSize + (chunkSize & 1u);
        const off_t bodyStartOff = ftello(fp);
        if (bodyStartOff < 0 || static_cast<uint64_t>(bodyStartOff) > fileSize) {
            break;
        }
        const uint64_t bodyStart = static_cast<uint64_t>(bodyStartOff);
        const uint64_t remainingFile = fileSize - bodyStart;

        if (std::memcmp(hdr, "COMM", 4) == 0 && chunkSize >= 18) {
            const size_t toRead = static_cast<size_t>(std::min<uint64_t>({chunkSize, remainingFile, 4096u}));
            if (toRead < 18) {
                std::fclose(fp);
                return nullptr;
            }
            std::vector<uint8_t> comm(toRead);
            if (std::fread(comm.data(), 1, toRead, fp) != toRead) {
                std::fclose(fp);
                return nullptr;
            }
            channels = readBE16(comm.data());
            totalFrames = readBE32(comm.data() + 2);
            bitsPerSample = readBE16(comm.data() + 6);
            const double rawRate = readIEEE80(comm.data() + 8);
            if (!std::isfinite(rawRate) ||
                rawRate < static_cast<double>(kMinFileSampleRate) ||
                rawRate > static_cast<double>(kMaxFileSampleRate)) {
                std::fclose(fp);
                return nullptr;
            }
            sampleRate = static_cast<uint32_t>(std::llround(rawRate));
            if (isAifc && toRead >= 22) {
                const uint8_t* comp = comm.data() + 18;
                if (std::memcmp(comp, "NONE", 4) == 0) {
                    littleEndian = false;
                    isFloat = false;
                    haveComm = true;
                } else if (std::memcmp(comp, "sowt", 4) == 0) {
                    littleEndian = true;
                    isFloat = false;
                    haveComm = true;
                } else if (std::memcmp(comp, "fl32", 4) == 0) {
                    littleEndian = false;
                    isFloat = true;
                    haveComm = true;
                }
            } else {
                haveComm = true;
            }
        } else if (std::memcmp(hdr, "SSND", 4) == 0 && chunkSize >= 8 && remainingFile >= 8) {
            uint8_t ssnd[8]{};
            if (std::fread(ssnd, 1, 8, fp) != 8) {
                std::fclose(fp);
                return nullptr;
            }
            const uint64_t offset = readBE32(ssnd);
            const uint64_t availChunk = std::min<uint64_t>(chunkSize, remainingFile);
            if (offset <= availChunk - 8u) {
                dataOffset = bodyStart + 8u + offset;
                ssndPayloadBytes = availChunk - 8u - offset;
                haveSsnd = true;
            }
        } else if (
            loadMetadata &&
            (std::memcmp(hdr, "NAME", 4) == 0 || std::memcmp(hdr, "AUTH", 4) == 0) &&
            chunkSize > 0 &&
            chunkSize <= kMaxMetaFieldBytes &&
            chunkSize <= remainingFile) {
            std::vector<uint8_t> buf(static_cast<size_t>(chunkSize));
            if (std::fread(buf.data(), 1, buf.size(), fp) == buf.size()) {
                const std::string val = trimNullTerminated(buf.data(), buf.size());
                if (std::memcmp(hdr, "NAME", 4) == 0 && meta.title.empty()) {
                    meta.title = val;
                } else if (std::memcmp(hdr, "AUTH", 4) == 0 && meta.artist.empty()) {
                    meta.artist = val;
                }
            }
        } else if (
            loadMetadata &&
            (std::memcmp(hdr, "ID3 ", 4) == 0 || std::memcmp(hdr, "id3 ", 4) == 0) &&
            chunkSize >= 10 &&
            chunkSize <= kMaxID3ChunkBytes &&
            chunkSize <= remainingFile) {
            std::vector<uint8_t> id3(static_cast<size_t>(chunkSize));
            if (std::fread(id3.data(), 1, id3.size(), fp) == id3.size()) {
                parseID3v2(id3.data(), id3.size(), loadCover, meta);
            }
        }
        if (padded > remainingFile) {
            break;
        }
        const uint64_t nextPos = bodyStart + padded;
        if (nextPos >= fileSize || fseeko(fp, static_cast<off_t>(nextPos), SEEK_SET) != 0) {
            break;
        }
    }

    const uint16_t bytesPerSample = static_cast<uint16_t>(bitsPerSample / 8);
    if (!haveComm || !haveSsnd || channels == 0 || bytesPerSample < 2 || bytesPerSample > 4 ||
        (isFloat && bytesPerSample != 4)) {
        std::fclose(fp);
        return nullptr;
    }

    const uint64_t blockAlign = static_cast<uint64_t>(bytesPerSample) * static_cast<uint64_t>(channels);
    const uint64_t maxFramesInSsnd = blockAlign > 0 ? (ssndPayloadBytes / blockAlign) : 0;
    totalFrames = std::min(totalFrames, maxFramesInSsnd);

    AudioFileInfo info{};
    info.sampleRate = sampleRate;
    info.bitsPerSample = bitsPerSample;
    info.channels = channels;
    info.totalFrames = totalFrames;
    std::strncpy(info.codec, "AIFF", sizeof(info.codec) - 1);
    if (!info.isValid()) {
        std::fclose(fp);
        return nullptr;
    }

    if (dataOffset > fileSize || fseeko(fp, static_cast<off_t>(dataOffset), SEEK_SET) != 0) {
        std::fclose(fp);
        return nullptr;
    }
    return std::make_unique<AIFFDecoder>(fp, info, std::move(meta), dataOffset, bytesPerSample, littleEndian, isFloat);
}

} // namespace

const AudioDecoderBackend& aiffBackend() {
    static const AudioDecoderBackend kBackend{
        "quantap-aiff",
        supportsAiffExtension,
        openAiffFile,
    };
    return kBackend;
}

} // namespace quantap::file
