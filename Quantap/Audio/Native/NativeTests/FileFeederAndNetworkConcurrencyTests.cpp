#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "FilePlaybackFeeder.hpp"
#include "InterpolatorDSP.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapPCMWord.hpp"
#include "SharedMeterBufferBridge.h"
#include "UPnPDMRRendererInternal.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using quantap::file::AudioDecoder;
using quantap::file::AudioDecoderBackend;
using quantap::file::AudioDecoderRegistry;
using quantap::file::AudioFileInfo;
using quantap::file::AudioFileMetadata;
using quantap::file::FileFeederTarget;
using quantap::file::FilePlaybackFeeder;

constexpr int32_t kPreSeekSample = 0x11110000;
constexpr int32_t kPostSeekSample = 0x22220000;

class MockFileFeederDecoder final : public AudioDecoder {
  public:
    MockFileFeederDecoder(uint32_t rate, uint16_t bits, uint64_t totalFrames, bool seekSentinel)
        : mTotalFrames(totalFrames), mSeekSentinel(seekSentinel) {
        mInfo.sampleRate = rate;
        mInfo.bitsPerSample = bits;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mTotalFrames) {
            return 0;
        }
        const uint64_t n = std::min(frames, mTotalFrames - mFrame);
        for (uint64_t f = 0; f < n; ++f) {
            const uint64_t pos = mFrame + f;
            const int32_t v = mSeekSentinel ? (pos >= mTotalFrames / 2 ? kPostSeekSample : kPreSeekSample) : 0x05000000;
            outInterleaved[f * 2 + 0] = v;
            outInterleaved[f * 2 + 1] = v;
        }
        mFrame += n;
        return n;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mTotalFrames) {
            return false;
        }
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mTotalFrames = 0;
    uint64_t mFrame = 0;
    bool mSeekSentinel = false;
};

bool supportsMockFeederExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qmockfeeder") == 0;
}

std::unique_ptr<AudioDecoder> openMockFeederDecoder(const char* path, bool, bool) {
    if (path == nullptr) {
        return nullptr;
    }
    const std::string p(path);
    if (p.find("seek") != std::string::npos) {
        return std::make_unique<MockFileFeederDecoder>(48000, 32, 4096, true);
    }
    if (p.find("next96") != std::string::npos) {
        return std::make_unique<MockFileFeederDecoder>(96000, 24, 4096, false);
    }
    return std::make_unique<MockFileFeederDecoder>(44100, 32, 16384, false);
}

bool supportsRegExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qregtest") == 0;
}

std::unique_ptr<AudioDecoder> openRegMock(const char*, bool, bool) {
    return std::make_unique<MockFileFeederDecoder>(44100, 16, 64, false);
}

struct TempFileGuard {
    std::string path;
    ~TempFileGuard() {
        if (!path.empty()) {
            std::remove(path.c_str());
        }
    }
};

std::string makeTempPath(const char* tag, const char* ext) {
    return "/tmp/quantap_feeder_test_" + std::to_string(getpid()) + "_" + tag + "." + ext;
}

void writeLE16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void writeLE32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void writeBE16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeBE32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeBytes(std::vector<uint8_t>& buf, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    buf.insert(buf.end(), p, p + n);
}

void writeFile(const std::string& path, const std::vector<uint8_t>& data) {
    FILE* fp = std::fopen(path.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(fp != nullptr);
    if (fp != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(std::fwrite(data.data(), 1, data.size(), fp), data.size());
        std::fclose(fp);
    }
}

void writeTestWAV(const std::string& path, uint16_t bits, bool isFloat, const std::vector<int32_t>& samples) {
    const uint16_t ch = 2;
    const uint16_t bps = bits / 8;
    const uint16_t blockAlign = ch * bps;
    const uint32_t sr = 48000;
    std::vector<uint8_t> pcm;
    for (int32_t s : samples) {
        if (isFloat && bps == 4) {
            const float f = static_cast<float>(static_cast<double>(s) / 2147483647.0);
            uint32_t bits32 = 0;
            std::memcpy(&bits32, &f, 4);
            writeLE32(pcm, bits32);
        } else if (bps == 2) {
            writeLE16(pcm, static_cast<uint16_t>(static_cast<uint32_t>(s) >> 16));
        } else if (bps == 3) {
            const uint32_t u = static_cast<uint32_t>(s) >> 8;
            pcm.push_back(static_cast<uint8_t>(u & 0xFF));
            pcm.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
            pcm.push_back(static_cast<uint8_t>((u >> 16) & 0xFF));
        } else if (bps == 4) {
            writeLE32(pcm, static_cast<uint32_t>(s));
        }
    }
    std::vector<uint8_t> wav;
    writeBytes(wav, "RIFF", 4);
    writeLE32(wav, static_cast<uint32_t>(36 + pcm.size()));
    writeBytes(wav, "WAVE", 4);
    writeBytes(wav, "fmt ", 4);
    writeLE32(wav, 16);
    writeLE16(wav, isFloat ? 3 : 1);
    writeLE16(wav, ch);
    writeLE32(wav, sr);
    writeLE32(wav, sr * blockAlign);
    writeLE16(wav, blockAlign);
    writeLE16(wav, bits);
    writeBytes(wav, "data", 4);
    writeLE32(wav, static_cast<uint32_t>(pcm.size()));
    writeBytes(wav, pcm.data(), pcm.size());
    writeFile(path, wav);
}

void writeTestAIFF(const std::string& path, uint16_t bits, bool isFloat, const std::vector<int32_t>& samples) {
    const uint16_t ch = 2;
    const uint16_t bps = bits / 8;
    const uint32_t numFrames = static_cast<uint32_t>(samples.size() / ch);
    // IEEE 80-bit extended representation of 48000.0 Hz.
    const uint8_t sr80[10] = {0x40, 0x0E, 0xBB, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    std::vector<uint8_t> pcm;
    for (int32_t s : samples) {
        if (isFloat && bps == 4) {
            const float f = static_cast<float>(static_cast<double>(s) / 2147483647.0);
            uint32_t bits32 = 0;
            std::memcpy(&bits32, &f, 4);
            writeBE32(pcm, bits32);
        } else if (bps == 2) {
            writeBE16(pcm, static_cast<uint16_t>(static_cast<uint32_t>(s) >> 16));
        } else if (bps == 3) {
            const uint32_t u = static_cast<uint32_t>(s) >> 8;
            pcm.push_back(static_cast<uint8_t>((u >> 16) & 0xFF));
            pcm.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
            pcm.push_back(static_cast<uint8_t>(u & 0xFF));
        } else if (bps == 4) {
            writeBE32(pcm, static_cast<uint32_t>(s));
        }
    }
    const uint32_t commSize = isFloat ? 22 : 18;
    const uint32_t ssndSize = static_cast<uint32_t>(8 + pcm.size());
    std::vector<uint8_t> aiff;
    writeBytes(aiff, "FORM", 4);
    writeBE32(aiff, 4 + 8 + commSize + 8 + ssndSize);
    writeBytes(aiff, isFloat ? "AIFC" : "AIFF", 4);
    writeBytes(aiff, "COMM", 4);
    writeBE32(aiff, commSize);
    writeBE16(aiff, ch);
    writeBE32(aiff, numFrames);
    writeBE16(aiff, bits);
    writeBytes(aiff, sr80, 10);
    if (isFloat) {
        writeBytes(aiff, "fl32", 4);
    }
    writeBytes(aiff, "SSND", 4);
    writeBE32(aiff, ssndSize);
    writeBE32(aiff, 0);
    writeBE32(aiff, 0);
    writeBytes(aiff, pcm.data(), pcm.size());
    writeFile(path, aiff);
}

void testFilePlaybackFeederBlockedRingAdvance() {
    AudioDecoderRegistry::resetToDefaults();
    AudioDecoderRegistry::registerBackend(AudioDecoderBackend{"mockfeeder", supportsMockFeederExt, openMockFeederDecoder});

    for (int mode = 0; mode < 2; ++mode) {
        const bool useIngress = (mode == 0);
        LockFreePCMRingBuffer ring(4096);
        FileFeederTarget target{};
        if (useIngress) {
            target.ingressRing = &ring;
            target.waitForDrainBeforeEOF = true;
            target.dspBlockFrames = 128;
            target.dspLeadFrames = 64;
        } else {
            target.egressRing = &ring;
            target.outBytesPerSample = 4;
        }
        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT(feeder.start("main.qmockfeeder", "next96.qmockfeeder", target));

        // Let the feeder fill the ring and block in its write/drain loop.
        std::this_thread::sleep_for(std::chrono::milliseconds(30));

        const auto t0 = std::chrono::steady_clock::now();
        const bool advanced = feeder.advanceAfterFormatSwitch(nullptr);
        const auto elapsedMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        QUANTAP_NATIVE_EXPECT(advanced);
        QUANTAP_NATIVE_EXPECT(elapsedMs < 500);
        QUANTAP_NATIVE_EXPECT(!feeder.advanceAfterFormatSwitch(nullptr));
        feeder.stop();
    }

    AudioDecoderRegistry::resetToDefaults();
}

void testFilePlaybackFeederSeekFlushRace() {
    AudioDecoderRegistry::resetToDefaults();
    AudioDecoderRegistry::registerBackend(AudioDecoderBackend{"mockfeeder", supportsMockFeederExt, openMockFeederDecoder});

    LockFreePCMRingBuffer ring(65536);
    FileFeederTarget target{};
    target.egressRing = &ring;
    target.outBytesPerSample = 4;

    for (int iter = 0; iter < 30; ++iter) {
        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT(feeder.start("seek.qmockfeeder", nullptr, target));
        // Let pre-seek frames enter the ring before seeking.
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const bool ok = feeder.seek(2048, [&] { ring.wipe(); });
        QUANTAP_NATIVE_EXPECT(ok);

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        feeder.stop();

        const size_t avail = ring.availableBytes();
        if (avail >= 8) {
            std::vector<int32_t> buf(avail / sizeof(int32_t));
            const size_t got = ring.read(buf.data(), buf.size() * sizeof(int32_t));
            const size_t count = got / sizeof(int32_t);
            for (size_t i = 0; i < count; ++i) {
                QUANTAP_NATIVE_EXPECT_EQ(buf[i], kPostSeekSample);
            }
        }
        ring.wipe();
    }

    AudioDecoderRegistry::resetToDefaults();
}

void testAudioDecoderRegistryConcurrency() {
    AudioDecoderRegistry::resetToDefaults();
    std::atomic<bool> stop{false};

    std::thread writer([&] {
        const AudioDecoderBackend backend{"regtest", supportsRegExt, openRegMock};
        for (int i = 0; i < 400; ++i) {
            AudioDecoderRegistry::registerBackend(backend);
            if ((i & 7) == 0) {
                AudioDecoderRegistry::resetToDefaults();
            }
        }
        stop.store(true, std::memory_order_release);
    });

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int t = 0; t < 3; ++t) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_acquire)) {
                (void)AudioDecoderRegistry::supportsPath("track.qregtest");
                auto dec = AudioDecoderRegistry::openFile("track.qregtest", false, false);
                if (dec) {
                    QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 44100u);
                }
            }
        });
    }

    writer.join();
    for (auto& r : readers) {
        r.join();
    }
    AudioDecoderRegistry::resetToDefaults();
}

void testVUMeterStoreResetUnderContention() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QUANTAP_NATIVE_EXPECT(store != nullptr);

    std::atomic<bool> running{true};
    std::thread reader([&] {
        QuantapVUMeterFrame out{};
        while (running.load(std::memory_order_acquire)) {
            quantap_vu_meter_store_take_display(store, &out);
        }
    });

    QuantapVUMeterFrame loud = quantap_vu_meter_frame_silent();
    loud.tap = QuantapVUMeterLane{0.9f, 0.8f, 0.9f, 0.8f};
    loud.dsp = QuantapVUMeterLane{0.7f, 0.6f, 0.7f, 0.6f};
    QuantapDelayFrameSnap busyDelay{12345, 1, 50, 1};

    for (int i = 0; i < 500; ++i) {
        quantap_vu_meter_store_publish(store, &loud);
        quantap_vu_meter_store_publish_delay(store, &busyDelay);
        quantap_vu_meter_store_reset(store);
    }

    running.store(false, std::memory_order_release);
    reader.join();

    // Final reset after reader stops verifies store is completely silent/idle with no stale armed peaks.
    quantap_vu_meter_store_publish(store, &loud);
    quantap_vu_meter_store_publish_delay(store, &busyDelay);
    quantap_vu_meter_store_reset(store);

    QuantapVUMeterFrame snap{};
    QuantapVUMeterFrame disp{};
    QuantapDelayFrameSnap delay{};
    quantap_vu_meter_store_snapshot(store, &snap);
    quantap_vu_meter_store_take_display(store, &disp);
    quantap_vu_meter_store_snapshot_delay(store, &delay);
    QUANTAP_NATIVE_EXPECT_EQ(snap.tap.l, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(snap.dsp.r, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(disp.tap.l, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(disp.tap.holdR, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(delay.dspOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(delay.tapFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(delay.compareFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(delay.multiplier, 0);

    quantap_vu_meter_store_destroy(store);
}

int testStreamPortCallback(int kind, const QuantapDMREvent*, void*) {
    return kind == quantapDMREventStreamPort ? 8080 : 0;
}

void testDMRURICheckLocalHostname() {
    char host[256] = {};
    if (gethostname(host, sizeof(host)) != 0 || host[0] == '\0') {
        return;
    }
    host[sizeof(host) - 1] = '\0';
    const std::string hostStr(host);
    const bool hasLocal = hostStr.size() > 6 && hostStr.compare(hostStr.size() - 6, 6, ".local") == 0;
    const std::string localForm = hasLocal ? hostStr : (hostStr + ".local");
    const std::string bareForm = hasLocal ? hostStr.substr(0, hostStr.size() - 6) : hostStr;

    QuantapDMRState state;
    state.eventFn = testStreamPortCallback;

    for (const std::string& h : {hostStr, localForm, bareForm}) {
        const std::string uri = "http://" + h + ":8080/stream.wav";
        quantap_dmr::URIParts parts{};
        std::string path;
        int port = 0;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_stream_uri_allows("http", h.c_str(), 1, 8080, "192.168.1.2", 8080), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::uriCheck(&state, uri, "192.168.1.2", &parts, &path, &port), 0);
        QUANTAP_NATIVE_EXPECT(parts.host == "127.0.0.1");
        QUANTAP_NATIVE_EXPECT_EQ(port, 8080);
        QUANTAP_NATIVE_EXPECT(path == "/stream.wav");
    }
}

void testPCMFileDecoderFormatsAndSeek() {
    const std::vector<int32_t> samples = {
        0x10000000,
        -0x20000000,
        0x30400000,
        -0x40500000,
        0x50607000,
        -0x60708000,
        0x70000000,
        -0x70000000,
    };

    const struct FormatCase {
        const char* tag;
        const char* ext;
        uint16_t bits;
        bool isFloat;
        bool isAIFF;
    } cases[] = {
        {"wav16", "wav", 16, false, false},
        {"wav24", "wav", 24, false, false},
        {"wav32", "wav", 32, false, false},
        {"wavf32", "wav", 32, true, false},
        {"aiff16", "aiff", 16, false, true},
        {"aiff24", "aiff", 24, false, true},
        {"aiff32", "aiff", 32, false, true},
        {"aifc_f32", "aifc", 32, true, true},
    };

    for (const auto& c : cases) {
        TempFileGuard guard{makeTempPath(c.tag, c.ext)};
        if (c.isAIFF) {
            writeTestAIFF(guard.path, c.bits, c.isFloat, samples);
        } else {
            writeTestWAV(guard.path, c.bits, c.isFloat, samples);
        }
        auto dec = AudioDecoderRegistry::openFile(guard.path.c_str(), false, false);
        QUANTAP_NATIVE_EXPECT(dec != nullptr);
        if (!dec) {
            continue;
        }
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 48000u);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().bitsPerSample, c.bits);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().channels, 2u);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().totalFrames, 4u);

        std::vector<int32_t> out(samples.size(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(out.data(), 4), 4u);
        const int32_t tol = c.bits == 16 ? 0x00010000 : (c.bits == 24 ? 0x00000100 : (c.isFloat ? 1024 : 0));
        for (size_t i = 0; i < samples.size(); ++i) {
            const int64_t diff = std::llabs(static_cast<int64_t>(out[i]) - static_cast<int64_t>(samples[i]));
            QUANTAP_NATIVE_EXPECT(diff <= tol);
        }

        QUANTAP_NATIVE_EXPECT(dec->seekToFrame(2));
        QUANTAP_NATIVE_EXPECT_EQ(dec->currentFrame(), 2u);
        std::vector<int32_t> tail(4, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(tail.data(), 2), 2u);
        for (size_t i = 0; i < 4; ++i) {
            const int64_t diff = std::llabs(static_cast<int64_t>(tail[i]) - static_cast<int64_t>(samples[4 + i]));
            QUANTAP_NATIVE_EXPECT(diff <= tol);
        }
    }
}

void testSwapSampleEndianness() {
    uint8_t b2[] = {0x12, 0x34, 0xAB, 0xCD};
    quantap::pcm::swapSampleEndianness(b2, sizeof(b2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(b2[0], 0x34);
    QUANTAP_NATIVE_EXPECT_EQ(b2[1], 0x12);
    QUANTAP_NATIVE_EXPECT_EQ(b2[2], 0xCD);
    QUANTAP_NATIVE_EXPECT_EQ(b2[3], 0xAB);

    uint8_t b3[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    quantap::pcm::swapSampleEndianness(b3, sizeof(b3), 3);
    QUANTAP_NATIVE_EXPECT_EQ(b3[0], 0x03);
    QUANTAP_NATIVE_EXPECT_EQ(b3[1], 0x02);
    QUANTAP_NATIVE_EXPECT_EQ(b3[2], 0x01);
    QUANTAP_NATIVE_EXPECT_EQ(b3[3], 0x06);
    QUANTAP_NATIVE_EXPECT_EQ(b3[4], 0x05);
    QUANTAP_NATIVE_EXPECT_EQ(b3[5], 0x04);

    uint8_t b4[] = {0x11, 0x22, 0x33, 0x44};
    quantap::pcm::swapSampleEndianness(b4, sizeof(b4), 4);
    QUANTAP_NATIVE_EXPECT_EQ(b4[0], 0x44);
    QUANTAP_NATIVE_EXPECT_EQ(b4[1], 0x33);
    QUANTAP_NATIVE_EXPECT_EQ(b4[2], 0x22);
    QUANTAP_NATIVE_EXPECT_EQ(b4[3], 0x11);

    quantap::pcm::swapSampleEndianness(nullptr, 4, 2);
    quantap::pcm::swapSampleEndianness(b4, 0, 4);
}

void testInterpolatorDSPDualNullPrimaryBank() {
    constexpr int kBlock = 64;
    constexpr int kMult = 2;
    InterpolatorDSP dsp(16, kBlock, kMult);
    std::vector<double> kernelB(16, 0.0);
    kernelB[0] = 1.0;
    kernelB[1] = 0.5;
    QUANTAP_NATIVE_EXPECT(dsp.loadSecondKernel(kernelB.data(), static_cast<int>(kernelB.size())));

    std::vector<double> in(kBlock, 0.0);
    in[0] = 1.0;
    in[10] = -0.25;
    std::vector<double> outA(kBlock * kMult, 999.0);
    std::vector<double> outB(kBlock * kMult, 0.0);
    dsp.processDual(in.data(), outA.data(), outB.data());

    for (double v : outA) {
        QUANTAP_NATIVE_EXPECT_DBL(v, 0.0);
    }
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outB[0], 1.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outB[1], 0.5, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outB[20], -0.25, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outB[21], -0.125, 1e-9);
}

} // namespace

QUANTAP_NATIVE_TEST(FileFeederAndNetworkConcurrencyTests) {
    const int start = quantap::native_test::failureCount();
    testFilePlaybackFeederBlockedRingAdvance();
    testFilePlaybackFeederSeekFlushRace();
    testAudioDecoderRegistryConcurrency();
    testVUMeterStoreResetUnderContention();
    testDMRURICheckLocalHostname();
    testPCMFileDecoderFormatsAndSeek();
    testSwapSampleEndianness();
    testInterpolatorDSPDualNullPrimaryBank();
    return quantap::native_test::failureCount() - start;
}
