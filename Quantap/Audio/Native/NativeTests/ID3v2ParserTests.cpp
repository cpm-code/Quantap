#include "ID3v2Parser.hpp"
#include "NativeTestAssert.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using quantap::file::AudioFileMetadata;
using quantap::file::parseID3v2;

void appendSynchsafe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 21) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 14) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 7) & 0x7Fu));
    out.push_back(static_cast<uint8_t>(v & 0x7Fu));
}

void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

std::vector<uint8_t> unsynchroniseBytes(const std::vector<uint8_t>& src) {
    std::vector<uint8_t> out;
    out.reserve(src.size() * 2);
    for (size_t i = 0; i < src.size(); ++i) {
        out.push_back(src[i]);
        if (src[i] == 0xFFu && i + 1 < src.size() && ((src[i + 1] & 0xE0u) == 0xE0u || src[i + 1] == 0x00u)) {
            out.push_back(0x00u);
        }
    }
    return out;
}

std::vector<uint8_t> buildApicPayload(const std::string& mime, const std::vector<uint8_t>& image) {
    std::vector<uint8_t> body;
    body.push_back(0x00u);
    body.insert(body.end(), mime.begin(), mime.end());
    body.push_back(0x00u);
    body.push_back(0x03u);
    body.push_back(0x00u);
    body.insert(body.end(), image.begin(), image.end());
    return body;
}

void appendFrameV24(
    std::vector<uint8_t>& frames,
    const char id[4],
    uint8_t flag1,
    const std::vector<uint8_t>& payload) {
    frames.insert(frames.end(), id, id + 4);
    appendSynchsafe32(frames, static_cast<uint32_t>(payload.size()));
    frames.push_back(0x00u);
    frames.push_back(flag1);
    frames.insert(frames.end(), payload.begin(), payload.end());
}

std::vector<uint8_t> wrapID3(uint8_t version, uint8_t tagFlags, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> tag{'I', 'D', '3', version, 0x00u, tagFlags};
    appendSynchsafe32(tag, static_cast<uint32_t>(body.size()));
    tag.insert(tag.end(), body.begin(), body.end());
    return tag;
}

QUANTAP_NATIVE_BELT_VOID(testID3v24DLIUnsyncAndSkipCompressedEncrypted) {
    const std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0xFF, 0x00, 0x42, 0xFF, 0xD9};
    const std::vector<uint8_t> apicRaw = buildApicPayload("image/jpeg", jpeg);
    const std::vector<uint8_t> apicUnsync = unsynchroniseBytes(apicRaw);

    std::vector<uint8_t> apicWithDLI;
    appendSynchsafe32(apicWithDLI, static_cast<uint32_t>(apicRaw.size()));
    apicWithDLI.insert(apicWithDLI.end(), apicUnsync.begin(), apicUnsync.end());

    std::vector<uint8_t> frames;
    // Compressed TIT2 (0x08) and encrypted TPE1 (0x04) must be skipped without corrupting later frames.
    appendFrameV24(frames, "TIT2", 0x09u, {0x00, 0x00, 0x00, 0x05, 0x78, 0x9C, 0x01, 0x02});
    appendFrameV24(frames, "TPE1", 0x04u, {0x01, 0xAA, 0xBB, 0xCC});
    // Plain UTF-8 TALB after skipped frames.
    appendFrameV24(frames, "TALB", 0x00u, {0x03u, 'A', 'l', 'b', 'u', 'm'});
    // APIC with Data Length Indicator (0x01) + frame unsync (0x02).
    appendFrameV24(frames, "APIC", 0x03u, apicWithDLI);

    const std::vector<uint8_t> tag = wrapID3(4, 0x00u, frames);
    AudioFileMetadata meta{};
    parseID3v2(tag.data(), tag.size(), true, meta);

    QUANTAP_NATIVE_EXPECT(meta.title.empty());
    QUANTAP_NATIVE_EXPECT(meta.artist.empty());
    QUANTAP_NATIVE_EXPECT(meta.album == "Album");
    QUANTAP_NATIVE_EXPECT(meta.coverMime == "image/jpeg");
    QUANTAP_NATIVE_EXPECT_EQ(meta.coverBytes.size(), jpeg.size());
    QUANTAP_NATIVE_EXPECT(meta.coverBytes == jpeg);
}

QUANTAP_NATIVE_BELT_VOID(testID3v2TagLevelUnsyncV23AndV24) {
    const std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE1, 0x12, 0x34, 0xFF, 0xD9};
    const std::vector<uint8_t> apicRaw = buildApicPayload("image/jpeg", jpeg);

    // ID3v2.4 tag-level unsync (0x80): frame header is not unsynced, frame body is unsynced.
    {
        std::vector<uint8_t> frames;
        appendFrameV24(frames, "APIC", 0x00u, unsynchroniseBytes(apicRaw));
        const std::vector<uint8_t> tag = wrapID3(4, 0x80u, frames);
        AudioFileMetadata meta{};
        parseID3v2(tag.data(), tag.size(), true, meta);
        QUANTAP_NATIVE_EXPECT(meta.coverMime == "image/jpeg");
        QUANTAP_NATIVE_EXPECT(meta.coverBytes == jpeg);
    }

    // ID3v2.3 tag-level unsync (0x80): entire tag body after 10-byte header is unsynced.
    {
        std::vector<uint8_t> rawBody;
        rawBody.insert(rawBody.end(), {'A', 'P', 'I', 'C'});
        appendBE32(rawBody, static_cast<uint32_t>(apicRaw.size()));
        rawBody.push_back(0x00u);
        rawBody.push_back(0x00u);
        rawBody.insert(rawBody.end(), apicRaw.begin(), apicRaw.end());
        const std::vector<uint8_t> tag = wrapID3(3, 0x80u, unsynchroniseBytes(rawBody));
        AudioFileMetadata meta{};
        parseID3v2(tag.data(), tag.size(), true, meta);
        QUANTAP_NATIVE_EXPECT(meta.coverMime == "image/jpeg");
        QUANTAP_NATIVE_EXPECT(meta.coverBytes == jpeg);
    }
}

} // namespace
