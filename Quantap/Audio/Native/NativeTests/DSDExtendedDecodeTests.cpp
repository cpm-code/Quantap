#include "File/AudioDecoder.hpp"
#include "File/DSDDecimator.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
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

void appendSynchsafe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 21) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 14) & 0x7Fu));
    out.push_back(static_cast<uint8_t>((v >> 7) & 0x7Fu));
    out.push_back(static_cast<uint8_t>(v & 0x7Fu));
}

std::string writeTempDSD(const std::vector<uint8_t>& bytes, const char* ext) {
    char tmpl[128]{};
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/quantap_dsd_ext_XXXXXX");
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

std::vector<uint8_t> makeID3v2WithRG(const char* title, const char* trackGain, const char* trackPeak) {
    std::vector<uint8_t> frames;
    auto addText = [&](const char* id, const char* text) {
        const size_t len = std::strlen(text);
        appendFourCC(frames, id);
        appendSynchsafe32(frames, static_cast<uint32_t>(1 + len));
        frames.push_back(0);
        frames.push_back(0);
        frames.push_back(3);
        frames.insert(frames.end(), text, text + len);
    };
    auto addTxxx = [&](const char* desc, const char* val) {
        const size_t dLen = std::strlen(desc);
        const size_t vLen = std::strlen(val);
        appendFourCC(frames, "TXXX");
        appendSynchsafe32(frames, static_cast<uint32_t>(1 + dLen + 1 + vLen));
        frames.push_back(0);
        frames.push_back(0);
        frames.push_back(3);
        frames.insert(frames.end(), desc, desc + dLen);
        frames.push_back(0);
        frames.insert(frames.end(), val, val + vLen);
    };
    addText("TIT2", title);
    addTxxx("REPLAYGAIN_TRACK_GAIN", trackGain);
    addTxxx("REPLAYGAIN_TRACK_PEAK", trackPeak);

    std::vector<uint8_t> tag = {'I', 'D', '3', 4, 0, 0};
    appendSynchsafe32(tag, static_cast<uint32_t>(frames.size()));
    tag.insert(tag.end(), frames.begin(), frames.end());
    return tag;
}

std::vector<uint8_t> makeDSFEx(
    uint32_t dsdRate,
    uint32_t channels,
    uint32_t blockSize,
    const std::vector<std::vector<uint8_t>>& chData,
    const std::vector<uint8_t>& id3 = {},
    uint32_t bitsPerSample = 1) {
    size_t maxLen = 0;
    for (const auto& c : chData) maxLen = std::max(maxLen, c.size());
    const uint32_t numBlocks = static_cast<uint32_t>(std::max<size_t>(1, (maxLen + blockSize - 1u) / blockSize));
    const uint64_t bytesPerCh = static_cast<uint64_t>(numBlocks) * blockSize;
    const uint64_t dataPayload = bytesPerCh * channels;
    const uint64_t metaOffset = id3.empty() ? 0u : (92u + dataPayload);
    const uint64_t totalFileSize = 92u + dataPayload + id3.size();

    std::vector<uint8_t> out;
    appendFourCC(out, "DSD ");
    appendLE64(out, 28);
    appendLE64(out, totalFileSize);
    appendLE64(out, metaOffset);

    appendFourCC(out, "fmt ");
    appendLE64(out, 52);
    appendLE32(out, 1);
    appendLE32(out, 0);
    appendLE32(out, channels == 1 ? 1u : 2u);
    appendLE32(out, channels);
    appendLE32(out, dsdRate);
    appendLE32(out, bitsPerSample);
    appendLE64(out, bytesPerCh * 8u);
    appendLE32(out, blockSize);
    appendLE32(out, 0);

    appendFourCC(out, "data");
    appendLE64(out, 12 + dataPayload);

    for (uint32_t blk = 0; blk < numBlocks; ++blk) {
        const size_t base = static_cast<size_t>(blk) * blockSize;
        for (uint32_t ch = 0; ch < channels; ++ch) {
            const auto& src = chData[ch];
            for (uint32_t i = 0; i < blockSize; ++i) {
                const size_t idx = base + i;
                out.push_back(idx < src.size() ? src[idx] : quantap::file::kDSDSilenceByte);
            }
        }
    }
    out.insert(out.end(), id3.begin(), id3.end());
    return out;
}

std::vector<uint8_t> makeDFFEx(
    uint32_t dsdRate,
    uint16_t channels,
    const std::vector<std::vector<uint8_t>>& chData,
    const std::vector<uint8_t>& id3 = {},
    bool includeOddChunk = false) {
    std::vector<uint8_t> snd;
    appendFourCC(snd, "SND ");
    appendFourCC(snd, "FS  ");
    appendBE64(snd, 4);
    appendBE32(snd, dsdRate);
    appendFourCC(snd, "CHNL");
    appendBE64(snd, 2);
    appendBE16(snd, channels);
    appendFourCC(snd, "CMPR");
    appendBE64(snd, 4);
    appendFourCC(snd, "DSD ");
    if (includeOddChunk) {
        appendFourCC(snd, "MARK");
        appendBE64(snd, 3);
        snd.push_back(0x01u);
        snd.push_back(0x02u);
        snd.push_back(0x03u);
        snd.push_back(0x00u);
    }

    const size_t bytesPerCh = chData.empty() ? 0u : chData[0].size();
    const uint64_t dataBytes = static_cast<uint64_t>(bytesPerCh) * channels;
    std::vector<uint8_t> body;
    appendFourCC(body, "DSD ");
    appendFourCC(body, "PROP");
    appendBE64(body, snd.size());
    body.insert(body.end(), snd.begin(), snd.end());
    if ((snd.size() & 1u) != 0) body.push_back(0x00u);

    if (includeOddChunk) {
        appendFourCC(body, "COMT");
        appendBE64(body, 5);
        body.insert(body.end(), {'h', 'e', 'l', 'l', 'o', 0});
    }

    appendFourCC(body, "DSD ");
    appendBE64(body, dataBytes);
    for (size_t i = 0; i < bytesPerCh; ++i) {
        for (uint16_t ch = 0; ch < channels; ++ch) {
            body.push_back(i < chData[ch].size() ? chData[ch][i] : quantap::file::kDSDSilenceByte);
        }
    }
    if ((dataBytes & 1u) != 0) body.push_back(0x00u);

    if (!id3.empty()) {
        appendFourCC(body, "ID3 ");
        appendBE64(body, id3.size());
        body.insert(body.end(), id3.begin(), id3.end());
        if ((id3.size() & 1u) != 0) body.push_back(0x00u);
    }

    std::vector<uint8_t> out;
    appendFourCC(out, "FRM8");
    appendBE64(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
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

void verifySine(const std::vector<int32_t>& pcm, uint32_t channels, uint32_t pcmRate, double freqHz, double expectedAmp) {
    constexpr double kPi = 3.14159265358979323846;
    const size_t totalFrames = pcm.size() / channels;
    const size_t start = std::min<size_t>(512, totalFrames / 4);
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
    QUANTAP_NATIVE_EXPECT(std::abs(measuredAmp - expectedAmp) < 0.06);
    QUANTAP_NATIVE_EXPECT(snrDb > 38.0);
}

bool near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

void testDSD128And256And512FullPCMDecodeAndSineReconstruction() {
    struct Case {
        uint32_t dsdRate;
        uint32_t pcmRate;
        const char* codec;
        size_t bytesPerCh;
    };
    const Case cases[] = {
        {5644800u, 352800u, "DSD128", 12288u},
        {11289600u, 352800u, "DSD256", 20480u},
        {22579200u, 352800u, "DSD512", 40960u},
    };
    for (const auto& tc : cases) {
        const auto lsb = generateSDM2Sine(tc.dsdRate, 1000.0, 0.5, tc.bytesPerCh, false);
        const auto msb = generateSDM2Sine(tc.dsdRate, 1000.0, 0.5, tc.bytesPerCh, true);

        const std::string dsfPath = writeTempDSD(makeDSFEx(tc.dsdRate, 2u, 4096u, {lsb, lsb}), ".dsf");
        auto dsfDec = quantap::file::AudioDecoderRegistry::openFile(dsfPath.c_str(), false, false);
        QUANTAP_NATIVE_EXPECT(dsfDec != nullptr);
        if (dsfDec) {
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->info().sampleRate, tc.pcmRate);
            QUANTAP_NATIVE_EXPECT(std::strcmp(dsfDec->info().codec, tc.codec) == 0);
            std::vector<int32_t> pcm(static_cast<size_t>(dsfDec->info().totalFrames) * 2u, 0);
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(pcm.data(), dsfDec->info().totalFrames), dsfDec->info().totalFrames);
            verifySine(pcm, 2u, tc.pcmRate, 1000.0, 0.5);
            QUANTAP_NATIVE_EXPECT(dsfDec->seekToFrame(dsfDec->info().totalFrames / 2u));
            QUANTAP_NATIVE_EXPECT_EQ(dsfDec->currentFrame(), dsfDec->info().totalFrames / 2u);
            int32_t tail[64]{};
            QUANTAP_NATIVE_EXPECT(dsfDec->readFramesS32(tail, 32u) > 0u);
        }
        std::remove(dsfPath.c_str());

        const std::string dffPath = writeTempDSD(makeDFFEx(tc.dsdRate, 2u, {msb, msb}), ".dff");
        auto dffDec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str(), false, false);
        QUANTAP_NATIVE_EXPECT(dffDec != nullptr);
        if (dffDec) {
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->info().sampleRate, tc.pcmRate);
            QUANTAP_NATIVE_EXPECT(std::strcmp(dffDec->info().codec, tc.codec) == 0);
            std::vector<int32_t> pcm(static_cast<size_t>(dffDec->info().totalFrames) * 2u, 0);
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->readFramesS32(pcm.data(), dffDec->info().totalFrames), dffDec->info().totalFrames);
            verifySine(pcm, 2u, tc.pcmRate, 1000.0, 0.5);
            QUANTAP_NATIVE_EXPECT(dffDec->seekToFrame(dffDec->info().totalFrames / 2u));
            QUANTAP_NATIVE_EXPECT_EQ(dffDec->currentFrame(), dffDec->info().totalFrames / 2u);
            int32_t tail[64]{};
            QUANTAP_NATIVE_EXPECT(dffDec->readFramesS32(tail, 32u) > 0u);
        }
        std::remove(dffPath.c_str());
    }
}

void testDSDMonoDSFAndDFFDecodePCMAndDoP() {
    constexpr uint32_t kRate = 2822400u;
    constexpr size_t kBytes = 10240u;
    const auto lsb = generateSDM2Sine(kRate, 1000.0, 0.5, kBytes, false);
    const auto msb = generateSDM2Sine(kRate, 1000.0, 0.5, kBytes, true);

    const std::string dsfPath = writeTempDSD(makeDSFEx(kRate, 1u, 2048u, {lsb}), ".dsf");
    const std::string dffPath = writeTempDSD(makeDFFEx(kRate, 1u, {msb}), ".dff");

    auto checkPCM = [&](const std::string& p) {
        auto dec = quantap::file::AudioDecoderRegistry::openFile(p.c_str(), false, false, false);
        QUANTAP_NATIVE_EXPECT(dec != nullptr);
        if (dec) {
            QUANTAP_NATIVE_EXPECT_EQ(dec->info().channels, 1u);
            QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 176400u);
            std::vector<int32_t> pcm(static_cast<size_t>(dec->info().totalFrames), 0);
            QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(pcm.data(), dec->info().totalFrames), dec->info().totalFrames);
            verifySine(pcm, 1u, 176400u, 1000.0, 0.5);
        }
    };
    checkPCM(dsfPath);
    checkPCM(dffPath);

    auto checkDoP = [&](const std::string& p) {
        auto dec = quantap::file::AudioDecoderRegistry::openFile(p.c_str(), false, false, true);
        QUANTAP_NATIVE_EXPECT(dec != nullptr);
        if (dec) {
            QUANTAP_NATIVE_EXPECT(dec->info().isDoP);
            QUANTAP_NATIVE_EXPECT_EQ(dec->info().channels, 1u);
            QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 176400u);
            int32_t out[16]{};
            QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(out, 16u), 16u);
            for (size_t f = 0; f < 16u; ++f) {
                const uint32_t expected = (f & 1u) != 0u ? 0xFAu : 0x05u;
                QUANTAP_NATIVE_EXPECT_EQ((static_cast<uint32_t>(out[f]) >> 24u) & 0xFFu, expected);
                QUANTAP_NATIVE_EXPECT_EQ((static_cast<uint32_t>(out[f]) >> 8u) & 0xFFFFu,
                                         static_cast<uint32_t>((msb[f * 2u] << 8u) | msb[f * 2u + 1u]));
            }
        }
    };
    checkDoP(dsfPath);
    checkDoP(dffPath);

    std::remove(dsfPath.c_str());
    std::remove(dffPath.c_str());
}

void testDSD48kFamilyRatesPCMAndDoP() {
    struct Case {
        uint32_t dsdRate;
        uint32_t pcmRate;
        uint32_t dopRate;
        const char* codec;
    };
    const Case cases[] = {
        {3072000u, 192000u, 192000u, "DSD64"},
        {6144000u, 384000u, 384000u, "DSD128"},
        {12288000u, 384000u, 768000u, "DSD256"},
        {24576000u, 384000u, 0u, "DSD512"},
    };
    const std::vector<uint8_t> silence(1024u, quantap::file::kDSDSilenceByte);
    for (const auto& tc : cases) {
        const std::string dffPath = writeTempDSD(makeDFFEx(tc.dsdRate, 2u, {silence, silence}), ".dff");
        auto pcmDec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str(), false, false, false);
        QUANTAP_NATIVE_EXPECT(pcmDec != nullptr);
        if (pcmDec) {
            QUANTAP_NATIVE_EXPECT(!pcmDec->info().isDoP);
            QUANTAP_NATIVE_EXPECT_EQ(pcmDec->info().sampleRate, tc.pcmRate);
            QUANTAP_NATIVE_EXPECT(std::strcmp(pcmDec->info().codec, tc.codec) == 0);
            int32_t buf[64]{};
            QUANTAP_NATIVE_EXPECT_EQ(pcmDec->readFramesS32(buf, 32u), 32u);
        }
        auto dopDec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str(), false, false, true);
        QUANTAP_NATIVE_EXPECT(dopDec != nullptr);
        if (dopDec) {
            if (tc.dopRate != 0u) {
                QUANTAP_NATIVE_EXPECT(dopDec->info().isDoP);
                QUANTAP_NATIVE_EXPECT_EQ(dopDec->info().sampleRate, tc.dopRate);
            } else {
                QUANTAP_NATIVE_EXPECT(!dopDec->info().isDoP);
                QUANTAP_NATIVE_EXPECT_EQ(dopDec->info().sampleRate, tc.pcmRate);
            }
        }
        std::remove(dffPath.c_str());
    }
}

void testDSFAndDFFEndToEndID3v2ReplayGainAndMetadata() {
    std::vector<uint8_t> id3 = makeID3v2WithRG("DSD Prelude", "-6.25 dB", "0.9123");
    if ((id3.size() & 1u) == 0u) {
        // Force odd-sized ID3 chunk in DFF to verify pad skipping.
        id3.push_back(0x00u);
    }
    const std::vector<uint8_t> silence(1024u, quantap::file::kDSDSilenceByte);

    const std::string dsfPath = writeTempDSD(makeDSFEx(2822400u, 2u, 1024u, {silence, silence}, id3), ".dsf");
    const std::string dffPath = writeTempDSD(makeDFFEx(2822400u, 2u, {silence, silence}, id3, true), ".dff");

    for (const auto& p : {dsfPath, dffPath}) {
        quantap::file::AudioFileInfo info{};
        quantap::file::AudioFileMetadata meta{};
        QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(p.c_str(), &info, &meta, false));
        QUANTAP_NATIVE_EXPECT(meta.title == "DSD Prelude");
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -6.25f));
        QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackPeak && near(meta.replayGainTrackPeak, 0.9123f));
    }
    std::remove(dsfPath.c_str());
    std::remove(dffPath.c_str());
}

void testDSFTruncatedFinalBlockAndDFFOddChunkPadding() {
    // DSF declares 2 blocks (4096 B/ch) but file truncates mid-second block.
    const std::vector<uint8_t> silence(3000u, quantap::file::kDSDSilenceByte);
    auto dsf = makeDSFEx(2822400u, 2u, 2048u, {silence, silence});
    // Trim file and data chunk sizes together to leave a partial final block.
    const size_t newFileSize = dsf.size() - 500u;
    dsf.resize(newFileSize);
    const uint64_t newDataBytes = newFileSize - 92u;
    for (int i = 0; i < 8; ++i) {
        dsf[12 + i] = static_cast<uint8_t>((newFileSize >> (i * 8)) & 0xFFu);
        dsf[84 + i] = static_cast<uint8_t>(((newDataBytes + 12u) >> (i * 8)) & 0xFFu);
    }
    const std::string dsfPath = writeTempDSD(dsf, ".dsf");
    auto dsfDec = quantap::file::AudioDecoderRegistry::openFile(dsfPath.c_str(), false, false);
    QUANTAP_NATIVE_EXPECT(dsfDec != nullptr);
    if (dsfDec) {
        std::vector<int32_t> pcm(static_cast<size_t>(dsfDec->info().totalFrames) * 2u, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dsfDec->readFramesS32(pcm.data(), dsfDec->info().totalFrames), dsfDec->info().totalFrames);
    }
    std::remove(dsfPath.c_str());

    // Odd-byte DSD payload + odd COMT/MARK chunks followed by ID3 chunk.
    const std::vector<uint8_t> oddSilence(1025u, quantap::file::kDSDSilenceByte);
    const auto id3 = makeID3v2WithRG("Odd Pad", "-3.0 dB", "0.80");
    const std::string dffPath = writeTempDSD(makeDFFEx(2822400u, 1u, {oddSilence}, id3, true), ".dff");
    quantap::file::AudioFileInfo info{};
    quantap::file::AudioFileMetadata meta{};
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::probeFile(dffPath.c_str(), &info, &meta, false));
    QUANTAP_NATIVE_EXPECT_EQ(info.channels, 1u);
    QUANTAP_NATIVE_EXPECT(meta.title == "Odd Pad");
    QUANTAP_NATIVE_EXPECT(meta.hasReplayGainTrackDb && near(meta.replayGainTrackDb, -3.0f));
    std::remove(dffPath.c_str());
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSDExtendedDecodeTests) {
    testDSD128And256And512FullPCMDecodeAndSineReconstruction();
    testDSDMonoDSFAndDFFDecodePCMAndDoP();
    testDSD48kFamilyRatesPCMAndDoP();
    testDSFAndDFFEndToEndID3v2ReplayGainAndMetadata();
    testDSFTruncatedFinalBlockAndDFFOddChunkPadding();
}
