#pragma once

#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace quantap::file {
namespace detail {

inline unsigned char asciiToLowerRG(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
}

inline bool isAsciiSpaceRG(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

inline bool equalsIgnoreCaseAsciiRG(const char* a, const char* b) {
    if (a == nullptr || b == nullptr) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (asciiToLowerRG(static_cast<unsigned char>(*a)) !=
            asciiToLowerRG(static_cast<unsigned char>(*b))) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

} // namespace detail

inline bool parseReplayGainDb(const char* value, float* outDb) {
    if (value == nullptr || outDb == nullptr) {
        return false;
    }
    const char* p = value;
    while (detail::isAsciiSpaceRG(static_cast<unsigned char>(*p))) {
        ++p;
    }
    if (*p == '\0') {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const float parsed = std::strtof(p, &end);
    if (end == p || errno == ERANGE || !std::isfinite(parsed)) {
        return false;
    }
    const char* tail = end;
    while (detail::isAsciiSpaceRG(static_cast<unsigned char>(*tail))) {
        ++tail;
    }
    if (*tail != '\0') {
        if (detail::asciiToLowerRG(static_cast<unsigned char>(tail[0])) != 'd' ||
            detail::asciiToLowerRG(static_cast<unsigned char>(tail[1])) != 'b') {
            return false;
        }
        tail += 2;
        while (detail::isAsciiSpaceRG(static_cast<unsigned char>(*tail))) {
            ++tail;
        }
        if (*tail != '\0') {
            return false;
        }
    }
    if (parsed < -60.0f || parsed > 60.0f) {
        return false;
    }
    *outDb = parsed;
    return true;
}

inline bool parseReplayGainPeak(const char* value, float* outPeak) {
    if (value == nullptr || outPeak == nullptr) {
        return false;
    }
    const char* p = value;
    while (detail::isAsciiSpaceRG(static_cast<unsigned char>(*p))) {
        ++p;
    }
    if (*p == '\0') {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const float parsed = std::strtof(p, &end);
    if (end == p || errno == ERANGE || !std::isfinite(parsed)) {
        return false;
    }
    const char* tail = end;
    while (detail::isAsciiSpaceRG(static_cast<unsigned char>(*tail))) {
        ++tail;
    }
    if (*tail != '\0') {
        return false;
    }
    if (!std::isfinite(parsed) || parsed <= 0.0f || parsed > 16.0f) {
        return false;
    }
    *outPeak = parsed;
    return true;
}

inline bool applyReplayGainTag(const char* key, const char* value, AudioFileMetadata& meta) {
    if (key == nullptr || value == nullptr) {
        return false;
    }
    float parsed = 0.0f;
    if (detail::equalsIgnoreCaseAsciiRG(key, "REPLAYGAIN_TRACK_GAIN")) {
        if (!parseReplayGainDb(value, &parsed)) {
            return false;
        }
        meta.replayGainTrackDb = parsed;
        meta.hasReplayGainTrackDb = true;
        return true;
    }
    if (detail::equalsIgnoreCaseAsciiRG(key, "REPLAYGAIN_ALBUM_GAIN")) {
        if (!parseReplayGainDb(value, &parsed)) {
            return false;
        }
        meta.replayGainAlbumDb = parsed;
        meta.hasReplayGainAlbumDb = true;
        return true;
    }
    if (detail::equalsIgnoreCaseAsciiRG(key, "REPLAYGAIN_TRACK_PEAK")) {
        if (!parseReplayGainPeak(value, &parsed)) {
            return false;
        }
        meta.replayGainTrackPeak = parsed;
        meta.hasReplayGainTrackPeak = true;
        return true;
    }
    if (detail::equalsIgnoreCaseAsciiRG(key, "REPLAYGAIN_ALBUM_PEAK")) {
        if (!parseReplayGainPeak(value, &parsed)) {
            return false;
        }
        meta.replayGainAlbumPeak = parsed;
        meta.hasReplayGainAlbumPeak = true;
        return true;
    }
    return false;
}

namespace detail {

inline bool readMP4BoxHeaderRG(
    const uint8_t* data,
    size_t size,
    size_t offset,
    uint64_t* outPayloadOffset,
    uint64_t* outPayloadSize,
    uint64_t* outNextOffset,
    char outType[4]) {
    if (offset >= size || size - offset < 8) {
        return false;
    }
    const uint32_t size32 = readBE32(data + offset);
    std::memcpy(outType, data + offset + 4, 4);
    uint64_t headerSize = 8;
    uint64_t boxSize = size32;
    if (size32 == 1) {
        if (size - offset < 16) {
            return false;
        }
        headerSize = 16;
        boxSize = readBE64(data + offset + 8);
        if (boxSize < headerSize) {
            return false;
        }
    } else if (size32 == 0) {
        boxSize = static_cast<uint64_t>(size - offset);
    } else if (boxSize < headerSize) {
        return false;
    }
    if (boxSize > static_cast<uint64_t>(size - offset)) {
        return false;
    }
    *outPayloadOffset = static_cast<uint64_t>(offset) + headerSize;
    *outPayloadSize = boxSize - headerSize;
    *outNextOffset = static_cast<uint64_t>(offset) + boxSize;
    return true;
}

inline bool mp4TypeEqualsRG(const char type[4], const char target[4]) {
    return std::memcmp(type, target, 4) == 0;
}

} // namespace detail

inline void parseMP4FreeformAtomReplayGain(const uint8_t* payload, size_t size, AudioFileMetadata& meta) {
    if (payload == nullptr || size < 8) {
        return;
    }
    std::string name;
    std::string value;
    size_t offset = 0;
    while (offset < size) {
        uint64_t childOff = 0;
        uint64_t childSize = 0;
        uint64_t nextOff = 0;
        char type[4]{};
        if (!detail::readMP4BoxHeaderRG(payload, size, offset, &childOff, &childSize, &nextOff, type)) {
            break;
        }
        if (detail::mp4TypeEqualsRG(type, "name") && childSize > 4) {
            name.assign(reinterpret_cast<const char*>(payload + childOff + 4), static_cast<size_t>(childSize - 4));
        } else if (detail::mp4TypeEqualsRG(type, "data") && childSize > 8 && value.empty()) {
            // MP4 data atom starts with 4-byte type indicator (1 = UTF-8 text) + 4-byte locale.
            const uint32_t dataType = readBE32(payload + childOff);
            if (dataType == 1) {
                value.assign(reinterpret_cast<const char*>(payload + childOff + 8), static_cast<size_t>(childSize - 8));
            }
        }
        offset = static_cast<size_t>(nextOff);
    }
    if (!name.empty() && !value.empty()) {
        applyReplayGainTag(name.c_str(), value.c_str(), meta);
    }
}

inline void parseMP4IlstReplayGain(const uint8_t* data, size_t size, AudioFileMetadata& meta) {
    if (data == nullptr || size < 8) {
        return;
    }
    size_t offset = 0;
    while (offset < size) {
        uint64_t childOff = 0;
        uint64_t childSize = 0;
        uint64_t nextOff = 0;
        char type[4]{};
        if (!detail::readMP4BoxHeaderRG(data, size, offset, &childOff, &childSize, &nextOff, type)) {
            break;
        }
        if (detail::mp4TypeEqualsRG(type, "----")) {
            parseMP4FreeformAtomReplayGain(data + childOff, static_cast<size_t>(childSize), meta);
        }
        offset = static_cast<size_t>(nextOff);
    }
}

inline void parseMP4MetaReplayGain(const uint8_t* rawMeta, size_t rawLen, AudioFileMetadata& meta) {
    if (rawMeta == nullptr || rawLen < 8) {
        return;
    }
    // Full-box meta begins with a 4-byte version/flags header; fall back to 0 for non-standard writers.
    const size_t startOffsets[2] = {4, 0};
    for (size_t startOff : startOffsets) {
        if (startOff >= rawLen) continue;
        const uint8_t* metaData = rawMeta + startOff;
        const size_t metaLen = rawLen - startOff;
        size_t ilstOff = 0;
        bool foundIlst = false;
        while (ilstOff < metaLen) {
            uint64_t ilstPayload = 0;
            uint64_t ilstSize = 0;
            uint64_t ilstNext = 0;
            char ilstType[4]{};
            if (!detail::readMP4BoxHeaderRG(metaData, metaLen, ilstOff, &ilstPayload, &ilstSize, &ilstNext, ilstType)) {
                break;
            }
            if (detail::mp4TypeEqualsRG(ilstType, "ilst")) {
                foundIlst = true;
                parseMP4IlstReplayGain(metaData + ilstPayload, static_cast<size_t>(ilstSize), meta);
            }
            ilstOff = static_cast<size_t>(ilstNext);
        }
        if (foundIlst) break;
    }
}

inline void parseMP4ReplayGainBoxes(const uint8_t* data, size_t size, AudioFileMetadata& meta) {
    if (data == nullptr || size < 8) {
        return;
    }
    size_t moovOff = 0;
    while (moovOff < size) {
        uint64_t moovPayload = 0;
        uint64_t moovSize = 0;
        uint64_t moovNext = 0;
        char moovType[4]{};
        if (!detail::readMP4BoxHeaderRG(data, size, moovOff, &moovPayload, &moovSize, &moovNext, moovType)) {
            break;
        }
        if (detail::mp4TypeEqualsRG(moovType, "moov")) {
            const uint8_t* moovData = data + moovPayload;
            const auto moovLen = static_cast<size_t>(moovSize);
            size_t udtaOff = 0;
            while (udtaOff < moovLen) {
                uint64_t udtaPayload = 0;
                uint64_t udtaSize = 0;
                uint64_t udtaNext = 0;
                char udtaType[4]{};
                if (!detail::readMP4BoxHeaderRG(moovData, moovLen, udtaOff, &udtaPayload, &udtaSize, &udtaNext, udtaType)) {
                    break;
                }
                if (detail::mp4TypeEqualsRG(udtaType, "udta")) {
                    const uint8_t* udtaData = moovData + udtaPayload;
                    const auto udtaLen = static_cast<size_t>(udtaSize);
                    size_t metaOff = 0;
                    while (metaOff < udtaLen) {
                        uint64_t metaPayload = 0;
                        uint64_t metaSize = 0;
                        uint64_t metaNext = 0;
                        char metaType[4]{};
                        if (!detail::readMP4BoxHeaderRG(udtaData, udtaLen, metaOff, &metaPayload, &metaSize, &metaNext, metaType)) {
                            break;
                        }
                        if (detail::mp4TypeEqualsRG(metaType, "meta") && metaSize >= 8) {
                            parseMP4MetaReplayGain(udtaData + metaPayload, static_cast<size_t>(metaSize), meta);
                        }
                        metaOff = static_cast<size_t>(metaNext);
                    }
                }
                udtaOff = static_cast<size_t>(udtaNext);
            }
        }
        moovOff = static_cast<size_t>(moovNext);
    }
}

} // namespace quantap::file
