#include "NativeTestAssert.hpp"

#include "File/AudioDecoder.hpp"
#include "File/DSDDecimator.hpp"
#include "File/FilePlaybackFeeder.hpp"
#include "File/GaplessFileStream.hpp"
#include "Control.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "LockFreePCMRingBuffer.hpp"
#include "TapPathTestSupport.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

void appendLE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendLE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 3; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendBE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendFourCC(std::vector<uint8_t>& out, const char* id) {
    out.insert(out.end(), id, id + 4);
}

void appendLE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

std::vector<uint8_t> makeWAV24Stereo(uint32_t sampleRate, uint32_t frames) {
    const uint32_t dataBytes = frames * 2u * 3u;
    std::vector<uint8_t> out;
    appendFourCC(out, "RIFF");
    appendLE32(out, 36u + dataBytes);
    appendFourCC(out, "WAVE");
    appendFourCC(out, "fmt ");
    appendLE32(out, 16u);
    appendLE16(out, 1u);
    appendLE16(out, 2u);
    appendLE32(out, sampleRate);
    appendLE32(out, sampleRate * 6u);
    appendLE16(out, 6u);
    appendLE16(out, 24u);
    appendFourCC(out, "data");
    appendLE32(out, dataBytes);
    out.resize(out.size() + dataBytes, 0u);
    return out;
}

std::string writeTempBytes(const std::vector<uint8_t>& bytes, const char* ext) {
    char tmpl[128]{};
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/quantap_dsd_XXXXXX");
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

std::vector<uint8_t> makeID3v2Title(const char* title) {
    std::vector<uint8_t> frame;
    const size_t tLen = std::strlen(title);
    appendFourCC(frame, "TIT2");
    appendBE32(frame, static_cast<uint32_t>(1 + tLen));
    frame.push_back(0);
    frame.push_back(0);
    frame.push_back(3);
    frame.insert(frame.end(), title, title + tLen);

    std::vector<uint8_t> tag = {'I', 'D', '3'};
    tag.push_back(3);
    tag.push_back(0);
    tag.push_back(0);
    const uint32_t sz = static_cast<uint32_t>(frame.size());
    tag.push_back(static_cast<uint8_t>((sz >> 21) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>((sz >> 14) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>((sz >> 7) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>(sz & 0x7Fu));
    tag.insert(tag.end(), frame.begin(), frame.end());
    return tag;
}

std::vector<uint8_t> makeDSF(
    uint32_t dsdRate,
    uint32_t blockSize,
    const std::vector<uint8_t>& leftBytes,
    const std::vector<uint8_t>& rightBytes,
    bool withID3,
    uint32_t bitsPerSample = 1,
    uint64_t sampleCountOverride = 0) {
    const size_t paddedLen = std::max(leftBytes.size(), rightBytes.size());
    const uint32_t numBlocks = static_cast<uint32_t>(std::max<size_t>(1, (paddedLen + blockSize - 1u) / blockSize));
    const uint64_t bytesPerCh = static_cast<uint64_t>(numBlocks) * blockSize;
    const uint64_t dataPayload = bytesPerCh * 2u;
    const uint64_t metaOffset = withID3 ? (92u + dataPayload) : 0u;
    std::vector<uint8_t> id3 = withID3 ? makeID3v2Title("DSD Nocturne") : std::vector<uint8_t>{};
    const uint64_t totalFileSize = 92u + dataPayload + id3.size();
    const uint64_t sampleCount = sampleCountOverride > 0 ? sampleCountOverride : (bytesPerCh * 8u);

    std::vector<uint8_t> out;
    appendFourCC(out, "DSD ");
    appendLE64(out, 28);
    appendLE64(out, totalFileSize);
    appendLE64(out, metaOffset);

    appendFourCC(out, "fmt ");
    appendLE64(out, 52);
    appendLE32(out, 1);
    appendLE32(out, 0);
    appendLE32(out, 2);
    appendLE32(out, 2);
    appendLE32(out, dsdRate);
    appendLE32(out, bitsPerSample);
    appendLE64(out, sampleCount);
    appendLE32(out, blockSize);
    appendLE32(out, 0);

    appendFourCC(out, "data");
    appendLE64(out, 12 + dataPayload);

    for (uint32_t blk = 0; blk < numBlocks; ++blk) {
        const size_t base = static_cast<size_t>(blk) * blockSize;
        for (uint32_t i = 0; i < blockSize; ++i) {
            const size_t idx = base + i;
            out.push_back(idx < leftBytes.size() ? leftBytes[idx] : quantap::file::kDSDSilenceByte);
        }
        for (uint32_t i = 0; i < blockSize; ++i) {
            const size_t idx = base + i;
            out.push_back(idx < rightBytes.size() ? rightBytes[idx] : quantap::file::kDSDSilenceByte);
        }
    }
    out.insert(out.end(), id3.begin(), id3.end());
    return out;
}

std::vector<uint8_t> makeDFF(uint32_t dsdRate, const char* cmpr, uint32_t bytesPerCh, uint8_t fillByte) {
    std::vector<uint8_t> snd;
    appendFourCC(snd, "SND ");
    appendFourCC(snd, "FS  ");
    appendBE64(snd, 4);
    appendBE32(snd, dsdRate);
    appendFourCC(snd, "CHNL");
    appendBE64(snd, 2);
    appendBE16(snd, 2);
    appendFourCC(snd, "CMPR");
    appendBE64(snd, 4);
    appendFourCC(snd, cmpr);

    const uint64_t dataBytes = static_cast<uint64_t>(bytesPerCh) * 2u;
    std::vector<uint8_t> body;
    appendFourCC(body, "DSD ");
    appendFourCC(body, "PROP");
    appendBE64(body, snd.size());
    body.insert(body.end(), snd.begin(), snd.end());
    appendFourCC(body, "DSD ");
    appendBE64(body, dataBytes);
    body.insert(body.end(), static_cast<size_t>(dataBytes), fillByte);

    std::vector<uint8_t> out;
    appendFourCC(out, "FRM8");
    appendBE64(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

void testDoP11Packing() {
    const int32_t even = quantap::file::packDoP11Sample(0xAB, 0xCD, false);
    const int32_t odd = quantap::file::packDoP11Sample(0x12, 0x34, true);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(even), 0x05ABCD00u);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(odd), 0xFA123400u);
}

void testDSFSilenceAndMetadata() {
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::supportsPath("/music/test.dsf"));
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::supportsPath("/music/TEST.DFF"));

    const uint32_t kBlock = 4096;
    std::vector<uint8_t> silence(kBlock, quantap::file::kDSDSilenceByte);
    const auto dsf = makeDSF(2822400u, kBlock, silence, silence, true);
    const std::string path = writeTempBytes(dsf, ".dsf");

    quantap::file::AudioFileInfo info{};
    quantap::file::AudioFileMetadata meta{};
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(path.c_str(), &info, &meta, false));
    QUANTAP_NATIVE_EXPECT_EQ(info.sampleRate, 176400u);
    QUANTAP_NATIVE_EXPECT_EQ(info.bitsPerSample, 32u);
    QUANTAP_NATIVE_EXPECT_EQ(info.channels, 2u);
    QUANTAP_NATIVE_EXPECT(std::strcmp(info.codec, "DSD64") == 0);
    QUANTAP_NATIVE_EXPECT(meta.title == "DSD Nocturne");

    auto dec = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec) {
        std::vector<int32_t> pcm(64 * 2, 0);
        const uint64_t got = dec->readFramesS32(pcm.data(), 64);
        QUANTAP_NATIVE_EXPECT_EQ(got, 64u);
        for (int32_t s : pcm) {
            const double norm = std::abs(static_cast<double>(s >> 8) / 8388607.0);
            QUANTAP_NATIVE_EXPECT(norm < 0.05);
        }
        QUANTAP_NATIVE_EXPECT(dec->seekToFrame(10));
        QUANTAP_NATIVE_EXPECT_EQ(dec->currentFrame(), 10u);
    }
    std::remove(path.c_str());
}

void testDFFDecodeAndRejectDST() {
    const auto dff = makeDFF(2822400u, "DSD ", 2048, quantap::file::kDSDSilenceByte);
    const std::string path = writeTempBytes(dff, ".dff");
    auto dec = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec) {
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 176400u);
        QUANTAP_NATIVE_EXPECT(std::strcmp(dec->info().codec, "DSD64") == 0);
        int32_t pcm[32 * 2]{};
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(pcm, 32), 32u);
    }
    std::remove(path.c_str());

    const auto dst = makeDFF(2822400u, "DST ", 2048, 0x00);
    const std::string dstPath = writeTempBytes(dst, ".dff");
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::openFile(dstPath.c_str(), false, false) == nullptr);
    std::remove(dstPath.c_str());
}

void testDSDCorruptRejected() {
    std::vector<uint8_t> junk = {'D', 'S', 'D', ' ', 0, 0, 0, 0};
    const std::string path = writeTempBytes(junk, ".dsf");
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false) == nullptr);
    std::remove(path.c_str());
}

std::vector<uint8_t> generateSDM2Sine(uint32_t dsdRate, double freqHz, double amp, size_t numBytes, bool msbFirst) {
    constexpr double kPi = 3.14159265358979323846;
    std::vector<uint8_t> out(numBytes, 0);
    double int1 = 0.0;
    double int2 = 0.0;
    double prev = -1.0;
    size_t sampleIdx = 0;
    for (size_t b = 0; b < numBytes; ++b) {
        uint8_t byte = 0;
        for (uint32_t bit = 0; bit < 8u; ++bit) {
            const double t = static_cast<double>(sampleIdx++) / static_cast<double>(dsdRate);
            const double x = amp * std::sin(2.0 * kPi * freqHz * t);
            int1 += 0.5 * (x - prev);
            int2 += 0.5 * (int1 - prev);
            const bool one = int2 >= 0.0;
            prev = one ? 1.0 : -1.0;
            if (one) {
                byte |= static_cast<uint8_t>(1u << (msbFirst ? (7u - bit) : bit));
            }
        }
        out[b] = byte;
    }
    return out;
}

void verifySineReconstruction(const std::vector<int32_t>& pcm, uint32_t channels, uint32_t pcmRate, double freqHz, double expectedAmp) {
    constexpr double kPi = 3.14159265358979323846;
    const size_t totalFrames = pcm.size() / channels;
    const size_t start = 512;
    const size_t end = totalFrames > 64 ? totalFrames - 64 : totalFrames;
    QUANTAP_NATIVE_EXPECT(end > start + 256);
    const size_t n = end - start;

    double sum = 0.0;
    double sumCos = 0.0;
    double sumSin = 0.0;
    for (size_t i = start; i < end; ++i) {
        const double s = static_cast<double>(pcm[i * channels] >> 8) / 8388607.0;
        const double phase = 2.0 * kPi * freqHz * static_cast<double>(i) / static_cast<double>(pcmRate);
        sum += s;
        sumCos += s * std::cos(phase);
        sumSin += s * std::sin(phase);
    }
    const double dc = sum / static_cast<double>(n);
    const double a = (2.0 * sumCos) / static_cast<double>(n);
    const double b = (2.0 * sumSin) / static_cast<double>(n);
    const double measuredAmp = std::hypot(a, b);

    double sigPow = 0.0;
    double errPow = 0.0;
    for (size_t i = start; i < end; ++i) {
        const double s = static_cast<double>(pcm[i * channels] >> 8) / 8388607.0;
        const double phase = 2.0 * kPi * freqHz * static_cast<double>(i) / static_cast<double>(pcmRate);
        const double fit = a * std::cos(phase) + b * std::sin(phase);
        const double err = s - fit;
        sigPow += fit * fit;
        errPow += err * err;
    }
    const double snrDb = errPow > 0.0 ? 10.0 * std::log10(sigPow / errPow) : 120.0;

    QUANTAP_NATIVE_EXPECT(std::abs(dc) < 0.02);
    QUANTAP_NATIVE_EXPECT(std::abs(measuredAmp - expectedAmp) < 0.05);
    QUANTAP_NATIVE_EXPECT(snrDb > 40.0);
}

void testSDM2SineReconstructionAndMSBFirst() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kBlock = 4096u;
    constexpr size_t kNumBytes = 16384u;
    const auto lsbStream = generateSDM2Sine(kDSDRate, 1000.0, 0.5, kNumBytes, false);
    const auto msbStream = generateSDM2Sine(kDSDRate, 1000.0, 0.5, kNumBytes, true);

    const auto dsfLSB = makeDSF(kDSDRate, kBlock, lsbStream, lsbStream, false, 1u);
    const std::string lsbPath = writeTempBytes(dsfLSB, ".dsf");
    auto decLSB = quantap::file::AudioDecoderRegistry::openFile(lsbPath.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(decLSB != nullptr);
    std::vector<int32_t> pcmLSB;
    if (decLSB) {
        pcmLSB.resize(static_cast<size_t>(decLSB->info().totalFrames) * 2u, 0);
        const uint64_t got = decLSB->readFramesS32(pcmLSB.data(), decLSB->info().totalFrames);
        QUANTAP_NATIVE_EXPECT_EQ(got, decLSB->info().totalFrames);
        verifySineReconstruction(pcmLSB, 2u, decLSB->info().sampleRate, 1000.0, 0.5);
    }
    std::remove(lsbPath.c_str());

    const auto dsfMSB = makeDSF(kDSDRate, kBlock, msbStream, msbStream, false, 8u);
    const std::string msbPath = writeTempBytes(dsfMSB, ".dsf");
    auto decMSB = quantap::file::AudioDecoderRegistry::openFile(msbPath.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(decMSB != nullptr);
    if (decMSB) {
        std::vector<int32_t> pcmMSB(static_cast<size_t>(decMSB->info().totalFrames) * 2u, 0);
        const uint64_t got = decMSB->readFramesS32(pcmMSB.data(), decMSB->info().totalFrames);
        QUANTAP_NATIVE_EXPECT_EQ(got, decMSB->info().totalFrames);
        verifySineReconstruction(pcmMSB, 2u, decMSB->info().sampleRate, 1000.0, 0.5);
        QUANTAP_NATIVE_EXPECT(pcmMSB == pcmLSB);
    }
    std::remove(msbPath.c_str());
}

void testOverflowAndTruncationBounds() {
    auto dff = makeDFF(2822400u, "DSD ", 2048u, quantap::file::kDSDSilenceByte);
    const uint64_t huge = std::numeric_limits<uint64_t>::max();
    for (int i = 0; i < 8; ++i) {
        dff[4 + i] = static_cast<uint8_t>((huge >> ((7 - i) * 8)) & 0xFFu);
    }
    const std::string dffPath = writeTempBytes(dff, ".dff");
    auto dffDec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(dffDec != nullptr);
    if (dffDec) {
        QUANTAP_NATIVE_EXPECT_EQ(dffDec->info().totalFrames, 1024u);
        std::vector<int32_t> pcm(1024u * 2u, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dffDec->readFramesS32(pcm.data(), 1024u), 1024u);
    }
    std::remove(dffPath.c_str());

    const uint32_t kBlock = 1024u;
    std::vector<uint8_t> silence(kBlock, quantap::file::kDSDSilenceByte);
    const auto dsf = makeDSF(2822400u, kBlock, silence, silence, false, 1u, huge);
    const std::string dsfPath = writeTempBytes(dsf, ".dsf");
    auto dsfDec = quantap::file::AudioDecoderRegistry::openFile(dsfPath.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(dsfDec != nullptr);
    if (dsfDec) {
        QUANTAP_NATIVE_EXPECT_EQ(dsfDec->info().totalFrames, 512u);
        std::vector<int32_t> pcm(1024u * 2u, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(pcm.data(), 1024u), 512u);
    }
    std::remove(dsfPath.c_str());
}

void testDSDDoP11DecodeDSFAndDFF() {
    struct RateCase {
        uint32_t dsdRate;
        uint32_t carrierRate;
    };
    const RateCase cases[] = {
        {2822400u, 176400u},
        {5644800u, 352800u},
        {11289600u, 705600u},
    };
    constexpr size_t kBytesPerCh = 32u;
    std::vector<uint8_t> left(kBytesPerCh);
    std::vector<uint8_t> right(kBytesPerCh);
    for (size_t i = 0; i < kBytesPerCh; ++i) {
        left[i] = static_cast<uint8_t>((0x11u + i * 7u) & 0xFFu);
        right[i] = static_cast<uint8_t>((0xA3u + i * 13u) & 0xFFu);
    }

    for (const auto& tc : cases) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdDoPCarrierRate(tc.dsdRate), tc.carrierRate);

        const auto dsf = makeDSF(tc.dsdRate, 32u, left, right, false, 1u);
        const std::string dsfPath = writeTempBytes(dsf, ".dsf");
        auto dsfDec = quantap::file::AudioDecoderRegistry::openFile(dsfPath.c_str(), false, false, true);
        QUANTAP_NATIVE_EXPECT(dsfDec != nullptr);
        if (dsfDec) {
            QUANTAP_NATIVE_EXPECT(dsfDec->info().isDoP);
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->info().sampleRate, tc.carrierRate);
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->info().bitsPerSample, 24u);
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->info().totalFrames, kBytesPerCh / 2u);
            std::vector<int32_t> dop(kBytesPerCh, 0);
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(dop.data(), kBytesPerCh / 2u), kBytesPerCh / 2u);
            for (size_t f = 0; f < kBytesPerCh / 2u; ++f) {
                const uint32_t wL = static_cast<uint32_t>(dop[f * 2u]);
                const uint32_t wR = static_cast<uint32_t>(dop[f * 2u + 1u]);
                const uint32_t expectedMarker = (f & 1u) != 0u ? 0xFAu : 0x05u;
                QUANTAP_NATIVE_EXPECT_EQ((wL >> 24u) & 0xFFu, expectedMarker);
                QUANTAP_NATIVE_EXPECT_EQ((wR >> 24u) & 0xFFu, expectedMarker);
                QUANTAP_NATIVE_EXPECT_EQ(wL & 0xFFu, 0u);
                QUANTAP_NATIVE_EXPECT_EQ(wR & 0xFFu, 0u);
                const uint8_t l0 = quantap::file::reverseDSDBits(left[f * 2u]);
                const uint8_t l1 = quantap::file::reverseDSDBits(left[f * 2u + 1u]);
                const uint8_t r0 = quantap::file::reverseDSDBits(right[f * 2u]);
                const uint8_t r1 = quantap::file::reverseDSDBits(right[f * 2u + 1u]);
                QUANTAP_NATIVE_EXPECT_EQ((wL >> 8u) & 0xFFFFu, static_cast<uint32_t>((l0 << 8u) | l1));
                QUANTAP_NATIVE_EXPECT_EQ((wR >> 8u) & 0xFFFFu, static_cast<uint32_t>((r0 << 8u) | r1));
            }
            // Verify odd and even seek parity.
            QUANTAP_NATIVE_EXPECT(dsfDec->seekToFrame(3u));
            int32_t seekPair[2]{};
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(seekPair, 1u), 1u);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[0]), static_cast<uint32_t>(dop[6]));
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[1]), static_cast<uint32_t>(dop[7]));
            QUANTAP_NATIVE_EXPECT(dsfDec->seekToFrame(4u));
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(seekPair, 1u), 1u);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[0]), static_cast<uint32_t>(dop[8]));
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[1]), static_cast<uint32_t>(dop[9]));
        }
        std::remove(dsfPath.c_str());

        auto dff = makeDFF(tc.dsdRate, "DSD ", static_cast<uint32_t>(kBytesPerCh), 0x00);
        const size_t dataStart = dff.size() - kBytesPerCh * 2u;
        for (size_t i = 0; i < kBytesPerCh; ++i) {
            dff[dataStart + i * 2u] = left[i];
            dff[dataStart + i * 2u + 1u] = right[i];
        }
        const std::string dffPath = writeTempBytes(dff, ".dff");
        auto dffDec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str(), false, false, true);
        QUANTAP_NATIVE_EXPECT(dffDec != nullptr);
        if (dffDec) {
            QUANTAP_NATIVE_EXPECT(dffDec->info().isDoP);
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->info().sampleRate, tc.carrierRate);
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->info().bitsPerSample, 24u);
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->info().totalFrames, kBytesPerCh / 2u);
            std::vector<int32_t> dop(kBytesPerCh, 0);
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->readFramesS32(dop.data(), kBytesPerCh / 2u), kBytesPerCh / 2u);
            for (size_t f = 0; f < kBytesPerCh / 2u; ++f) {
                const uint32_t wL = static_cast<uint32_t>(dop[f * 2u]);
                const uint32_t wR = static_cast<uint32_t>(dop[f * 2u + 1u]);
                const uint32_t expectedMarker = (f & 1u) != 0u ? 0xFAu : 0x05u;
                QUANTAP_NATIVE_EXPECT_EQ((wL >> 24u) & 0xFFu, expectedMarker);
                QUANTAP_NATIVE_EXPECT_EQ((wR >> 24u) & 0xFFu, expectedMarker);
                QUANTAP_NATIVE_EXPECT_EQ(wL & 0xFFu, 0u);
                QUANTAP_NATIVE_EXPECT_EQ(wR & 0xFFu, 0u);
                QUANTAP_NATIVE_EXPECT_EQ((wL >> 8u) & 0xFFFFu, static_cast<uint32_t>((left[f * 2u] << 8u) | left[f * 2u + 1u]));
                QUANTAP_NATIVE_EXPECT_EQ((wR >> 8u) & 0xFFFFu, static_cast<uint32_t>((right[f * 2u] << 8u) | right[f * 2u + 1u]));
            }
            QUANTAP_NATIVE_EXPECT(dffDec->seekToFrame(5u));
            int32_t seekPair[2]{};
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->readFramesS32(seekPair, 1u), 1u);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[0]), static_cast<uint32_t>(dop[10]));
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(seekPair[1]), static_cast<uint32_t>(dop[11]));
        }
        std::remove(dffPath.c_str());
    }
}

void testDSD512FallsBackToPCMWhenDoPRequested() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdDoPCarrierRate(22579200u), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdDoPCarrierRate(24576000u), 0u);
    const std::vector<uint8_t> silence(1024u, quantap::file::kDSDSilenceByte);
    const auto dsf512 = makeDSF(22579200u, 1024u, silence, silence, false, 1u);
    const std::string path = writeTempBytes(dsf512, ".dsf");
    auto dec = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false, true);
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec) {
        QUANTAP_NATIVE_EXPECT(!dec->info().isDoP);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 352800u);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().bitsPerSample, 32u);
    }
    std::remove(path.c_str());
}

void testGaplessDSDOddFrameMarkerContinuity() {
    // 3 DoP frames per track (6 bytes/ch) -> track 1 ends after 0x05, 0xFA, 0x05,
    // so track 2 must begin with 0xFA, 0x05, 0xFA.
    const std::vector<uint8_t> bytes(6u, 0xAAu);
    const auto dff1 = makeDFF(2822400u, "DSD ", 6u, 0xAAu);
    const auto dff2 = makeDFF(2822400u, "DSD ", 6u, 0x55u);
    const std::string p1 = writeTempBytes(dff1, ".dff");
    const std::string p2 = writeTempBytes(dff2, ".dff");

    quantap::file::GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(p1.c_str(), false, true));
    QUANTAP_NATIVE_EXPECT(stream.setNext(p2.c_str(), false, true));
    int32_t out[6 * 2]{};
    const auto res = stream.readFramesS32(out, 6u);
    QUANTAP_NATIVE_EXPECT(res.gaplessTransition);
    QUANTAP_NATIVE_EXPECT_EQ(res.framesRead, 6u);
    for (size_t f = 0; f < 6u; ++f) {
        const uint32_t expected = (f & 1u) != 0u ? 0xFAu : 0x05u;
        QUANTAP_NATIVE_EXPECT_EQ((static_cast<uint32_t>(out[f * 2u]) >> 24u) & 0xFFu, expected);
        QUANTAP_NATIVE_EXPECT_EQ((static_cast<uint32_t>(out[f * 2u + 1u]) >> 24u) & 0xFFu, expected);
    }
    std::remove(p1.c_str());
    std::remove(p2.c_str());
}

void testAdvanceAfterFormatSwitchReopensDoPMode() {
    const auto dff64 = makeDFF(2822400u, "DSD ", 32u, quantap::file::kDSDSilenceByte);
    const auto dff256 = makeDFF(11289600u, "DSD ", 64u, quantap::file::kDSDSilenceByte);
    const auto dff512 = makeDFF(22579200u, "DSD ", 128u, quantap::file::kDSDSilenceByte);
    const std::string p64 = writeTempBytes(dff64, ".dff");
    const std::string p256 = writeTempBytes(dff256, ".dff");
    const std::string p512 = writeTempBytes(dff512, ".dff");

    // PCM DSD64 -> next DSD256 opened without DoP, then switched with dopEnabled=true.
    quantap::file::GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(p64.c_str(), false, false));
    QUANTAP_NATIVE_EXPECT(stream.setNext(p256.c_str(), false, false));
    QUANTAP_NATIVE_EXPECT(stream.nextInfo() != nullptr && !stream.nextInfo()->isDoP);
    QUANTAP_NATIVE_EXPECT(stream.advanceAfterFormatSwitch(true));
    QUANTAP_NATIVE_EXPECT(stream.currentInfo() != nullptr && stream.currentInfo()->isDoP);
    QUANTAP_NATIVE_EXPECT_EQ(stream.currentInfo()->sampleRate, 705600u);

    // DoP DSD64 -> next DSD512 (unsupported for DoP) falls back cleanly to PCM.
    QUANTAP_NATIVE_EXPECT(stream.setNext(p512.c_str(), false, true));
    QUANTAP_NATIVE_EXPECT(stream.advanceAfterFormatSwitch(true));
    QUANTAP_NATIVE_EXPECT(stream.currentInfo() != nullptr && !stream.currentInfo()->isDoP);
    QUANTAP_NATIVE_EXPECT_EQ(stream.currentInfo()->sampleRate, 352800u);

    std::remove(p64.c_str());
    std::remove(p256.c_str());
    std::remove(p512.c_str());
}

void testFilePlaybackFeederReconfigureRejectsDoPFlip() {
    const auto dff = makeDFF(2822400u, "DSD ", 256u, quantap::file::kDSDSilenceByte);
    const std::string path = writeTempBytes(dff, ".dff");
    LockFreePCMRingBuffer ring(65536);
    quantap::file::FileFeederTarget target{};
    target.egressRing = &ring;
    target.outBytesPerSample = 3;

    quantap::file::FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT(feeder.start(path.c_str(), nullptr, target, nullptr, {}, true));
    const bool flippedOff = feeder.reconfigure(
        [&target](const quantap::file::AudioFileInfo&, quantap::file::FileFeederTarget* out) {
            *out = target;
            return true;
        },
        false);
    QUANTAP_NATIVE_EXPECT(!flippedOff);
    feeder.stop();

    QUANTAP_NATIVE_EXPECT(feeder.start(path.c_str(), nullptr, target, nullptr, {}, false));
    const bool flippedOn = feeder.reconfigure(
        [&target](const quantap::file::AudioFileInfo&, quantap::file::FileFeederTarget* out) {
            *out = target;
            return true;
        },
        true);
    QUANTAP_NATIVE_EXPECT(!flippedOn);
    feeder.stop();
    std::remove(path.c_str());
}

void testDACDeadlineDoPBinaryGainClamp() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    LockFreePCMRingBuffer ring(16384);
    quantap_dac_deadline_set_transport(deadline, &ring, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);

    uint8_t buf[6 * 4]{};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(sizeof(buf));
    abl.mBuffers[0].mData = buf;

    quantap_dac_deadline_snap_gain(deadline, 0.75f);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
    float gain = -1.0f;
    int32_t fadeLeft = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &fadeLeft);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 0);

    quantap_dac_deadline_snap_gain(deadline, 0.4f);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &fadeLeft);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 0);

    quantap_dac_deadline_destroy(deadline);
}

void testDACDeadlineDoPFadeQuantizationAndRenderedSeq() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    LockFreePCMRingBuffer ring(16384);
    quantap_dac_deadline_set_transport(deadline, &ring, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);

    uint8_t buf[6 * 4]{};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(sizeof(buf));
    abl.mBuffers[0].mData = buf;

    quantap_dac_deadline_fade(deadline, 1.0f, 1024);
    uint32_t posted = 0;
    uint32_t rendered = 0;
    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT(posted > rendered);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
    float gain = -1.0f;
    int32_t fadeLeft = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &fadeLeft);
    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 0);
    QUANTAP_NATIVE_EXPECT_EQ(rendered, posted);

    quantap_dac_deadline_fade(deadline, 0.0f, 1024);
    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT(posted > rendered);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &fadeLeft);
    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 0);
    QUANTAP_NATIVE_EXPECT_EQ(rendered, posted);

    quantap_dac_deadline_destroy(deadline);
}

void testDACControlDoPBinarySnapPreservesPCMGain() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr);

    LockFreePCMRingBuffer ring(16384);
    quantap_dac_deadline_set_transport(deadline, &ring, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
    quantap_control_dac_bind(control, deadline, 0);
    quantap_control_pump(control, UINT32_MAX);

    uint8_t buf[6 * 4]{};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(sizeof(buf));
    abl.mBuffers[0].mData = buf;

    auto postAndCheck = [&](const QuantapDACVolumeRequest& req, float expectedPCMGain, float expectedGain) {
        quantap_control_dac_set_volume(control, &req);
        quantap_control_pump(control, UINT32_MAX);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
        QuantapDACVolumeRequest last{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(control, &last), 1);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(last.pcmGain, expectedPCMGain);
        QuantapDACControlSnapshot snap{};
        quantap_control_dac_snapshot(control, &snap);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, expectedGain);
        float gain = -1.0f;
        quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, expectedGain);
    };

    QuantapDACVolumeRequest swReq{};
    swReq.mode = quantapDACVolumeSoftware;
    swReq.pcmGain = 0.35f;
    postAndCheck(swReq, 0.35f, 1.0f);
    swReq.muted = 1;
    postAndCheck(swReq, 0.35f, 0.0f);

    QuantapDACVolumeRequest hwReq{};
    hwReq.mode = quantapDACVolumeHardware;
    hwReq.pcmGain = 0.42f;
    hwReq.scalar = 0.5f;
    postAndCheck(hwReq, 0.42f, 1.0f);
    hwReq.scalar = 0.0f;
    postAndCheck(hwReq, 0.42f, 0.0f);

    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);
}

void testPCM176ToDSD64DoPTriggersFormatSwitch() {
    const std::string wavPath = writeTempBytes(makeWAV24Stereo(176400u, 256u), ".wav");
    const std::string dffPath = writeTempBytes(makeDFF(2822400u, "DSD ", 128u, quantap::file::kDSDSilenceByte), ".dff");
    LockFreePCMRingBuffer ring(65536);
    quantap::file::FileFeederTarget target{};
    target.egressRing = &ring;
    target.outBytesPerSample = 3;
    quantap::file::FilePlaybackFeeder feeder;

    auto waitSwitch = [&]() {
        quantap::file::FileFeederStatus st{};
        const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (std::chrono::steady_clock::now() < dl) {
            feeder.copyStatus(&st);
            if (st.formatSwitchPending || st.reachedEOF || st.transitionGen > 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QUANTAP_NATIVE_EXPECT(st.formatSwitchPending);
        QUANTAP_NATIVE_EXPECT_EQ(st.transitionGen, 0u);
        QUANTAP_NATIVE_EXPECT(!st.isDoP);
        feeder.stop();
    };

    QUANTAP_NATIVE_EXPECT(feeder.start(wavPath.c_str(), dffPath.c_str(), target, nullptr, {}, false, true));
    waitSwitch();
    QUANTAP_NATIVE_EXPECT(feeder.start(wavPath.c_str(), nullptr, target, nullptr, {0, true}, false, false));
    QUANTAP_NATIVE_EXPECT(feeder.setNext(dffPath.c_str(), true));
    feeder.setPaused(false);
    waitSwitch();

    std::remove(wavPath.c_str());
    std::remove(dffPath.c_str());
}

void testMinPhase32BitDSDDecodeConfig() {
    const std::vector<uint8_t> ones(2048u, 0xFFu);
    const auto dsf = makeDSF(2822400u, 1024u, ones, ones, false, 1u);
    const std::string path = writeTempBytes(dsf, ".dsf");

    quantap::file::setDSDPCMConfig(-30000, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMLowPassHz(), -30000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMGainDb(), 3);

    auto dec = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false, false);
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec) {
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().bitsPerSample, 32u);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 176400u);
        std::vector<int32_t> pcm(512u * 2u, 0);
        const uint64_t got = dec->readFramesS32(pcm.data(), 512u);
        QUANTAP_NATIVE_EXPECT_EQ(got, 512u);
        QUANTAP_NATIVE_EXPECT(pcm[511u * 2u] > 2147000000);
        QUANTAP_NATIVE_EXPECT_EQ(pcm[511u * 2u], pcm[511u * 2u + 1u]);
    }

    quantap::file::setDSDPCMConfig(0, 0);
    std::remove(path.c_str());
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSDDecoderTests) {
    testDoP11Packing();
    testDSFSilenceAndMetadata();
    testDFFDecodeAndRejectDST();
    testDSDCorruptRejected();
    testSDM2SineReconstructionAndMSBFirst();
    testOverflowAndTruncationBounds();
    testDSDDoP11DecodeDSFAndDFF();
    testDSD512FallsBackToPCMWhenDoPRequested();
    testGaplessDSDOddFrameMarkerContinuity();
    testAdvanceAfterFormatSwitchReopensDoPMode();
    testFilePlaybackFeederReconfigureRejectsDoPFlip();
    testDACDeadlineDoPBinaryGainClamp();
    testDACDeadlineDoPFadeQuantizationAndRenderedSeq();
    testDACControlDoPBinarySnapPreservesPCMGain();
    testPCM176ToDSD64DoPTriggersFormatSwitch();
    testMinPhase32BitDSDDecodeConfig();
}
