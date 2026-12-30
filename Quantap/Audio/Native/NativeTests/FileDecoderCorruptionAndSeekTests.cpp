#include "AudioDecoder.hpp"
#include "FilePlaybackFeeder.hpp"
#include "GaplessFileStream.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

void pushLE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void pushLE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void pushBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushFourCC(std::vector<uint8_t>& out, const char* tag) {
    out.insert(out.end(), tag, tag + 4);
}

std::filesystem::path writeTempFile(const std::string& name, const std::vector<uint8_t>& bytes) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("quantap_p" + std::to_string(static_cast<long>(getpid())) + "_" + name);
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    os.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return path;
}

std::vector<uint8_t> makeWAVFmtChunk(uint16_t tag, uint16_t ch, uint32_t rate, uint16_t bits) {
    std::vector<uint8_t> out;
    const auto align = static_cast<uint16_t>(ch * (bits / 8));
    pushFourCC(out, "fmt ");
    pushLE32(out, 16);
    pushLE16(out, tag);
    pushLE16(out, ch);
    pushLE32(out, rate);
    pushLE32(out, rate * align);
    pushLE16(out, align);
    pushLE16(out, bits);
    return out;
}

std::vector<uint8_t> makeAIFFCommChunk(uint16_t ch, uint32_t frames, uint16_t bits) {
    std::vector<uint8_t> out;
    pushFourCC(out, "COMM");
    pushBE32(out, 18);
    pushBE16(out, ch);
    pushBE32(out, frames);
    pushBE16(out, bits);
    const uint8_t sr80[10] = {0x40, 0x0E, 0xAC, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    out.insert(out.end(), sr80, sr80 + 10);
    return out;
}

std::vector<uint8_t> makeSimpleWAV(const std::vector<uint8_t>& pcm) {
    auto fmt = makeWAVFmtChunk(1, 2, 44100, 16);
    std::vector<uint8_t> body;
    pushFourCC(body, "WAVE");
    body.insert(body.end(), fmt.begin(), fmt.end());
    pushFourCC(body, "data");
    pushLE32(body, static_cast<uint32_t>(pcm.size()));
    body.insert(body.end(), pcm.begin(), pcm.end());

    std::vector<uint8_t> wav;
    pushFourCC(wav, "RIFF");
    pushLE32(wav, static_cast<uint32_t>(body.size()));
    wav.insert(wav.end(), body.begin(), body.end());
    return wav;
}

void testDuplicateWAVFmtRejected() {
    auto fmt1 = makeWAVFmtChunk(1, 2, 44100, 16);
    auto fmt2 = makeWAVFmtChunk(99, 2, 48000, 16);
    std::vector<uint8_t> pcm(16, 0);
    std::vector<uint8_t> body;
    pushFourCC(body, "WAVE");
    body.insert(body.end(), fmt1.begin(), fmt1.end());
    body.insert(body.end(), fmt2.begin(), fmt2.end());
    pushFourCC(body, "data");
    pushLE32(body, static_cast<uint32_t>(pcm.size()));
    body.insert(body.end(), pcm.begin(), pcm.end());

    std::vector<uint8_t> wav;
    pushFourCC(wav, "RIFF");
    pushLE32(wav, static_cast<uint32_t>(body.size()));
    wav.insert(wav.end(), body.begin(), body.end());

    const auto path = writeTempFile("quantap_dup_fmt.wav", wav);
    auto dec = quantap::file::wavBackend().open(path.c_str(), false, false);
    std::filesystem::remove(path);
    QUANTAP_NATIVE_EXPECT(dec == nullptr);
}

void testDuplicateAIFFCommRejected() {
    auto c1 = makeAIFFCommChunk(2, 4, 16);
    auto c2 = makeAIFFCommChunk(2, 4, 24);
    std::vector<uint8_t> body;
    pushFourCC(body, "AIFF");
    body.insert(body.end(), c1.begin(), c1.end());
    body.insert(body.end(), c2.begin(), c2.end());
    pushFourCC(body, "SSND");
    pushBE32(body, 24);
    pushBE32(body, 0);
    pushBE32(body, 0);
    body.insert(body.end(), 16, 0);

    std::vector<uint8_t> aiff;
    pushFourCC(aiff, "FORM");
    pushBE32(aiff, static_cast<uint32_t>(body.size()));
    aiff.insert(aiff.end(), body.begin(), body.end());

    const auto path = writeTempFile("quantap_dup_comm.aiff", aiff);
    auto dec = quantap::file::aiffBackend().open(path.c_str(), false, false);
    std::filesystem::remove(path);
    QUANTAP_NATIVE_EXPECT(dec == nullptr);
}

void testChunkedWAVReadAbove16384Frames() {
    constexpr uint32_t kFrames = 20000;
    std::vector<uint8_t> pcm(kFrames * 4, 0);
    pcm[0] = 0x01;
    pcm[1] = 0x02;
    const size_t lastOff = (kFrames - 1) * 4;
    pcm[lastOff] = 0x34;
    pcm[lastOff + 1] = 0x12;

    const auto path = writeTempFile("quantap_chunked_20k.wav", makeSimpleWAV(pcm));
    auto dec = quantap::file::wavBackend().open(path.c_str(), false, false);
    std::filesystem::remove(path);
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec == nullptr) return;
    std::vector<int32_t> out(kFrames * 2, 0);
    const uint64_t got = dec->readFramesS32(out.data(), kFrames);
    QUANTAP_NATIVE_EXPECT_EQ(got, kFrames);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], static_cast<int32_t>(0x02010000));
    QUANTAP_NATIVE_EXPECT_EQ(out[(kFrames - 1) * 2], static_cast<int32_t>(0x12340000));
}

void testTruncatedFLACDoesNotCrash() {
    const std::vector<uint8_t> badFlac = {'f', 'L', 'a', 'C', 0x80, 0x00, 0x00, 0x22, 0x10, 0x00};
    const auto path = writeTempFile("quantap_trunc.flac", badFlac);
    auto dec = quantap::file::flacBackend().open(path.c_str(), true, true);
    std::filesystem::remove(path);
    QUANTAP_NATIVE_EXPECT(dec == nullptr);
}

void testALACExtendedBoxHeaderRejected() {
    std::vector<uint8_t> shortExt;
    pushBE32(shortExt, 1);
    pushFourCC(shortExt, "ftyp");
    shortExt.insert(shortExt.end(), 4, 0);
    const auto shortPath = writeTempFile("quantap_short_ext.m4a", shortExt);
    auto dec1 = quantap::file::alacBackend().open(shortPath.c_str(), false, false);
    std::filesystem::remove(shortPath);
    QUANTAP_NATIVE_EXPECT(dec1 == nullptr);

    std::vector<uint8_t> smallLargeSize;
    pushBE32(smallLargeSize, 1);
    pushFourCC(smallLargeSize, "ftyp");
    pushBE32(smallLargeSize, 0);
    pushBE32(smallLargeSize, 15);
    const auto smallPath = writeTempFile("quantap_small_large.m4a", smallLargeSize);
    auto dec2 = quantap::file::alacBackend().open(smallPath.c_str(), false, false);
    std::filesystem::remove(smallPath);
    QUANTAP_NATIVE_EXPECT(dec2 == nullptr);
}

void testConcurrentLoopQuiesceSeekAndReconfigure() {
    constexpr uint32_t kFrames = 44100;
    std::vector<uint8_t> pcm(kFrames * 4, 0);
    const auto path = writeTempFile("quantap_quiesce.wav", makeSimpleWAV(pcm));

    LockFreePCMRingBuffer ingress(65536);
    quantap::file::FilePlaybackFeeder feeder;
    quantap::file::FileFeederTarget target{};
    target.ingressRing = &ingress;
    QUANTAP_NATIVE_EXPECT(feeder.start(path.c_str(), nullptr, target));

    std::atomic<bool> done{false};
    std::thread seeker([&] {
        for (uint64_t i = 0; i < 12; ++i) {
            (void)feeder.seek(i * 1000, [] {});
        }
        done.store(true, std::memory_order_release);
    });
    std::thread reconfigurer([&] {
        for (int i = 0; i < 12; ++i) {
            (void)feeder.reconfigure([&ingress](const quantap::file::AudioFileInfo&, quantap::file::FileFeederTarget* next) {
                next->ingressRing = &ingress;
                return true;
            });
        }
    });
    seeker.join();
    reconfigurer.join();
    QUANTAP_NATIVE_EXPECT(done.load(std::memory_order_acquire));
    feeder.stop();
    std::filesystem::remove(path);
}

void testEnsureNextDoPModeSkipsPCMReopenAndClearsStuckDoP() {
    using namespace quantap::file;

    static int gPCMOpenCount = 0;
    class CountingPCMDecoder final : public AudioDecoder {
      public:
        CountingPCMDecoder() {
            mInfo.sampleRate = 48000;
            mInfo.bitsPerSample = 24;
            mInfo.channels = 2;
            mInfo.totalFrames = 64;
            std::strncpy(mInfo.codec, "FLAC", sizeof(mInfo.codec) - 1);
            mInfo.isDoP = false;
        }
        const AudioFileInfo& info() const override { return mInfo; }
        const AudioFileMetadata& metadata() const override { return mMeta; }
        uint64_t readFramesS32(int32_t*, uint64_t) override { return 0; }
        bool seekToFrame(uint64_t) override { return true; }
        uint64_t currentFrame() const override { return 0; }

      private:
        AudioFileInfo mInfo{};
        AudioFileMetadata mMeta{};
    };
    class StuckDoPDecoder final : public AudioDecoder {
      public:
        StuckDoPDecoder() {
            mInfo.sampleRate = 176400;
            mInfo.bitsPerSample = 24;
            mInfo.channels = 2;
            mInfo.totalFrames = 64;
            std::strncpy(mInfo.codec, "DSD64", sizeof(mInfo.codec) - 1);
            mInfo.isDoP = true;
        }
        const AudioFileInfo& info() const override { return mInfo; }
        const AudioFileMetadata& metadata() const override { return mMeta; }
        uint64_t readFramesS32(int32_t*, uint64_t) override { return 0; }
        bool seekToFrame(uint64_t) override { return true; }
        uint64_t currentFrame() const override { return 0; }

      private:
        AudioFileInfo mInfo{};
        AudioFileMetadata mMeta{};
    };

    AudioDecoderBackend pcmBackend{};
    pcmBackend.name = "counting-pcm";
    pcmBackend.supportsExtension = [](const char* ext) { return ext != nullptr && std::strcmp(ext, "qcntpcm") == 0; };
    pcmBackend.open = [](const char*, bool, bool) -> std::unique_ptr<AudioDecoder> {
        gPCMOpenCount += 1;
        return std::make_unique<CountingPCMDecoder>();
    };
    AudioDecoderBackend stuckBackend{};
    stuckBackend.name = "stuck-dop";
    stuckBackend.supportsExtension = [](const char* ext) { return ext != nullptr && std::strcmp(ext, "qstuckdop") == 0; };
    stuckBackend.open = [](const char*, bool, bool) -> std::unique_ptr<AudioDecoder> {
        return std::make_unique<StuckDoPDecoder>();
    };
    AudioDecoderRegistry::registerBackend(pcmBackend);
    AudioDecoderRegistry::registerBackend(stuckBackend);

    gPCMOpenCount = 0;
    GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open("a.qcntpcm", false, false));
    QUANTAP_NATIVE_EXPECT(stream.setNext("b.qcntpcm", false, false));
    QUANTAP_NATIVE_EXPECT_EQ(gPCMOpenCount, 2);
    // Non-DSD PCM mNext must not be reopened when dopEnabled == true.
    QUANTAP_NATIVE_EXPECT(stream.ensureNextDoPMode(true));
    QUANTAP_NATIVE_EXPECT_EQ(gPCMOpenCount, 2);
    QUANTAP_NATIVE_EXPECT(stream.hasNext());

    // When dopEnabled == false and reopen still yields isDoP == true, mNext must be cleared and return false.
    QUANTAP_NATIVE_EXPECT(stream.setNext("c.qstuckdop", false, true));
    QUANTAP_NATIVE_EXPECT(stream.hasNext());
    QUANTAP_NATIVE_EXPECT(!stream.ensureNextDoPMode(false));
    QUANTAP_NATIVE_EXPECT(!stream.hasNext());

    AudioDecoderRegistry::resetToDefaults();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(FileDecoderCorruptionAndSeekTests) {
    testDuplicateWAVFmtRejected();
    testDuplicateAIFFCommRejected();
    testChunkedWAVReadAbove16384Frames();
    testTruncatedFLACDoesNotCrash();
    testALACExtendedBoxHeaderRejected();
    testConcurrentLoopQuiesceSeekAndReconfigure();
    testEnsureNextDoPModeSkipsPCMReopenAndClearsStuckDoP();
}
