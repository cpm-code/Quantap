#include "AudioDecoder.hpp"
#include "FileDecoderBridge.h"
#include "GaplessFileStream.hpp"
#include "NativeTestAssert.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

std::filesystem::path pidTempPath(const std::string& name) {
    return std::filesystem::temp_directory_path() /
           ("quantap_p" + std::to_string(static_cast<long>(getpid())) + "_" + name);
}

uint8_t crc8Flac(const uint8_t* data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

uint16_t crc16Flac(const uint8_t* data, size_t len) {
    uint16_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x8005) : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

void pushLE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void pushBE24(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

/// Writes a minimal valid FLAC with 1 verbatim stereo frame (16-, 24-, or 32-bit)
/// and optional Vorbis comments so dr_flac decodes exact bit-for-bit samples.
std::string writeVerbatimFlac(
    const std::string& filename,
    uint32_t sampleRate,
    uint16_t bps,
    const std::vector<int32_t>& interleavedStereo,
    const std::vector<std::string>& comments = {}) {
    const uint16_t channels = 2;
    const uint16_t blockSize = static_cast<uint16_t>(interleavedStereo.size() / channels);
    std::vector<uint8_t> out;
    out.insert(out.end(), {'f', 'L', 'a', 'C'});

    // STREAMINFO (block type 0)
    const bool hasComments = !comments.empty();
    out.push_back(hasComments ? 0x00 : 0x80);
    pushBE24(out, 34);
    pushBE16(out, blockSize);
    pushBE16(out, blockSize);
    pushBE24(out, 0);
    pushBE24(out, 0);
    const uint64_t sr = sampleRate;
    const uint64_t chMinus1 = channels - 1;
    const uint64_t bpsMinus1 = bps - 1;
    const uint64_t total = blockSize;
    const uint64_t packed = (sr << 44) | (chMinus1 << 41) | (bpsMinus1 << 36) | total;
    for (int i = 7; i >= 0; --i) {
        out.push_back(static_cast<uint8_t>((packed >> (i * 8)) & 0xFF));
    }
    out.insert(out.end(), 16, 0); // MD5 = 0 (unspecified)

    if (hasComments) {
        std::vector<uint8_t> vc;
        const std::string vendor = "QuantapTest";
        pushLE32(vc, static_cast<uint32_t>(vendor.size()));
        vc.insert(vc.end(), vendor.begin(), vendor.end());
        pushLE32(vc, static_cast<uint32_t>(comments.size()));
        for (const auto& c : comments) {
            pushLE32(vc, static_cast<uint32_t>(c.size()));
            vc.insert(vc.end(), c.begin(), c.end());
        }
        out.push_back(0x84); // isLast=1, type=4 (VORBIS_COMMENT)
        pushBE24(out, static_cast<uint32_t>(vc.size()));
        out.insert(out.end(), vc.begin(), vc.end());
    }

    // Single verbatim FLAC frame
    const size_t frameStart = out.size();
    out.push_back(0xFF);
    out.push_back(0xF8);
    out.push_back(0x70); // blocksize = 16-bit in footer, sample rate = 20-bit in header
    out.push_back(0x10); // stereo independent, bps = from STREAMINFO
    out.push_back(0x00); // frame number 0
    pushBE16(out, static_cast<uint16_t>(blockSize - 1));
    // 24-bit sample rate? Use code 0x0C/0x0D? Actually dr_flac accepts rate code 0x00 = STREAMINFO!
    out[frameStart + 2] = 0x70;
    out[frameStart + 2] = static_cast<uint8_t>((0x07 << 4) | 0x00); // bs=16-bit, sr=from STREAMINFO
    const uint8_t crc8 = crc8Flac(out.data() + frameStart, out.size() - frameStart);
    out.push_back(crc8);

    const uint32_t bytesPerSample = bps / 8;
    for (uint16_t ch = 0; ch < channels; ++ch) {
        out.push_back(0x02); // subframe type = VERBATIM (000001 << 1), no wasted bits
        for (uint16_t i = 0; i < blockSize; ++i) {
            const uint32_t u = static_cast<uint32_t>(interleavedStereo[i * channels + ch]);
            for (int b = static_cast<int>(bytesPerSample) - 1; b >= 0; --b) {
                out.push_back(static_cast<uint8_t>((u >> (b * 8)) & 0xFF));
            }
        }
    }
    const uint16_t crc16 = crc16Flac(out.data() + frameStart, out.size() - frameStart);
    pushBE16(out, crc16);

    const auto path = pidTempPath(filename).string();
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    ofs.close();
    return path;
}

void testRegistryAndCustomBackend() {
    using namespace quantap::file;
    AudioDecoderRegistry::resetToDefaults();
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/track.flac"));
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/TRACK.FLAC"));
    QUANTAP_NATIVE_EXPECT(!AudioDecoderRegistry::supportsPath("/music/track.mp3"));

    AudioDecoderBackend fake{};
    fake.name = "fake_wav";
    fake.supportsExtension = [](const char* ext) { return ext != nullptr && std::strcmp(ext, "wav") == 0; };
    fake.open = [](const char*, bool, bool) -> std::unique_ptr<AudioDecoder> { return nullptr; };
    AudioDecoderRegistry::registerBackend(fake);
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/test.WAV"));
    AudioDecoderRegistry::resetToDefaults();
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/test.WAV"));
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/test.AIFF"));
    QUANTAP_NATIVE_EXPECT(!AudioDecoderRegistry::supportsPath("/music/test.ogg"));
}

void testFlacBitDepthsAndMetadata() {
    using namespace quantap::file;

    // 16-bit @ 44.1 kHz
    const std::vector<int32_t> s16 = {0, 1, -1, 32767, -32768, 12345, -23456, 42};
    const auto p16 = writeVerbatimFlac(
        "quantap_test_16.flac",
        44100,
        16,
        s16,
        {"TITLE=Test Song", "ARTIST=Test Artist", "ALBUM=Test Album", "TRACKNUMBER=3/10", "DATE=2026"});
    auto d16 = AudioDecoderRegistry::openFile(p16.c_str());
    QUANTAP_NATIVE_EXPECT(d16 != nullptr);
    if (d16) {
        QUANTAP_NATIVE_EXPECT_EQ(d16->info().sampleRate, 44100u);
        QUANTAP_NATIVE_EXPECT_EQ(d16->info().bitsPerSample, 16u);
        QUANTAP_NATIVE_EXPECT_EQ(d16->info().channels, 2u);
        QUANTAP_NATIVE_EXPECT_EQ(d16->info().totalFrames, 4u);
        QUANTAP_NATIVE_EXPECT(d16->metadata().title == "Test Song");
        QUANTAP_NATIVE_EXPECT(d16->metadata().artist == "Test Artist");
        QUANTAP_NATIVE_EXPECT(d16->metadata().album == "Test Album");
        QUANTAP_NATIVE_EXPECT_EQ(d16->metadata().trackNumber, 3u);
        QUANTAP_NATIVE_EXPECT_EQ(d16->metadata().trackTotal, 10u);
        std::vector<int32_t> out(8, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d16->readFramesS32(out.data(), 4), 4u);
        for (size_t i = 0; i < s16.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], static_cast<int32_t>(static_cast<uint32_t>(s16[i]) << 16));
        }
        QUANTAP_NATIVE_EXPECT(d16->seekToFrame(2));
        QUANTAP_NATIVE_EXPECT_EQ(d16->currentFrame(), 2u);
        std::vector<int32_t> tail(4, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d16->readFramesS32(tail.data(), 2), 2u);
        QUANTAP_NATIVE_EXPECT_EQ(tail[0], static_cast<int32_t>(static_cast<uint32_t>(s16[4]) << 16));
    }

    // 24-bit @ 384 kHz (verifies >192 kHz high-rate support)
    const std::vector<int32_t> s24 = {0, 0x7FFFFF, -0x800000, 0x123456};
    const auto p24 = writeVerbatimFlac("quantap_test_24_384k.flac", 384000, 24, s24);
    auto d24 = AudioDecoderRegistry::openFile(p24.c_str());
    QUANTAP_NATIVE_EXPECT(d24 != nullptr);
    if (d24) {
        QUANTAP_NATIVE_EXPECT_EQ(d24->info().sampleRate, 384000u);
        QUANTAP_NATIVE_EXPECT_EQ(d24->info().bitsPerSample, 24u);
        std::vector<int32_t> out(4, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d24->readFramesS32(out.data(), 2), 2u);
        for (size_t i = 0; i < s24.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], static_cast<int32_t>(static_cast<uint32_t>(s24[i]) << 8));
        }
    }

    // 32-bit @ 96 kHz
    const std::vector<int32_t> s32 = {0, 0x7FFFFFFF, static_cast<int32_t>(0x80000000u), 0x13579BDF};
    const auto p32 = writeVerbatimFlac("quantap_test_32.flac", 96000, 32, s32);
    auto d32 = AudioDecoderRegistry::openFile(p32.c_str());
    QUANTAP_NATIVE_EXPECT(d32 != nullptr);
    if (d32) {
        QUANTAP_NATIVE_EXPECT_EQ(d32->info().sampleRate, 96000u);
        QUANTAP_NATIVE_EXPECT_EQ(d32->info().bitsPerSample, 32u);
        std::vector<int32_t> out(4, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d32->readFramesS32(out.data(), 2), 2u);
        for (size_t i = 0; i < s32.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], s32[i]);
        }
    }

    std::remove(p16.c_str());
    std::remove(p24.c_str());
    std::remove(p32.c_str());
}

void testGaplessSameFormatAndFormatSwitch() {
    using namespace quantap::file;

    const std::vector<int32_t> a = {10, 20, 30, 40};
    const std::vector<int32_t> b = {50, 60, 70, 80};
    const std::vector<int32_t> c = {100, 200, 300, 400};
    const auto pa = writeVerbatimFlac("quantap_gap_a.flac", 44100, 16, a);
    const auto pb = writeVerbatimFlac("quantap_gap_b.flac", 44100, 16, b);
    const auto pc = writeVerbatimFlac("quantap_gap_c.flac", 96000, 24, c);

    GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(pa.c_str()));
    QUANTAP_NATIVE_EXPECT(stream.setNext(pb.c_str()));
    std::vector<int32_t> combined(8, 0);
    const auto r1 = stream.readFramesS32(combined.data(), 4);
    QUANTAP_NATIVE_EXPECT_EQ(r1.framesRead, 4u);
    QUANTAP_NATIVE_EXPECT(r1.gaplessTransition);
    QUANTAP_NATIVE_EXPECT(!r1.formatSwitchPending);
    QUANTAP_NATIVE_EXPECT(!r1.reachedEOF);
    QUANTAP_NATIVE_EXPECT_EQ(combined[0], 10 << 16);
    QUANTAP_NATIVE_EXPECT_EQ(combined[4], 50 << 16);

    QUANTAP_NATIVE_EXPECT(stream.setNext(pc.c_str()));
    std::vector<int32_t> tail(8, 0);
    const auto r2 = stream.readFramesS32(tail.data(), 4);
    QUANTAP_NATIVE_EXPECT_EQ(r2.framesRead, 0u);
    QUANTAP_NATIVE_EXPECT(r2.formatSwitchPending);
    QUANTAP_NATIVE_EXPECT(stream.advanceAfterFormatSwitch());
    QUANTAP_NATIVE_EXPECT_EQ(stream.currentInfo()->sampleRate, 96000u);
    QUANTAP_NATIVE_EXPECT_EQ(stream.currentInfo()->bitsPerSample, 24u);

    std::remove(pa.c_str());
    std::remove(pb.c_str());
    std::remove(pc.c_str());
}

void testFailedSetNextClearsPreviousNext() {
    using namespace quantap::file;

    const std::vector<int32_t> a = {10, 20, 30, 40};
    const std::vector<int32_t> b = {50, 60, 70, 80};
    const auto pa = writeVerbatimFlac("quantap_gap_fail_a.flac", 44100, 16, a);
    const auto pb = writeVerbatimFlac("quantap_gap_fail_b.flac", 44100, 16, b);
    const auto missing = (std::filesystem::temp_directory_path() / "quantap_gap_missing.flac").string();
    std::remove(missing.c_str());

    GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(pa.c_str()));
    QUANTAP_NATIVE_EXPECT(stream.setNext(pb.c_str()));
    QUANTAP_NATIVE_EXPECT(stream.hasNext());
    QUANTAP_NATIVE_EXPECT(!stream.setNext(missing.c_str()));
    QUANTAP_NATIVE_EXPECT(!stream.hasNext());

    std::remove(pa.c_str());
    std::remove(pb.c_str());
}

void writeIEEE80(std::vector<uint8_t>& out, uint32_t rate) {
    uint32_t exp = 16383 + 31;
    uint32_t mant = rate;
    while ((mant & 0x80000000u) == 0 && mant != 0) {
        mant <<= 1;
        --exp;
    }
    out.push_back(static_cast<uint8_t>((exp >> 8) & 0x7Fu));
    out.push_back(static_cast<uint8_t>(exp & 0xFFu));
    out.push_back(static_cast<uint8_t>((mant >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((mant >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((mant >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(mant & 0xFFu));
    out.insert(out.end(), 4, 0);
}

std::string writeTestWAV(
    const char* name,
    uint32_t sampleRate,
    uint16_t bitsPerSample,
    const std::vector<int32_t>& stereoSamples,
    const char* title = nullptr) {
    const uint16_t ch = 2;
    const uint16_t bps = static_cast<uint16_t>(bitsPerSample / 8);
    const uint16_t blockAlign = static_cast<uint16_t>(ch * bps);
    const uint32_t byteRate = sampleRate * blockAlign;
    std::vector<uint8_t> data;
    for (int32_t s : stereoSamples) {
        if (bitsPerSample == 16) {
            data.push_back(static_cast<uint8_t>(s & 0xFF));
            data.push_back(static_cast<uint8_t>((s >> 8) & 0xFF));
        } else if (bitsPerSample == 24) {
            data.push_back(static_cast<uint8_t>(s & 0xFF));
            data.push_back(static_cast<uint8_t>((s >> 8) & 0xFF));
            data.push_back(static_cast<uint8_t>((s >> 16) & 0xFF));
        } else {
            pushLE32(data, static_cast<uint32_t>(s));
        }
    }

    std::vector<uint8_t> infoChunk;
    if (title != nullptr) {
        const size_t tlen = std::strlen(title) + 1;
        infoChunk.insert(infoChunk.end(), {'I', 'N', 'F', 'O', 'I', 'N', 'A', 'M'});
        pushLE32(infoChunk, static_cast<uint32_t>(tlen));
        infoChunk.insert(infoChunk.end(), title, title + tlen);
        if ((tlen & 1u) != 0) {
            infoChunk.push_back(0);
        }
    }

    std::vector<uint8_t> wav;
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    const uint32_t riffSize = static_cast<uint32_t>(4 + 24 + 8 + data.size() + (infoChunk.empty() ? 0 : 8 + infoChunk.size()));
    pushLE32(wav, riffSize);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    pushLE32(wav, 16);
    wav.push_back(1);
    wav.push_back(0);
    wav.push_back(static_cast<uint8_t>(ch));
    wav.push_back(0);
    pushLE32(wav, sampleRate);
    pushLE32(wav, byteRate);
    wav.push_back(static_cast<uint8_t>(blockAlign & 0xFF));
    wav.push_back(static_cast<uint8_t>((blockAlign >> 8) & 0xFF));
    wav.push_back(static_cast<uint8_t>(bitsPerSample & 0xFF));
    wav.push_back(static_cast<uint8_t>((bitsPerSample >> 8) & 0xFF));
    if (!infoChunk.empty()) {
        wav.insert(wav.end(), {'L', 'I', 'S', 'T'});
        pushLE32(wav, static_cast<uint32_t>(infoChunk.size()));
        wav.insert(wav.end(), infoChunk.begin(), infoChunk.end());
    }
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    pushLE32(wav, static_cast<uint32_t>(data.size()));
    wav.insert(wav.end(), data.begin(), data.end());

    const auto path = pidTempPath(name).string();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
    return path;
}

std::string writeTestAiff(const char* name, uint32_t sampleRate, uint16_t bitsPerSample, const std::vector<int32_t>& stereoSamples) {
    const uint16_t ch = 2;
    const uint32_t frames = static_cast<uint32_t>(stereoSamples.size() / ch);
    auto pushBE32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    };

    std::vector<uint8_t> ssndData;
    for (int32_t s : stereoSamples) {
        if (bitsPerSample == 24) {
            pushBE24(ssndData, static_cast<uint32_t>(s));
        } else if (bitsPerSample == 16) {
            ssndData.push_back(static_cast<uint8_t>((s >> 8) & 0xFF));
            ssndData.push_back(static_cast<uint8_t>(s & 0xFF));
        } else {
            pushBE32(ssndData, static_cast<uint32_t>(s));
        }
    }

    std::vector<uint8_t> aiff;
    aiff.insert(aiff.end(), {'F', 'O', 'R', 'M'});
    const uint32_t formSize = static_cast<uint32_t>(4 + 26 + 16 + ssndData.size());
    pushBE32(aiff, formSize);
    aiff.insert(aiff.end(), {'A', 'I', 'F', 'F', 'C', 'O', 'M', 'M'});
    pushBE32(aiff, 18);
    aiff.push_back(0);
    aiff.push_back(static_cast<uint8_t>(ch));
    pushBE32(aiff, frames);
    aiff.push_back(0);
    aiff.push_back(static_cast<uint8_t>(bitsPerSample));
    writeIEEE80(aiff, sampleRate);
    aiff.insert(aiff.end(), {'S', 'S', 'N', 'D'});
    pushBE32(aiff, static_cast<uint32_t>(8 + ssndData.size()));
    pushBE32(aiff, 0);
    pushBE32(aiff, 0);
    aiff.insert(aiff.end(), ssndData.begin(), ssndData.end());

    const auto path = pidTempPath(name).string();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(aiff.data()), static_cast<std::streamsize>(aiff.size()));
    return path;
}

void testWAVAIFFAndCrossCodecGapless() {
    using namespace quantap::file;
    const std::vector<int32_t> s16 = {100, -100, 200, -200};
    const std::vector<int32_t> s24 = {0x112233, -0x112233, 0x223344, -0x223344};
    const std::vector<int32_t> s32 = {0x10203040, -0x10203040, 0x20304050, -0x20304050};

    const auto w16 = writeTestWAV("quantap_t16.wav", 44100, 16, s16, "HelloWAV");
    const auto w32 = writeTestWAV("quantap_t32_768k.wav", 768000, 32, s32);
    const auto a24 = writeTestAiff("quantap_t24_96k.aiff", 96000, 24, s24);
    const auto f16 = writeVerbatimFlac("quantap_cross_a.flac", 44100, 16, s16);

    AudioFileInfo info{};
    AudioFileMetadata meta{};
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::probeFile(w16.c_str(), &info, &meta));
    QUANTAP_NATIVE_EXPECT_EQ(info.sampleRate, 44100u);
    QUANTAP_NATIVE_EXPECT_EQ(info.bitsPerSample, 16u);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(info.codec, "WAV"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(meta.title.c_str(), "HelloWAV"), 0);

    auto d32 = AudioDecoderRegistry::openFile(w32.c_str(), false);
    QUANTAP_NATIVE_EXPECT(d32 != nullptr);
    std::vector<int32_t> out(4, 0);
    if (d32 != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(d32->info().sampleRate, 768000u);
        QUANTAP_NATIVE_EXPECT_EQ(d32->info().bitsPerSample, 32u);
        QUANTAP_NATIVE_EXPECT_EQ(d32->readFramesS32(out.data(), 2), 2u);
        QUANTAP_NATIVE_EXPECT_EQ(out[0], 0x10203040);
        QUANTAP_NATIVE_EXPECT(d32->seekToFrame(1));
        QUANTAP_NATIVE_EXPECT_EQ(d32->readFramesS32(out.data(), 1), 1u);
        QUANTAP_NATIVE_EXPECT_EQ(out[0], 0x20304050);
    }

    auto da = AudioDecoderRegistry::openFile(a24.c_str(), false);
    QUANTAP_NATIVE_EXPECT(da != nullptr);
    if (da != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(da->info().sampleRate, 96000u);
        QUANTAP_NATIVE_EXPECT_EQ(da->info().bitsPerSample, 24u);
        QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(da->info().codec, "AIFF"), 0);
        QUANTAP_NATIVE_EXPECT_EQ(da->readFramesS32(out.data(), 2), 2u);
        QUANTAP_NATIVE_EXPECT_EQ(out[0], 0x112233 << 8);
    }

    // Cross-codec gapless: FLAC -> WAV with identical 44.1 kHz / 16-bit / stereo format.
    GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(f16.c_str()));
    QUANTAP_NATIVE_EXPECT(stream.setNext(w16.c_str()));
    std::vector<int32_t> combined(8, 0);
    const auto r = stream.readFramesS32(combined.data(), 4);
    QUANTAP_NATIVE_EXPECT_EQ(r.framesRead, 4u);
    QUANTAP_NATIVE_EXPECT(r.gaplessTransition);
    QUANTAP_NATIVE_EXPECT(!r.formatSwitchPending);
    QUANTAP_NATIVE_EXPECT_EQ(combined[0], 100 << 16);
    QUANTAP_NATIVE_EXPECT_EQ(combined[4], 100 << 16);

    std::remove(w16.c_str());
    std::remove(w32.c_str());
    std::remove(a24.c_str());
    std::remove(f16.c_str());
}

void testHardenedDecodersRF64AndID3v2() {
    using namespace quantap::file;

    // 1. Malformed WAV with 0xFFFFFFFF chunk size must fail cleanly without hanging or OOM.
    const auto badWAV = pidTempPath("quantap_bad_overflow.wav").string();
    {
        std::vector<uint8_t> raw = {'R', 'I', 'F', 'F', 0x24, 0, 0, 0, 'W', 'A', 'V', 'E',
                                    'J', 'U', 'N', 'K', 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
        std::ofstream ofs(badWAV, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(badWAV.c_str(), true, true) == nullptr);
    std::remove(badWAV.c_str());

    // 2. Malformed AIFF with out-of-range IEEE-80 rate & huge COMM.totalFrames must not UB or over-report.
    const auto badAiff = pidTempPath("quantap_bad_rate.aiff").string();
    {
        std::vector<uint8_t> raw = {'F', 'O', 'R', 'M', 0, 0, 0, 42, 'A', 'I', 'F', 'F',
                                    'C', 'O', 'M', 'M', 0, 0, 0, 18,
                                    0, 2, 0x7F, 0xFF, 0xFF, 0xFF, 0, 16,
                                    0x7F, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                    'S', 'S', 'N', 'D', 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0};
        std::ofstream ofs(badAiff, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(badAiff.c_str(), true, true) == nullptr);
    std::remove(badAiff.c_str());

    // 3. Valid RF64 WAV with ds64 + ID3v2 TIT2 & APIC cover art; verify loadCover=false skips coverBytes.
    const auto rf64Path = pidTempPath("quantap_rf64_id3.wav").string();
    {
        std::vector<uint8_t> raw;
        auto pushStr = [&](const char* s) { raw.insert(raw.end(), s, s + 4); };
        auto pushLE16 = [&](uint16_t v) { raw.push_back(v & 0xFF); raw.push_back((v >> 8) & 0xFF); };
        auto pushLE32 = [&](uint32_t v) {
            raw.push_back(v & 0xFF);
            raw.push_back((v >> 8) & 0xFF);
            raw.push_back((v >> 16) & 0xFF);
            raw.push_back((v >> 24) & 0xFF);
        };
        auto pushLE64 = [&](uint64_t v) { pushLE32(static_cast<uint32_t>(v)); pushLE32(static_cast<uint32_t>(v >> 32)); };

        // Build minimal ID3v2.3 tag with TIT2 ("RF64 Song") and APIC (4-byte PNG cover).
        std::vector<uint8_t> id3Body;
        auto appendFrame = [&](const char* id, const std::vector<uint8_t>& body) {
            id3Body.insert(id3Body.end(), id, id + 4);
            const uint32_t sz = static_cast<uint32_t>(body.size());
            id3Body.push_back((sz >> 24) & 0xFF);
            id3Body.push_back((sz >> 16) & 0xFF);
            id3Body.push_back((sz >> 8) & 0xFF);
            id3Body.push_back(sz & 0xFF);
            id3Body.push_back(0);
            id3Body.push_back(0);
            id3Body.insert(id3Body.end(), body.begin(), body.end());
        };
        std::vector<uint8_t> tit2 = {3, 'R', 'F', '6', '4', ' ', 'S', 'o', 'n', 'g'};
        appendFrame("TIT2", tit2);
        std::vector<uint8_t> apic = {0, 'i', 'm', 'a', 'g', 'e', '/', 'p', 'n', 'g', 0, 3, 0, 0x89, 0x50, 0x4E, 0x47};
        appendFrame("APIC", apic);

        std::vector<uint8_t> id3Tag = {'I', 'D', '3', 3, 0, 0};
        const uint32_t tsz = static_cast<uint32_t>(id3Body.size());
        id3Tag.push_back((tsz >> 21) & 0x7F);
        id3Tag.push_back((tsz >> 14) & 0x7F);
        id3Tag.push_back((tsz >> 7) & 0x7F);
        id3Tag.push_back(tsz & 0x7F);
        id3Tag.insert(id3Tag.end(), id3Body.begin(), id3Body.end());

        pushStr("RF64");
        pushLE32(0xFFFFFFFFu);
        pushStr("WAVE");
        pushStr("ds64");
        pushLE32(28);
        pushLE64(0);
        pushLE64(16); // 4 frames * 4 bytes (16-bit stereo)
        pushLE64(4);
        pushLE32(0);
        pushStr("fmt ");
        pushLE32(16);
        pushLE16(1);
        pushLE16(2);
        pushLE32(48000);
        pushLE32(48000 * 4);
        pushLE16(4);
        pushLE16(16);
        pushStr("data");
        pushLE32(0xFFFFFFFFu);
        for (int i = 0; i < 8; ++i) pushLE16(static_cast<uint16_t>(1000 + i));
        pushStr("id3 ");
        pushLE32(static_cast<uint32_t>(id3Tag.size()));
        raw.insert(raw.end(), id3Tag.begin(), id3Tag.end());
        if ((id3Tag.size() & 1u) != 0) raw.push_back(0);

        std::ofstream ofs(rf64Path, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }

    auto decNoCover = AudioDecoderRegistry::openFile(rf64Path.c_str(), true, false);
    QUANTAP_NATIVE_EXPECT(decNoCover != nullptr);
    if (decNoCover) {
        QUANTAP_NATIVE_EXPECT_EQ(decNoCover->info().sampleRate, 48000u);
        QUANTAP_NATIVE_EXPECT_EQ(decNoCover->info().totalFrames, 4u);
        QUANTAP_NATIVE_EXPECT(decNoCover->metadata().title == "RF64 Song");
        QUANTAP_NATIVE_EXPECT_EQ(decNoCover->metadata().coverBytes.size(), 0u);
    }

    auto decWithCover = AudioDecoderRegistry::openFile(rf64Path.c_str(), true, true);
    QUANTAP_NATIVE_EXPECT(decWithCover != nullptr);
    if (decWithCover) {
        QUANTAP_NATIVE_EXPECT_EQ(decWithCover->metadata().coverBytes.size(), 4u);
        QUANTAP_NATIVE_EXPECT(decWithCover->metadata().coverMime == "image/png");
    }
    std::remove(rf64Path.c_str());

    // Malformed RF64 with ds64DataSize = UINT64_MAX must not wrap uint64_t padding or loop.
    const auto badRf64 = pidTempPath("quantap_bad_rf64_max.wav").string();
    {
        std::vector<uint8_t> raw;
        auto pushStr = [&](const char* s) { raw.insert(raw.end(), s, s + 4); };
        auto pushLE16 = [&](uint16_t v) {
            raw.push_back(static_cast<uint8_t>(v & 0xFFu));
            raw.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        };
        auto pushLE32 = [&](uint32_t v) {
            for (int i = 0; i < 4; ++i) raw.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        };
        auto pushLE64 = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) raw.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        };
        pushStr("RF64");
        pushLE32(0xFFFFFFFFu);
        pushStr("WAVE");
        pushStr("ds64");
        pushLE32(28);
        pushLE64(0);
        pushLE64(UINT64_MAX);
        pushLE64(0);
        pushLE32(0);
        pushStr("fmt ");
        pushLE32(16);
        pushLE16(1);
        pushLE16(2);
        pushLE32(48000);
        pushLE32(48000 * 4);
        pushLE16(4);
        pushLE16(16);
        pushStr("data");
        pushLE32(0xFFFFFFFFu);
        // Payload containing a self-referential "data\xFF\xFF\xFF\xFF" header would loop if padded wrapped to 0.
        pushStr("data");
        pushLE32(0xFFFFFFFFu);
        std::ofstream ofs(badRf64, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }
    auto decMax = AudioDecoderRegistry::openFile(badRf64.c_str(), true, false);
    QUANTAP_NATIVE_EXPECT(decMax != nullptr);
    if (decMax) {
        QUANTAP_NATIVE_EXPECT_EQ(decMax->info().totalFrames, 2u);
    }
    std::remove(badRf64.c_str());
}

bool writeM4ATestFile(
    const std::string& path,
    AudioFormatID formatID,
    UInt32 formatFlags,
    double sampleRate,
    const std::vector<int32_t>& interleavedS32) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(path.c_str()),
        static_cast<CFIndex>(path.size()),
        false);
    if (url == nullptr) {
        return false;
    }
    AudioStreamBasicDescription outDesc{};
    outDesc.mSampleRate = sampleRate;
    outDesc.mFormatID = formatID;
    outDesc.mFormatFlags = formatFlags;
    outDesc.mChannelsPerFrame = 2;

    ExtAudioFileRef ext = nullptr;
    OSStatus st = ExtAudioFileCreateWithURL(url, kAudioFileM4AType, &outDesc, nullptr, kAudioFileFlags_EraseFile, &ext);
    CFRelease(url);
    if (st != noErr || ext == nullptr) {
        return false;
    }

    AudioStreamBasicDescription clientDesc{};
    clientDesc.mSampleRate = sampleRate;
    clientDesc.mFormatID = kAudioFormatLinearPCM;
    clientDesc.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    clientDesc.mBitsPerChannel = 32;
    clientDesc.mChannelsPerFrame = 2;
    clientDesc.mFramesPerPacket = 1;
    clientDesc.mBytesPerFrame = 8;
    clientDesc.mBytesPerPacket = 8;
    if (ExtAudioFileSetProperty(ext, kExtAudioFileProperty_ClientDataFormat, sizeof(clientDesc), &clientDesc) != noErr) {
        ExtAudioFileDispose(ext);
        return false;
    }

    const UInt32 frames = static_cast<UInt32>(interleavedS32.size() / 2);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(interleavedS32.size() * sizeof(int32_t));
    abl.mBuffers[0].mData = const_cast<int32_t*>(interleavedS32.data());
    st = ExtAudioFileWrite(ext, frames, &abl);
    ExtAudioFileDispose(ext);
    return st == noErr;
}

void testALACDecoderBitExactAndAACRejection() {
    using quantap::file::AudioDecoderRegistry;

    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/track.m4a"));
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::supportsPath("/music/TRACK.M4A"));

    const auto alac16Path = pidTempPath("quantap_test_alac16.m4a").string();
    const auto alac24Path = pidTempPath("quantap_test_alac24.m4a").string();
    const auto aacPath = pidTempPath("quantap_test_lossy_aac.m4a").string();
    const auto badPath = pidTempPath("quantap_test_bad.m4a").string();

    constexpr size_t kFrames = 2048;
    std::vector<int32_t> pcm16(kFrames * 2);
    std::vector<int32_t> pcm24(kFrames * 2);
    for (size_t i = 0; i < kFrames; ++i) {
        const int16_t l16 = static_cast<int16_t>((static_cast<int>(i) * 37) - 16000);
        const int16_t r16 = static_cast<int16_t>(16000 - (static_cast<int>(i) * 29));
        pcm16[i * 2] = static_cast<int32_t>(l16) << 16;
        pcm16[i * 2 + 1] = static_cast<int32_t>(r16) << 16;

        const int32_t l24 = (static_cast<int32_t>(i) * 4093) - 4000000;
        const int32_t r24 = 4000000 - (static_cast<int32_t>(i) * 3571);
        pcm24[i * 2] = l24 << 8;
        pcm24[i * 2 + 1] = r24 << 8;
    }

    QUANTAP_NATIVE_EXPECT(writeM4ATestFile(alac16Path, kAudioFormatAppleLossless, kAppleLosslessFormatFlag_16BitSourceData, 44100.0, pcm16));
    auto dec16 = AudioDecoderRegistry::openFile(alac16Path.c_str(), true, false);
    QUANTAP_NATIVE_EXPECT(dec16 != nullptr);
    if (dec16) {
        QUANTAP_NATIVE_EXPECT_EQ(dec16->info().sampleRate, 44100u);
        QUANTAP_NATIVE_EXPECT_EQ(dec16->info().bitsPerSample, 16u);
        QUANTAP_NATIVE_EXPECT_EQ(dec16->info().channels, 2u);
        QUANTAP_NATIVE_EXPECT_EQ(dec16->info().totalFrames, static_cast<uint64_t>(kFrames));
        QUANTAP_NATIVE_EXPECT(std::string(dec16->info().codec) == "ALAC");

        std::vector<int32_t> out(kFrames * 2, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec16->readFramesS32(out.data(), kFrames), static_cast<uint64_t>(kFrames));
        for (size_t i = 0; i < out.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], pcm16[i]);
        }

        QUANTAP_NATIVE_EXPECT(dec16->seekToFrame(512));
        QUANTAP_NATIVE_EXPECT_EQ(dec16->currentFrame(), 512u);
        std::vector<int32_t> tail(256 * 2, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec16->readFramesS32(tail.data(), 256), 256u);
        for (size_t i = 0; i < tail.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(tail[i], pcm16[512 * 2 + i]);
        }
    }

    QUANTAP_NATIVE_EXPECT(writeM4ATestFile(alac24Path, kAudioFormatAppleLossless, kAppleLosslessFormatFlag_24BitSourceData, 96000.0, pcm24));
    auto dec24 = AudioDecoderRegistry::openFile(alac24Path.c_str(), true, false);
    QUANTAP_NATIVE_EXPECT(dec24 != nullptr);
    if (dec24) {
        QUANTAP_NATIVE_EXPECT_EQ(dec24->info().sampleRate, 96000u);
        QUANTAP_NATIVE_EXPECT_EQ(dec24->info().bitsPerSample, 24u);
        QUANTAP_NATIVE_EXPECT_EQ(dec24->info().channels, 2u);
        QUANTAP_NATIVE_EXPECT_EQ(dec24->info().totalFrames, static_cast<uint64_t>(kFrames));
        std::vector<int32_t> out(kFrames * 2, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec24->readFramesS32(out.data(), kFrames), static_cast<uint64_t>(kFrames));
        for (size_t i = 0; i < out.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], pcm24[i]);
        }
    }

    QUANTAP_NATIVE_EXPECT(writeM4ATestFile(aacPath, kAudioFormatMPEG4AAC, 0, 44100.0, pcm16));
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(aacPath.c_str(), true, false) == nullptr);

    {
        std::ofstream ofs(badPath, std::ios::binary | std::ios::trunc);
        ofs.write("not_an_m4a", 10);
    }
    QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(badPath.c_str(), true, false) == nullptr);

    std::remove(alac16Path.c_str());
    std::remove(alac24Path.c_str());
    std::remove(aacPath.c_str());
    std::remove(badPath.c_str());
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(FileDecoderGaplessTests) {
    testRegistryAndCustomBackend();
    testFlacBitDepthsAndMetadata();
    testGaplessSameFormatAndFormatSwitch();
    testFailedSetNextClearsPreviousNext();
    testWAVAIFFAndCrossCodecGapless();
    testHardenedDecodersRF64AndID3v2();
    testALACDecoderBitExactAndAACRejection();
}
