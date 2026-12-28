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
            if (haveComm) {
                std::fclose(fp);
                return nullptr;
            }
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
            const uint16_t parsedChannels = readBE16(comm.data());
            const uint32_t parsedFrames = readBE32(comm.data() + 2);
            const uint16_t parsedBits = readBE16(comm.data() + 6);
            const double rawRate = readIEEE80(comm.data() + 8);
            if (!std::isfinite(rawRate) ||
                rawRate < static_cast<double>(kMinFileSampleRate) ||
                rawRate > static_cast<double>(kMaxFileSampleRate)) {
                std::fclose(fp);
                return nullptr;
            }
            const uint32_t parsedRate = static_cast<uint32_t>(std::llround(rawRate));
            bool parsedLE = littleEndian;
            bool parsedIsFloat = isFloat;
            bool parsedValid = false;
            if (isAifc) {
                if (toRead >= 22) {
                    const uint8_t* comp = comm.data() + 18;
                    if (std::memcmp(comp, "NONE", 4) == 0) {
                        parsedLE = false;
                        parsedIsFloat = false;
                        parsedValid = true;
                    } else if (std::memcmp(comp, "sowt", 4) == 0) {
                        parsedLE = true;
                        parsedIsFloat = false;
                        parsedValid = true;
                    } else if (std::memcmp(comp, "fl32", 4) == 0) {
                        parsedLE = false;
                        parsedIsFloat = true;
                        parsedValid = true;
                    }
                }
            } else {
                parsedValid = true;
            }
            if (!parsedValid) {
                std::fclose(fp);
                return nullptr;
            }
            channels = parsedChannels;
            totalFrames = parsedFrames;
            bitsPerSample = parsedBits;
            sampleRate = parsedRate;
            littleEndian = parsedLE;
            isFloat = parsedIsFloat;
            haveComm = true;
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
    if (!haveComm || !haveSsnd || channels == 0 || (bitsPerSample % 8) != 0 ||
        bytesPerSample < 2 || bytesPerSample > 4 || (isFloat && bytesPerSample != 4)) {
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
    return std::make_unique<PCMFileDecoder>(
        fp, info, std::move(meta), dataOffset, bytesPerSample, static_cast<uint16_t>(blockAlign), littleEndian, isFloat);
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
