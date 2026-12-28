#include "AudioDecoder.hpp"
#include "ID3v2Parser.hpp"
#include "NativeTestAssert.hpp"
#include "ReplayGainParse.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

using quantap::file::applyReplayGainTag;
using quantap::file::AudioFileMetadata;
using quantap::file::parseID3v2;
using quantap::file::parseMP4ReplayGainBoxes;
using quantap::file::parseReplayGainDb;
using quantap::file::parseReplayGainPeak;

void appendSynchsafe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 21) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 14) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 7) & 0x7Fu));
    out.push_back(static_cast<uint8_t>(v & 0x7Fu));
}

void appendFrameV24(
    std::vector<uint8_t>& frames,
    const char id[4],
    const std::vector<uint8_t>& payload) {
    frames.insert(frames.end(), id, id + 4);
    appendSynchsafe32(frames, static_cast<uint32_t>(payload.size()));
    frames.push_back(0x00u);
    frames.push_back(0x00u);
    frames.insert(frames.end(), payload.begin(), payload.end());
}

void appendFrameV22(
    std::vector<uint8_t>& frames,
    const char id[3],
    const std::vector<uint8_t>& payload) {
    const auto sz = static_cast<uint32_t>(payload.size());
    frames.insert(frames.end(), id, id + 3);
    frames.push_back(static_cast<uint8_t>((sz >> 16) & 0xFFu));
    frames.push_back(static_cast<uint8_t>((sz >> 8) & 0xFFu));
    frames.push_back(static_cast<uint8_t>(sz & 0xFFu));
    frames.insert(frames.end(), payload.begin(), payload.end());
}

std::vector<uint8_t> wrapID3(uint8_t version, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> tag{'I', 'D', '3', version, 0x00u, 0x00u};
    appendSynchsafe32(tag, static_cast<uint32_t>(body.size()));
    tag.insert(tag.end(), body.begin(), body.end());
    return tag;
}

std::vector<uint8_t> makeTxxxSingleByte(uint8_t enc, const std::string& desc, const std::string& val) {
    std::vector<uint8_t> payload;
    payload.push_back(enc);
    payload.insert(payload.end(), desc.begin(), desc.end());
    payload.push_back(0x00u);
    payload.insert(payload.end(), val.begin(), val.end());
    return payload;
}

void appendUtf16LE(std::vector<uint8_t>& out, const std::string& ascii) {
    for (char c : ascii) {
        out.push_back(static_cast<uint8_t>(c));
        out.push_back(0x00u);
    }
}

void appendUtf16BE(std::vector<uint8_t>& out, const std::string& ascii) {
    for (char c : ascii) {
        out.push_back(0x00u);
        out.push_back(static_cast<uint8_t>(c));
    }
}

std::vector<uint8_t> makeTxxxUtf16LE(const std::string& desc, const std::string& val) {
    std::vector<uint8_t> payload;
    payload.push_back(0x01u);
    payload.push_back(0xFFu);
    payload.push_back(0xFEu);
    appendUtf16LE(payload, desc);
    payload.push_back(0x00u);
    payload.push_back(0x00u);
    payload.push_back(0xFFu);
    payload.push_back(0xFEu);
    appendUtf16LE(payload, val);
    return payload;
}

std::vector<uint8_t> makeTxxxUtf16BE(const std::string& desc, const std::string& val) {
    std::vector<uint8_t> payload;
    payload.push_back(0x02u);
    appendUtf16BE(payload, desc);
    payload.push_back(0x00u);
    payload.push_back(0x00u);
    appendUtf16BE(payload, val);
    return payload;
}

bool near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

QUANTAP_NATIVE_TEST_VOID(testReplayGainDbValidAndInvalid) {
    float db = 0.0f;
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("-6.52 dB", &db) && near(db, -6.52f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("  +3.25DB  ", &db) && near(db, 3.25f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("0.00db", &db) && near(db, 0.0f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("-4.5", &db) && near(db, -4.5f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("-60.0 dB", &db) && near(db, -60.0f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainDb("60.0 dB", &db) && near(db, 60.0f));

    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb(nullptr, &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("-6.5 dB", nullptr));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("   ", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("NaN", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("inf dB", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("-inf", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("-60.1 dB", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("60.1 dB", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("1e100 dB", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("-6.5 dBx", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("-6.5 foo", &db));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainDb("abc", &db));
}

QUANTAP_NATIVE_TEST_VOID(testReplayGainPeakValidAndInvalid) {
    float peak = 0.0f;
    QUANTAP_NATIVE_EXPECT(parseReplayGainPeak("0.987654", &peak) && near(peak, 0.987654f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainPeak("  1.0  ", &peak) && near(peak, 1.0f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainPeak("0.0001", &peak) && near(peak, 0.0001f));
    QUANTAP_NATIVE_EXPECT(parseReplayGainPeak("16.0", &peak) && near(peak, 16.0f));

    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak(nullptr, &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("1.0", nullptr));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("0.0", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("-0.5", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("16.01", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("NaN", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("inf", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("1.0 dB", &peak));
    QUANTAP_NATIVE_EXPECT(!parseReplayGainPeak("1.0x", &peak));
}

QUANTAP_NATIVE_TEST_VOID(testApplyReplayGainTagCaseInsensitive) {
    AudioFileMetadata meta{};
    QUANTAP_NATIVE_EXPECT(applyReplayGainTag("replaygain_track_gain", "-5.25 dB", meta));
    QUANTAP_NATIVE_EXPECT(applyReplayGainTag("ReplayGain_Album_Gain", "-7.50 dB", meta));
    QUANTAP_NATIVE_EXPECT(applyReplayGainTag("REPLAYGAIN_TRACK_PEAK", "0.9123", meta));
    QUANTAP_NATIVE_EXPECT(applyReplayGainTag("replaygain_album_PEAK", "1.0234", meta));
    QUANTAP_NATIVE_EXPECT(!applyReplayGainTag("ARTIST", "Someone", meta));
    QUANTAP_NATIVE_EXPECT(!applyReplayGainTag("REPLAYGAIN_TRACK_GAIN", "bogus", meta));
    QUANTAP_NATIVE_EXPECT(!applyReplayGainTag(nullptr, "1.0", meta));
    QUANTAP_NATIVE_EXPECT(!applyReplayGainTag("REPLAYGAIN_TRACK_PEAK", nullptr, meta));

    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -5.25f));
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainAlbumDb && near(meta.replayGainAlbumDb, -7.50f));
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.9123f));
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainAlbumPeak && near(meta.replayGainAlbumPeak, 1.0234f));
}

QUANTAP_NATIVE_TEST_VOID(testID3v2TxxxReplayGainEncodingsAndTruncated) {
    // UTF-8, Latin-1, UTF-16 LE BOM, UTF-16 BE
    {
        std::vector<uint8_t> frames;
        appendFrameV24(frames, "TXXX", makeTxxxSingleByte(3, "REPLAYGAIN_TRACK_GAIN", "-3.45 dB"));
        appendFrameV24(frames, "TXXX", makeTxxxSingleByte(0, "replaygain_album_gain", "-8.10 dB"));
        appendFrameV24(frames, "TXXX", makeTxxxUtf16LE("REPLAYGAIN_TRACK_PEAK", "0.8765"));
        appendFrameV24(frames, "TXXX", makeTxxxUtf16BE("replaygain_album_peak", "0.9991"));
        const std::vector<uint8_t> tag = wrapID3(4, frames);

        AudioFileMetadata meta{};
        parseID3v2(tag.data(), tag.size(), false, meta);
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -3.45f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainAlbumDb && near(meta.replayGainAlbumDb, -8.10f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.8765f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainAlbumPeak && near(meta.replayGainAlbumPeak, 0.9991f));
    }

    // ID3v2.2 TXX frame
    {
        std::vector<uint8_t> frames;
        appendFrameV22(frames, "TXX", makeTxxxSingleByte(0, "REPLAYGAIN_TRACK_GAIN", "+1.5 dB"));
        const std::vector<uint8_t> tag = wrapID3(2, frames);

        AudioFileMetadata meta{};
        parseID3v2(tag.data(), tag.size(), false, meta);
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, 1.5f));
        QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainAlbumDb);
    }

    // Truncated / malformed TXXX frames must not crash or populate ReplayGain fields
    {
        std::vector<uint8_t> frames;
        appendFrameV24(frames, "TXXX", {0x03u});
        appendFrameV24(frames, "TXXX", {0x01u, 0xFFu, 0xFEu, 'R', 0x00u});
        appendFrameV24(frames, "TXXX", {0x03u, 'R', 'G', 0x00u});
        appendFrameV24(frames, "TXXX", {0x09u, 'a', 0x00u, '1'});
        const std::vector<uint8_t> tag = wrapID3(4, frames);

        AudioFileMetadata meta{};
        parseID3v2(tag.data(), tag.size(), false, meta);
        QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainTrackDb);
        QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainAlbumDb);
        QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainTrackPeak);
        QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainAlbumPeak);
    }
}

void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

std::vector<uint8_t> makeMP4Box(const char type[4], const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> box;
    appendBE32(box, static_cast<uint32_t>(8 + payload.size()));
    box.insert(box.end(), type, type + 4);
    box.insert(box.end(), payload.begin(), payload.end());
    return box;
}

std::vector<uint8_t> makeMP4Freeform(const std::string& name, const std::string& value, uint32_t dataType = 1) {
    std::vector<uint8_t> namePayload{0, 0, 0, 0};
    namePayload.insert(namePayload.end(), name.begin(), name.end());
    auto nameBox = makeMP4Box("name", namePayload);

    std::vector<uint8_t> dataPayload;
    appendBE32(dataPayload, dataType);
    appendBE32(dataPayload, 0);
    dataPayload.insert(dataPayload.end(), value.begin(), value.end());
    auto dataBox = makeMP4Box("data", dataPayload);

    std::vector<uint8_t> freeformPayload;
    freeformPayload.insert(freeformPayload.end(), nameBox.begin(), nameBox.end());
    freeformPayload.insert(freeformPayload.end(), dataBox.begin(), dataBox.end());
    return makeMP4Box("----", freeformPayload);
}

QUANTAP_NATIVE_TEST_VOID(testMP4FreeformReplayGainBoxes) {
    auto rgTrackGain = makeMP4Freeform("replaygain_track_gain", "-4.75 dB");
    auto rgAlbumPeak = makeMP4Freeform("replaygain_album_peak", "0.954321");
    auto ignoredNonUtf8 = makeMP4Freeform("replaygain_album_gain", "-9.0 dB", 0);

    std::vector<uint8_t> ilstPayload;
    ilstPayload.insert(ilstPayload.end(), rgTrackGain.begin(), rgTrackGain.end());
    ilstPayload.insert(ilstPayload.end(), rgAlbumPeak.begin(), rgAlbumPeak.end());
    ilstPayload.insert(ilstPayload.end(), ignoredNonUtf8.begin(), ignoredNonUtf8.end());
    auto ilst = makeMP4Box("ilst", ilstPayload);

    std::vector<uint8_t> metaPayload{0, 0, 0, 0};
    metaPayload.insert(metaPayload.end(), ilst.begin(), ilst.end());
    auto metaBox = makeMP4Box("meta", metaPayload);
    auto udta = makeMP4Box("udta", metaBox);
    auto moov = makeMP4Box("moov", udta);

    AudioFileMetadata meta{};
    parseMP4ReplayGainBoxes(moov.data(), moov.size(), meta);
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -4.75f));
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainAlbumPeak && near(meta.replayGainAlbumPeak, 0.954321f));
    QUANTAP_NATIVE_EXPECT(!meta.hasReplayGainAlbumDb);

    // Truncated box must not crash or populate metadata.
    AudioFileMetadata empty{};
    parseMP4ReplayGainBoxes(moov.data(), moov.size() / 2, empty);
    QUANTAP_NATIVE_EXPECT(!empty.hasReplayGainTrackDb);
    QUANTAP_NATIVE_EXPECT(!empty.hasReplayGainAlbumPeak);
}

void appendBE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

void appendLE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void appendLE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

void appendBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

std::vector<uint8_t> makeMP4Box64(const char type[4], const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> box;
    appendBE32(box, 1u);
    box.insert(box.end(), type, type + 4);
    appendBE64(box, 16u + payload.size());
    box.insert(box.end(), payload.begin(), payload.end());
    return box;
}

std::vector<uint8_t> makeMoovWithMeta(
    const std::string& trackGain,
    const std::string& trackPeak,
    bool headerlessMeta) {
    auto rgGain = makeMP4Freeform("replaygain_track_gain", trackGain);
    auto rgPeak = makeMP4Freeform("replaygain_track_peak", trackPeak);
    std::vector<uint8_t> ilstPayload;
    ilstPayload.insert(ilstPayload.end(), rgGain.begin(), rgGain.end());
    ilstPayload.insert(ilstPayload.end(), rgPeak.begin(), rgPeak.end());
    auto ilst = makeMP4Box("ilst", ilstPayload);

    std::vector<uint8_t> metaPayload;
    if (!headerlessMeta) {
        metaPayload.insert(metaPayload.end(), {0, 0, 0, 0});
    }
    metaPayload.insert(metaPayload.end(), ilst.begin(), ilst.end());
    auto metaBox = makeMP4Box("meta", metaPayload);
    auto udta = makeMP4Box("udta", metaBox);
    return makeMP4Box("moov", udta);
}

std::string writeTempBytesRG(const std::vector<uint8_t>& bytes, const char* ext) {
    char tmpl[128]{};
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/quantap_rg_XXXXXX");
    const int fd = mkstemp(tmpl);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    close(fd);
    std::string path = std::string(tmpl) + ext;
    std::rename(tmpl, path.c_str());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(f != nullptr);
    if (f != nullptr) {
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
    }
    return path;
}

QUANTAP_NATIVE_TEST_VOID(testMP4QuickTimeHeaderlessMetaAndMoovAfterMdat) {
    std::vector<uint8_t> file;
    auto ftyp = makeMP4Box("ftyp", {'M', '4', 'A', ' ', 0, 0, 0, 0});
    auto mdat = makeMP4Box64("mdat", std::vector<uint8_t>(128u, 0xAAu));
    auto moov = makeMoovWithMeta("-3.25 dB", "0.8750", true);
    file.insert(file.end(), ftyp.begin(), ftyp.end());
    file.insert(file.end(), mdat.begin(), mdat.end());
    file.insert(file.end(), moov.begin(), moov.end());

    AudioFileMetadata meta{};
    parseMP4ReplayGainBoxes(file.data(), file.size(), meta);
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -3.25f));
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.8750f));
}

bool createALACFile(const std::string& path) {
    CFStringRef cfPath = CFStringCreateWithCString(nullptr, path.c_str(), kCFStringEncodingUTF8);
    if (cfPath == nullptr) return false;
    CFURLRef url = CFURLCreateWithFileSystemPath(nullptr, cfPath, kCFURLPOSIXPathStyle, false);
    CFRelease(cfPath);
    if (url == nullptr) return false;

    AudioStreamBasicDescription outFmt{};
    outFmt.mSampleRate = 44100.0;
    outFmt.mFormatID = kAudioFormatAppleLossless;
    outFmt.mChannelsPerFrame = 2;
    outFmt.mFramesPerPacket = 4096;

    AudioStreamBasicDescription inFmt{};
    inFmt.mSampleRate = 44100.0;
    inFmt.mFormatID = kAudioFormatLinearPCM;
    inFmt.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    inFmt.mBitsPerChannel = 16;
    inFmt.mChannelsPerFrame = 2;
    inFmt.mBytesPerFrame = 4;
    inFmt.mBytesPerPacket = 4;
    inFmt.mFramesPerPacket = 1;

    ExtAudioFileRef ext = nullptr;
    OSStatus err = ExtAudioFileCreateWithURL(url, kAudioFileM4AType, &outFmt, nullptr, kAudioFileFlags_EraseFile, &ext);
    CFRelease(url);
    if (err != noErr || ext == nullptr) return false;
    err = ExtAudioFileSetProperty(ext, kExtAudioFileProperty_ClientDataFormat, sizeof(inFmt), &inFmt);
    if (err == noErr) {
        std::vector<int16_t> samples(4096u * 2u, 0);
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(samples.size() * sizeof(int16_t));
        abl.mBuffers[0].mData = samples.data();
        err = ExtAudioFileWrite(ext, 4096u, &abl);
    }
    ExtAudioFileDispose(ext);
    return err == noErr;
}

bool injectUdtaIntoM4A(const std::string& path, bool headerlessMeta, const std::string& gain, const std::string& peak) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> bytes(static_cast<size_t>(std::max<long>(0, len)));
    if (!bytes.empty()) std::fread(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);

    auto rgGain = makeMP4Freeform("replaygain_track_gain", gain);
    auto rgPeak = makeMP4Freeform("replaygain_track_peak", peak);
    std::vector<uint8_t> ilstPayload;
    ilstPayload.insert(ilstPayload.end(), rgGain.begin(), rgGain.end());
    ilstPayload.insert(ilstPayload.end(), rgPeak.begin(), rgPeak.end());
    auto ilst = makeMP4Box("ilst", ilstPayload);
    std::vector<uint8_t> metaPayload;
    if (!headerlessMeta) metaPayload.insert(metaPayload.end(), {0, 0, 0, 0});
    metaPayload.insert(metaPayload.end(), ilst.begin(), ilst.end());
    auto udta = makeMP4Box("udta", makeMP4Box("meta", metaPayload));

    size_t off = 0;
    while (off + 8 <= bytes.size()) {
        const uint32_t sz = (uint32_t(bytes[off]) << 24) | (uint32_t(bytes[off + 1]) << 16) |
                            (uint32_t(bytes[off + 2]) << 8) | uint32_t(bytes[off + 3]);
        if (sz < 8 || off + sz > bytes.size()) break;
        if (std::memcmp(bytes.data() + off + 4, "moov", 4) == 0) {
            const uint32_t newSz = sz + static_cast<uint32_t>(udta.size());
            bytes[off] = static_cast<uint8_t>((newSz >> 24) & 0xFFu);
            bytes[off + 1] = static_cast<uint8_t>((newSz >> 16) & 0xFFu);
            bytes[off + 2] = static_cast<uint8_t>((newSz >> 8) & 0xFFu);
            bytes[off + 3] = static_cast<uint8_t>(newSz & 0xFFu);
            bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(off + sz), udta.begin(), udta.end());
            std::FILE* out = std::fopen(path.c_str(), "wb");
            if (out == nullptr) return false;
            std::fwrite(bytes.data(), 1, bytes.size(), out);
            std::fclose(out);
            return true;
        }
        off += sz;
    }
    return false;
}

QUANTAP_NATIVE_TEST_VOID(testALACFileEndToEndReplayGainStandardAndQuickTimeMeta) {
    for (bool headerless : {false, true}) {
        char tmpl[128]{};
        std::snprintf(tmpl, sizeof(tmpl), "/tmp/quantap_alac_rg_XXXXXX");
        const int fd = mkstemp(tmpl);
        QUANTAP_NATIVE_EXPECT(fd >= 0);
        close(fd);
        std::string path = std::string(tmpl) + ".m4a";
        std::rename(tmpl, path.c_str());

        QUANTAP_NATIVE_EXPECT(createALACFile(path));
        const char* gain = headerless ? "-5.50 dB" : "-7.25 dB";
        const char* peak = headerless ? "0.8125" : "0.9375";
        QUANTAP_NATIVE_EXPECT(injectUdtaIntoM4A(path, headerless, gain, peak));

        auto dec = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), true, false);
        QUANTAP_NATIVE_EXPECT(dec != nullptr);
        if (dec) {
            const float expGain = headerless ? -5.50f : -7.25f;
            const float expPeak = headerless ? 0.8125f : 0.9375f;
            QUANTAP_NATIVE_EXPECT(dec->metadata().hasReplayGainTrackDb &&
                                  near(dec->metadata().replayGainTrackDb, expGain));
            QUANTAP_NATIVE_EXPECT(dec->metadata().hasReplayGainTrackPeak &&
                                  near(dec->metadata().replayGainTrackPeak, expPeak));
        }
        std::remove(path.c_str());
    }
}

void writeIEEE80(std::vector<uint8_t>& out, uint32_t rate) {
    // Power-of-two exact representation for 48000 Hz.
    const int exp = 16383 + 15;
    const uint64_t mant = static_cast<uint64_t>(rate) << (63 - 15);
    appendBE16(out, static_cast<uint16_t>(exp));
    appendBE64(out, mant);
}

std::vector<uint8_t> makeMinimalFLACWithVorbisRG(const std::string& gain, const std::string& peak) {
    std::vector<uint8_t> out = {'f', 'L', 'a', 'C'};
    // STREAMINFO (34 bytes, not last)
    out.push_back(0x00u);
    out.push_back(0x00u);
    out.push_back(0x00u);
    out.push_back(34u);
    appendBE16(out, 4096u);
    appendBE16(out, 4096u);
    out.insert(out.end(), {0, 0, 0, 0, 0, 0});
    // 48000 Hz (20b), 2ch->1 (3b), 16bps->15 (5b), totalSamples=0 (36b)
    const uint64_t pack = (uint64_t(48000) << 44) | (uint64_t(1) << 41) | (uint64_t(15) << 36);
    appendBE64(out, pack);
    out.insert(out.end(), 16u, 0u);

    // VORBIS_COMMENT (last metadata block)
    std::vector<uint8_t> vc;
    const std::string vendor = "quantap";
    appendLE32(vc, static_cast<uint32_t>(vendor.size()));
    vc.insert(vc.end(), vendor.begin(), vendor.end());
    appendLE32(vc, 2u);
    const std::string c1 = "REPLAYGAIN_TRACK_GAIN=" + gain;
    const std::string c2 = "REPLAYGAIN_TRACK_PEAK=" + peak;
    appendLE32(vc, static_cast<uint32_t>(c1.size()));
    vc.insert(vc.end(), c1.begin(), c1.end());
    appendLE32(vc, static_cast<uint32_t>(c2.size()));
    vc.insert(vc.end(), c2.begin(), c2.end());

    out.push_back(0x84u);
    const uint32_t vcLen = static_cast<uint32_t>(vc.size());
    out.push_back(static_cast<uint8_t>((vcLen >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((vcLen >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(vcLen & 0xFFu));
    out.insert(out.end(), vc.begin(), vc.end());
    return out;
}

QUANTAP_NATIVE_TEST_VOID(testFLACWAVAIFFEndToEndReplayGainProbe) {
    // FLAC Vorbis comments
    {
        const std::string path = writeTempBytesRG(makeMinimalFLACWithVorbisRG("-4.25 dB", "0.9000"), ".flac");
        quantap::file::AudioFileInfo info{};
        quantap::file::AudioFileMetadata meta{};
        QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(path.c_str(), &info, &meta, false));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -4.25f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.9000f));
        std::remove(path.c_str());
    }

    std::vector<uint8_t> frames;
    appendFrameV24(frames, "TXXX", makeTxxxSingleByte(3, "REPLAYGAIN_TRACK_GAIN", "-6.00 dB"));
    appendFrameV24(frames, "TXXX", makeTxxxSingleByte(3, "REPLAYGAIN_TRACK_PEAK", "0.7500"));
    const auto id3 = wrapID3(4, frames);

    // WAV id3 chunk
    {
        std::vector<uint8_t> wav;
        wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
        appendLE32(wav, 0u);
        wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
        appendLE32(wav, 16u);
        appendLE16(wav, 1u);
        appendLE16(wav, 2u);
        appendLE32(wav, 48000u);
        appendLE32(wav, 48000u * 4u);
        appendLE16(wav, 4u);
        appendLE16(wav, 16u);
        wav.insert(wav.end(), {'d', 'a', 't', 'a'});
        appendLE32(wav, 16u);
        wav.insert(wav.end(), 16u, 0u);
        wav.insert(wav.end(), {'i', 'd', '3', ' '});
        appendLE32(wav, static_cast<uint32_t>(id3.size()));
        wav.insert(wav.end(), id3.begin(), id3.end());
        if ((id3.size() & 1u) != 0u) wav.push_back(0u);
        const uint32_t riffSize = static_cast<uint32_t>(wav.size() - 8u);
        wav[4] = static_cast<uint8_t>(riffSize & 0xFFu);
        wav[5] = static_cast<uint8_t>((riffSize >> 8) & 0xFFu);
        wav[6] = static_cast<uint8_t>((riffSize >> 16) & 0xFFu);
        wav[7] = static_cast<uint8_t>((riffSize >> 24) & 0xFFu);

        const std::string path = writeTempBytesRG(wav, ".wav");
        quantap::file::AudioFileInfo info{};
        quantap::file::AudioFileMetadata meta{};
        QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(path.c_str(), &info, &meta, false));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -6.00f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.7500f));
        std::remove(path.c_str());
    }

    // AIFF id3 chunk
    {
        std::vector<uint8_t> body;
        body.insert(body.end(), {'A', 'I', 'F', 'F', 'C', 'O', 'M', 'M'});
        appendBE32(body, 18u);
        appendBE16(body, 2u);
        appendBE32(body, 4u);
        appendBE16(body, 16u);
        writeIEEE80(body, 48000u);
        body.insert(body.end(), {'S', 'S', 'N', 'D'});
        appendBE32(body, 24u);
        appendBE32(body, 0u);
        appendBE32(body, 0u);
        body.insert(body.end(), 16u, 0u);
        body.insert(body.end(), {'i', 'd', '3', ' '});
        appendBE32(body, static_cast<uint32_t>(id3.size()));
        body.insert(body.end(), id3.begin(), id3.end());
        if ((id3.size() & 1u) != 0u) body.push_back(0u);

        std::vector<uint8_t> aiff;
        aiff.insert(aiff.end(), {'F', 'O', 'R', 'M'});
        appendBE32(aiff, static_cast<uint32_t>(body.size()));
        aiff.insert(aiff.end(), body.begin(), body.end());

        const std::string path = writeTempBytesRG(aiff, ".aiff");
        quantap::file::AudioFileInfo info{};
        quantap::file::AudioFileMetadata meta{};
        QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(path.c_str(), &info, &meta, false));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -6.00f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.7500f));
        std::remove(path.c_str());
    }
}

} // namespace
