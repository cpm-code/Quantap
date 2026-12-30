#pragma once

#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "ReplayGainParse.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace quantap::file {

inline constexpr size_t kMaxID3ChunkBytes = 16u * 1024u * 1024u;
inline constexpr size_t kMaxMetaFieldBytes = 64u * 1024u;

namespace detail {

inline uint32_t readSynchsafe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0] & 0x7Fu) << 21) |
           (static_cast<uint32_t>(p[1] & 0x7Fu) << 14) |
           (static_cast<uint32_t>(p[2] & 0x7Fu) << 7) |
           static_cast<uint32_t>(p[3] & 0x7Fu);
}

inline bool isValidID3v24FrameID(const uint8_t* p) {
    for (int i = 0; i < 4; ++i) {
        const uint8_t c = p[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!ok) {
            return false;
        }
    }
    return true;
}

inline bool looksLikeID3v24Boundary(const uint8_t* base, size_t at, size_t end) {
    if (at == end) {
        return true;
    }
    if (at > end) {
        return false;
    }
    if (base[at] == 0) {
        return true;
    }
    if (at + 10 > end || !isValidID3v24FrameID(base + at)) {
        return false;
    }
    if ((base[at + 8] & 0x8Fu) != 0u || (base[at + 9] & 0xB0u) != 0u) {
        return false;
    }
    const size_t nextRem = end - (at + 10);
    const uint32_t nextSynch = readSynchsafe32(base + at + 4);
    const uint32_t nextBE = readBE32(base + at + 4);
    return (nextSynch > 0 && nextSynch <= nextRem) || (nextBE > 0 && nextBE <= nextRem);
}

inline uint32_t resolveID3v24FrameSize(const uint8_t* base, size_t headerPos, size_t end) {
    const uint8_t* sz = base + headerPos + 4;
    const uint32_t rawBE = readBE32(sz);
    const uint32_t synch = readSynchsafe32(sz);
    if (((sz[0] | sz[1] | sz[2] | sz[3]) & 0x80u) != 0u) {
        return rawBE;
    }
    if (rawBE == synch) {
        return synch;
    }
    const size_t bodyStart = headerPos + 10;
    const size_t remain = end - bodyStart;
    const bool synchValid = synch > 0 && synch <= remain && looksLikeID3v24Boundary(base, bodyStart + synch, end);
    const bool beValid = rawBE > 0 && rawBE <= remain && looksLikeID3v24Boundary(base, bodyStart + rawBE, end);
    if (!synchValid && beValid) {
        return rawBE;
    }
    return synch;
}

inline void deunsynchronise(const uint8_t* src, size_t len, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(src[i]);
        if (src[i] == 0xFFu && i + 1 < len && src[i + 1] == 0x00u) {
            ++i;
        }
    }
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu) {
        return;
    }
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline std::string decodeID3TextSlice(
    uint8_t enc,
    const uint8_t* p,
    size_t n,
    bool defaultLittleEndian = false) {
    if (p == nullptr || n == 0) {
        return {};
    }
    if (enc == 0) {
        while (n > 0 && p[n - 1] == 0) {
            --n;
        }
        std::string out;
        out.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            if (p[i] == 0) {
                break;
            }
            appendUtf8(out, p[i]);
        }
        return out;
    }
    if (enc == 3) {
        while (n > 0 && p[n - 1] == 0) {
            --n;
        }
        const void* nul = std::memchr(p, 0, n);
        if (nul != nullptr) {
            n = static_cast<size_t>(static_cast<const uint8_t*>(nul) - p);
        }
        return std::string(reinterpret_cast<const char*>(p), n);
    }
    if (enc == 1 || enc == 2) {
        bool littleEndian = (enc == 1) ? defaultLittleEndian : false;
        size_t pos = 0;
        if (enc == 1 && n >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) {
                littleEndian = true;
                pos = 2;
            } else if (p[0] == 0xFE && p[1] == 0xFF) {
                littleEndian = false;
                pos = 2;
            }
        }
        std::string out;
        while (pos + 1 < n) {
            const uint16_t u1 = littleEndian
                                    ? static_cast<uint16_t>(p[pos] | (p[pos + 1] << 8))
                                    : static_cast<uint16_t>((p[pos] << 8) | p[pos + 1]);
            pos += 2;
            if (u1 == 0) {
                break;
            }
            if (u1 >= 0xD800u && u1 <= 0xDBFFu && pos + 1 < n) {
                const uint16_t u2 = littleEndian
                                        ? static_cast<uint16_t>(p[pos] | (p[pos + 1] << 8))
                                        : static_cast<uint16_t>((p[pos] << 8) | p[pos + 1]);
                if (u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                    pos += 2;
                    const uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                    appendUtf8(out, cp);
                    continue;
                }
            }
            appendUtf8(out, u1);
        }
        return out;
    }
    return {};
}

inline std::string decodeID3Text(const uint8_t* data, size_t len) {
    if (data == nullptr || len <= 1) {
        return {};
    }
    return decodeID3TextSlice(data[0], data + 1, std::min(len - 1, kMaxMetaFieldBytes));
}

inline void parseTxxxFrame(const uint8_t* data, size_t len, AudioFileMetadata& meta) {
    if (data == nullptr || len <= 1) {
        return;
    }
    const uint8_t enc = data[0];
    if (enc > 3) {
        return;
    }
    const uint8_t* p = data + 1;
    const size_t n = std::min(len - 1, kMaxMetaFieldBytes);
    size_t descLen = 0;
    size_t valStart = 0;
    bool found = false;
    bool descLittleEndian = false;
    if (enc == 1 || enc == 2) {
        if (enc == 1 && n >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
            descLittleEndian = true;
        }
        for (size_t i = 0; i + 1 < n; i += 2) {
            if (p[i] == 0 && p[i + 1] == 0) {
                descLen = i;
                valStart = i + 2;
                found = true;
                break;
            }
        }
    } else {
        const void* nul = std::memchr(p, 0, n);
        if (nul != nullptr) {
            descLen = static_cast<size_t>(static_cast<const uint8_t*>(nul) - p);
            valStart = descLen + 1;
            found = true;
        }
    }
    if (!found || valStart >= n) {
        return;
    }
    const std::string desc = decodeID3TextSlice(enc, p, descLen, descLittleEndian);
    if (desc.empty()) {
        return;
    }
    const std::string val = decodeID3TextSlice(enc, p + valStart, n - valStart, descLittleEndian);
    if (val.empty()) {
        return;
    }
    applyReplayGainTag(desc.c_str(), val.c_str(), meta);
}

inline size_t skipID3String(const uint8_t* p, size_t len, uint8_t enc) {
    if (enc == 1 || enc == 2) {
        for (size_t i = 0; i + 1 < len; i += 2) {
            if (p[i] == 0 && p[i + 1] == 0) {
                return i + 2;
            }
        }
        return len;
    }
    for (size_t i = 0; i < len; ++i) {
        if (p[i] == 0) {
            return i + 1;
        }
    }
    return len;
}

inline void parseApicFrame(
    const uint8_t* data,
    size_t len,
    bool isV22,
    bool loadCover,
    AudioFileMetadata& meta,
    bool& hasFrontCover) {
    if (!loadCover || data == nullptr || len < 4) {
        return;
    }
    const uint8_t enc = data[0];
    size_t pos = 1;
    std::string mime;
    if (isV22) {
        if (pos + 3 > len) {
            return;
        }
        if (std::memcmp(data + pos, "JPG", 3) == 0) {
            mime = "image/jpeg";
        } else if (std::memcmp(data + pos, "PNG", 3) == 0) {
            mime = "image/png";
        }
        pos += 3;
    } else {
        const size_t mimeStart = pos;
        while (pos < len && data[pos] != 0) {
            ++pos;
        }
        if (pos >= len) {
            return;
        }
        const size_t mimeLen = std::min<size_t>(pos - mimeStart, 63);
        mime.assign(reinterpret_cast<const char*>(data + mimeStart), mimeLen);
        ++pos;
    }
    if (pos >= len) {
        return;
    }
    const uint8_t picType = data[pos++];
    pos += skipID3String(data + pos, len - pos, enc);
    if (pos >= len) {
        return;
    }
    const size_t imgLen = len - pos;
    if (imgLen == 0 || imgLen > kMaxEmbeddedCoverBytes) {
        return;
    }
    const bool isFront = (picType == 3);
    if (hasFrontCover && !isFront) {
        return;
    }
    if (meta.coverBytes.empty() || isFront) {
        meta.coverBytes.assign(data + pos, data + len);
        meta.coverMime = std::move(mime);
        if (isFront) {
            hasFrontCover = true;
        }
    }
}

} // namespace detail

inline void parseID3v2(const uint8_t* data, size_t size, bool loadCover, AudioFileMetadata& meta) {
    if (data == nullptr || size < 10 || std::memcmp(data, "ID3", 3) != 0) {
        return;
    }
    const uint8_t version = data[3];
    if (version < 2 || version > 4) {
        return;
    }
    const uint8_t flags = data[5];
    const bool tagUnsync = (flags & 0x80u) != 0;
    const uint32_t tagSize = detail::readSynchsafe32(data + 6);
    const size_t limit = std::min<size_t>(size, 10u + static_cast<size_t>(tagSize));

    std::vector<uint8_t> tagBuf;
    const uint8_t* base = data;
    size_t pos = 10;
    size_t end = limit;
    if (version <= 3 && tagUnsync) {
        detail::deunsynchronise(data + 10, limit - 10, tagBuf);
        base = tagBuf.data();
        pos = 0;
        end = tagBuf.size();
    }

    if ((flags & 0x40u) != 0 && version >= 3 && pos + 4 <= end) {
        const uint32_t extSize = (version == 4)
                                     ? detail::readSynchsafe32(base + pos)
                                     : readBE32(base + pos);
        const size_t advance = (version == 4) ? extSize : (static_cast<size_t>(extSize) + 4u);
        if (advance > end - pos) {
            return;
        }
        pos += advance;
    }

    std::vector<uint8_t> frameBuf;
    bool hasFrontCover = !meta.coverBytes.empty();
    while (pos < end) {
        if (base[pos] == 0) {
            break;
        }
        char id[5]{};
        uint32_t frameSize = 0;
        uint8_t frameFlags[2]{};
        size_t headerLen = 0;
        if (version == 2) {
            if (pos + 6 > end) {
                break;
            }
            std::memcpy(id, base + pos, 3);
            frameSize = (static_cast<uint32_t>(base[pos + 3]) << 16) |
                        (static_cast<uint32_t>(base[pos + 4]) << 8) |
                        static_cast<uint32_t>(base[pos + 5]);
            headerLen = 6;
        } else {
            if (pos + 10 > end) {
                break;
            }
            std::memcpy(id, base + pos, 4);
            frameSize = (version == 4)
                            ? detail::resolveID3v24FrameSize(base, pos, end)
                            : readBE32(base + pos + 4);
            frameFlags[0] = base[pos + 8];
            frameFlags[1] = base[pos + 9];
            headerLen = 10;
        }
        pos += headerLen;
        if (frameSize == 0 || frameSize > end - pos) {
            break;
        }
        const uint8_t* body = base + pos;
        size_t bodyLen = frameSize;
        pos += frameSize;

        if (version == 3) {
            if ((frameFlags[1] & 0xC0u) != 0) {
                continue;
            }
            if ((frameFlags[1] & 0x20u) != 0) {
                if (bodyLen < 1) {
                    continue;
                }
                ++body;
                --bodyLen;
            }
        } else if (version == 4) {
            if ((frameFlags[1] & 0x0Cu) != 0) {
                continue;
            }
            if (tagUnsync || (frameFlags[1] & 0x02u) != 0) {
                detail::deunsynchronise(body, bodyLen, frameBuf);
                body = frameBuf.data();
                bodyLen = frameBuf.size();
            }
            if ((frameFlags[1] & 0x40u) != 0) {
                if (bodyLen < 1) {
                    continue;
                }
                ++body;
                --bodyLen;
            }
            if ((frameFlags[1] & 0x01u) != 0) {
                if (bodyLen < 4) {
                    continue;
                }
                body += 4;
                bodyLen -= 4;
            }
        }

        if (std::strcmp(id, "APIC") == 0 || std::strcmp(id, "PIC") == 0) {
            detail::parseApicFrame(body, bodyLen, version == 2, loadCover, meta, hasFrontCover);
            continue;
        }
        if (std::strcmp(id, "TXXX") == 0 || std::strcmp(id, "TXX") == 0) {
            detail::parseTxxxFrame(body, bodyLen, meta);
            continue;
        }
        if (id[0] != 'T') {
            continue;
        }
        const std::string val = detail::decodeID3Text(body, bodyLen);
        if (val.empty()) {
            continue;
        }
        if ((std::strcmp(id, "TIT2") == 0 || std::strcmp(id, "TT2") == 0) && meta.title.empty()) {
            meta.title = val;
        } else if ((std::strcmp(id, "TPE1") == 0 || std::strcmp(id, "TP1") == 0) && meta.artist.empty()) {
            meta.artist = val;
        } else if ((std::strcmp(id, "TALB") == 0 || std::strcmp(id, "TAL") == 0) && meta.album.empty()) {
            meta.album = val;
        } else if ((std::strcmp(id, "TPE2") == 0 || std::strcmp(id, "TP2") == 0) && meta.albumArtist.empty()) {
            meta.albumArtist = val;
        } else if ((std::strcmp(id, "TDRC") == 0 || std::strcmp(id, "TYER") == 0 || std::strcmp(id, "TYE") == 0) && meta.year.empty()) {
            meta.year = val.size() > 4 ? val.substr(0, 4) : val;
        } else if ((std::strcmp(id, "TCON") == 0 || std::strcmp(id, "TCO") == 0) && meta.genre.empty()) {
            meta.genre = val;
        } else if ((std::strcmp(id, "TRCK") == 0 || std::strcmp(id, "TRK") == 0) && meta.trackNumber == 0) {
            uint32_t total = 0;
            parseSlashPair(val, meta.trackNumber, total);
            if (meta.trackTotal == 0) {
                meta.trackTotal = total;
            }
        } else if ((std::strcmp(id, "TPOS") == 0 || std::strcmp(id, "TPA") == 0) && meta.discNumber == 0) {
            meta.discNumber = parseLeadingUint(val);
        }
    }
}

} // namespace quantap::file
