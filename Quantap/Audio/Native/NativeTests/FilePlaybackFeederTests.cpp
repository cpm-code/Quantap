#include "AudioDecoder.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "FileDecoderBridge.h"
#include "FilePlaybackBridge.h"
#include "FilePlaybackFeeder.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "SourceToSinkInternal.hpp"
#include "TapPathTestSupport.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using quantap::file::AudioDecoder;
using quantap::file::AudioDecoderBackend;
using quantap::file::AudioDecoderRegistry;
using quantap::file::AudioFileInfo;
using quantap::file::AudioFileMetadata;
using quantap::file::FileFeederStatus;
using quantap::file::FileFeederTarget;
using quantap::file::FilePlaybackFeeder;

struct MockSpec {
    uint32_t sampleRate = 48000;
    uint16_t bitsPerSample = 24;
    uint16_t channels = 2;
    uint64_t totalFrames = 256;
    int32_t fillValue = 0x12345600;
};

class MockDecoder final : public AudioDecoder {
  public:
    explicit MockDecoder(const MockSpec& spec, const std::string& label, bool loadCover) {
        mInfo.sampleRate = spec.sampleRate;
        mInfo.bitsPerSample = spec.bitsPerSample;
        mInfo.channels = spec.channels;
        mInfo.totalFrames = spec.totalFrames;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
        mMeta.title = label;
        mMeta.artist = "Test Artist";
        mMeta.album = "Test Album";
        mMeta.trackNumber = 1;
        mMeta.trackTotal = 2;
        if (loadCover) {
            mMeta.coverMime = "image/png";
            mMeta.coverBytes = {1, 2, 3, 4};
        }
        mFillValue = spec.fillValue;
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t avail = mInfo.totalFrames - mFrame;
        const uint64_t toRead = std::min(avail, frames);
        for (uint64_t f = 0; f < toRead; ++f) {
            for (uint16_t c = 0; c < mInfo.channels; ++c) {
                outInterleaved[f * mInfo.channels + c] = mFillValue + static_cast<int32_t>(c);
            }
        }
        mFrame += toRead;
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) {
            return false;
        }
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
    int32_t mFillValue = 0;
};

bool supportsMockExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qpcmtest") == 0;
}

std::unique_ptr<AudioDecoder> openMockPath(const char* path, bool, bool loadCover) {
    if (path == nullptr) {
        return nullptr;
    }
    const std::string p(path);
    MockSpec spec{};
    if (p.find("mono16") != std::string::npos) {
        spec.sampleRate = 44100;
        spec.bitsPerSample = 16;
        spec.channels = 1;
        spec.totalFrames = 128;
        spec.fillValue = 0x20000000;
    } else if (p.find("s24_a") != std::string::npos) {
        spec.sampleRate = 48000;
        spec.bitsPerSample = 24;
        spec.channels = 2;
        spec.totalFrames = 128;
        spec.fillValue = 0x10000000;
    } else if (p.find("s24_b") != std::string::npos) {
        spec.sampleRate = 48000;
        spec.bitsPerSample = 24;
        spec.channels = 2;
        spec.totalFrames = 128;
        spec.fillValue = 0x30000000;
    } else if (p.find("s96_32") != std::string::npos) {
        spec.sampleRate = 96000;
        spec.bitsPerSample = 32;
        spec.channels = 2;
        spec.totalFrames = 64;
        spec.fillValue = 0x40000000;
    } else if (p.find("s44_24") != std::string::npos) {
        spec.sampleRate = 44100;
        spec.bitsPerSample = 24;
        spec.channels = 2;
        spec.totalFrames = 32768;
        spec.fillValue = 0x20000000;
    } else {
        return nullptr;
    }
    return std::make_unique<MockDecoder>(spec, p, loadCover);
}

void ensureMockRegistered() {
    static std::atomic<bool> registered{false};
    bool expected = false;
    if (registered.compare_exchange_strong(expected, true)) {
        AudioDecoderBackend backend{};
        backend.name = "mock-qpcm";
        backend.supportsExtension = supportsMockExt;
        backend.open = openMockPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
}

bool waitUntil(const std::function<bool()>& pred, int timeoutMs = 1000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederPackStereo) {
    const int32_t samples[4] = {0x12345678, -0x12345600, 0x007F0000, 0x00010000};
    uint8_t out16[8]{};
    FilePlaybackFeeder::packStereoS32ToLE(samples, 2, 2, out16);
    QUANTAP_NATIVE_EXPECT_EQ(out16[0], 0x34);
    QUANTAP_NATIVE_EXPECT_EQ(out16[1], 0x12);

    uint8_t out24[12]{};
    FilePlaybackFeeder::packStereoS32ToLE(samples, 2, 3, out24);
    QUANTAP_NATIVE_EXPECT_EQ(out24[0], 0x56);
    QUANTAP_NATIVE_EXPECT_EQ(out24[1], 0x34);
    QUANTAP_NATIVE_EXPECT_EQ(out24[2], 0x12);

    uint8_t out32[16]{};
    FilePlaybackFeeder::packStereoS32ToLE(samples, 2, 4, out32);
    int32_t roundTrip = 0;
    std::memcpy(&roundTrip, out32, 4);
    QUANTAP_NATIVE_EXPECT_EQ(roundTrip, samples[0]);

    // Half-away-from-zero rounding (zero DC bias) and saturation clamp.
    const int32_t roundSamples[4] = {0x12348000, -0x12348000, 0x7FFF8000, 0x12345680};
    uint8_t r16[8]{};
    FilePlaybackFeeder::packStereoS32ToLE(roundSamples, 2, 2, r16);
    int16_t s16[4]{};
    std::memcpy(s16, r16, sizeof(s16));
    QUANTAP_NATIVE_EXPECT_EQ(s16[0], 0x1235);
    QUANTAP_NATIVE_EXPECT_EQ(s16[1], -0x1235);
    QUANTAP_NATIVE_EXPECT_EQ(s16[2], 0x7FFF);

    uint8_t r24[12]{};
    FilePlaybackFeeder::packStereoS32ToLE(roundSamples, 2, 3, r24);
    QUANTAP_NATIVE_EXPECT_EQ(r24[9], 0x57);
    QUANTAP_NATIVE_EXPECT_EQ(r24[10], 0x34);
    QUANTAP_NATIVE_EXPECT_EQ(r24[11], 0x12);
}

QUANTAP_NATIVE_TEST_VOID(testFileProbeMetadataAndGaplessFeeder) {
    ensureMockRegistered();

    QuantapAudioFileInfo info{};
    QuantapAudioFileMetadata meta{};
    uint8_t cover[16]{};
    QuantapAudioFileMetadata metaNoCover{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_probe_metadata("s24_a.qpcmtest", &info, &metaNoCover, nullptr, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(metaNoCover.coverByteCount, 0u);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_probe_metadata("s24_a.qpcmtest", &info, &meta, cover, sizeof(cover), 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.sampleRate, 48000u);
    QUANTAP_NATIVE_EXPECT_EQ(info.bitsPerSample, 24u);
    QUANTAP_NATIVE_EXPECT_EQ(meta.coverByteCount, 4u);
    QUANTAP_NATIVE_EXPECT_EQ(cover[0], 1u);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(meta.artist, "Test Artist"), 0);

    LockFreePCMRingBuffer ingress(65536);
    std::atomic<int> kickCount{0};
    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.onIngressWrite = [&kickCount](void*) { kickCount.fetch_add(1, std::memory_order_relaxed); };

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s24_a.qpcmtest", "s24_b.qpcmtest", target, nullptr), true);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.transitionGen >= 1 && st.reachedEOF;
                             }),
                             true);
    QUANTAP_NATIVE_EXPECT_EQ(kickCount.load() >= 1, true);
    QUANTAP_NATIVE_EXPECT_EQ(ingress.availableBytes(), static_cast<size_t>(256 * 8));

    float pL = 0.0f;
    float pR = 0.0f;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.takePeaks(&pL, &pR), true);
    QUANTAP_NATIVE_EXPECT_EQ(pL > 0.0f && pR > 0.0f, true);

    bool flushed = false;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.seek(0, [&] {
        ingress.wipe();
        flushed = true;
    }),
                             true);
    QUANTAP_NATIVE_EXPECT_EQ(flushed, true);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.reachedEOF;
                             }),
                             true);
    feeder.stop();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederMonoAndFormatSwitch) {
    ensureMockRegistered();

    LockFreePCMRingBuffer egress(65536);
    std::atomic<int> teeCalls{0};
    FileFeederTarget target{};
    target.egressRing = &egress;
    target.outBytesPerSample = 2;
    target.onEgressWrite = [&teeCalls](void*, const void*, int, int, int) { teeCalls.fetch_add(1, std::memory_order_relaxed); };

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("mono16.qpcmtest", "s96_32.qpcmtest", target, nullptr), true);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.formatSwitchPending;
                             }),
                             true);
    QUANTAP_NATIVE_EXPECT_EQ(egress.availableBytes(), static_cast<size_t>(128 * 4));
    QUANTAP_NATIVE_EXPECT_EQ(teeCalls.load() >= 1, true);

    int16_t frame[2]{};
    QUANTAP_NATIVE_EXPECT_EQ(egress.read(frame, sizeof(frame)), sizeof(frame));
    QUANTAP_NATIVE_EXPECT_EQ(frame[0], frame[1]);

    bool retargeted = false;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.advanceAfterFormatSwitch([&](const AudioFileInfo& nextInfo, FileFeederTarget* nextTarget) {
        retargeted = (nextInfo.sampleRate == 96000 && nextInfo.bitsPerSample == 32);
        nextTarget->outBytesPerSample = 4;
        return true;
    }),
                             true);
    QUANTAP_NATIVE_EXPECT_EQ(retargeted, true);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.reachedEOF && st.sampleRate == 96000;
                             }),
                             true);
    feeder.stop();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederDSPBackpressureClearsBlockAndRespectsCeiling) {
    ensureMockRegistered();

    struct Case {
        int32_t blockIn;
        int32_t mult;
        size_t dspLead;
        size_t egressCeilingFrames;
    };
    const Case cases[] = {
        {4096, 16, 10240, 221184},
        {4096, 8, 10240, 110592},
        {512, 16, 10240, 45056},
    };
    for (const auto& c : cases) {
        const size_t blockOut = static_cast<size_t>(c.blockIn) * static_cast<size_t>(c.mult);
        const size_t safeEgressFrames =
            c.egressCeilingFrames > blockOut * 2
                ? (c.egressCeilingFrames - blockOut * 2)
                : (c.egressCeilingFrames > blockOut ? (c.egressCeilingFrames - blockOut) : (c.egressCeilingFrames / 2));

        // 1. Startup (empty egress): feeder must clear dspLead + blockIn so DSPRun never deadlocks.
        {
            LockFreePCMRingBuffer ingress(2 * 1024 * 1024);
            LockFreePCMRingBuffer egress(2 * 1024 * 1024);
            FileFeederTarget target{};
            target.ingressRing = &ingress;
            target.egressRing = &egress;
            target.outBytesPerSample = 4;
            target.dspMultiplier = c.mult;
            target.dspBlockFrames = c.blockIn;
            target.dspLeadFrames = c.dspLead;
            target.egressBytesPerFrame = 8;
            target.egressCeilingBytes = c.egressCeilingFrames * 8;
            target.minTargetFrames = c.dspLead + static_cast<size_t>(c.blockIn * 2);

            FilePlaybackFeeder feeder;
            QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);
            QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                         FileFeederStatus st{};
                                         feeder.copyStatus(&st);
                                         return st.reachedEOF || ingress.availableBytes() >= (c.dspLead + static_cast<size_t>(c.blockIn)) * 8;
                                     }),
                                     true);
            feeder.stop();
        }

        // 2. Full egress (>= safeEgressFrames): feeder must back off at dspLead instead of overflowing egressCeiling.
        {
            LockFreePCMRingBuffer ingress(2 * 1024 * 1024);
            LockFreePCMRingBuffer egress(2 * 1024 * 1024);
            std::vector<uint8_t> fill((safeEgressFrames + 64) * 8, 0);
            QUANTAP_NATIVE_EXPECT_EQ(egress.write(fill.data(), fill.size()), fill.size());

            FileFeederTarget target{};
            target.ingressRing = &ingress;
            target.egressRing = &egress;
            target.outBytesPerSample = 4;
            target.dspMultiplier = c.mult;
            target.dspBlockFrames = c.blockIn;
            target.dspLeadFrames = c.dspLead;
            target.egressBytesPerFrame = 8;
            target.egressCeilingBytes = c.egressCeilingFrames * 8;
            target.minTargetFrames = c.dspLead + static_cast<size_t>(c.blockIn * 2);

            FilePlaybackFeeder feeder;
            QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);
            QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] { return ingress.availableBytes() >= c.dspLead * 8; }), true);
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            QUANTAP_NATIVE_EXPECT(ingress.availableBytes() < (c.dspLead + static_cast<size_t>(c.blockIn)) * 8);
            feeder.stop();
        }
    }
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederDSPPacingPreventsEgressDropsAndHighSpeed) {
    ensureMockRegistered();

    constexpr int32_t kBlockIn = 4096;
    constexpr int32_t kMult = 16;
    constexpr size_t kDSPLead = 10240;
    constexpr size_t kEgressCeilingFrames = 221184;
    constexpr size_t kBlockOut = static_cast<size_t>(kBlockIn) * static_cast<size_t>(kMult);
    constexpr size_t kBpf = 8;

    LockFreePCMRingBuffer ingress(2 * 1024 * 1024);
    LockFreePCMRingBuffer egress(4 * 1024 * 1024);

    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.egressRing = &egress;
    target.waitForDrainBeforeEOF = true;
    target.outBytesPerSample = 4;
    target.dspMultiplier = kMult;
    target.dspBlockFrames = kBlockIn;
    target.dspLeadFrames = kDSPLead;
    target.egressBytesPerFrame = static_cast<int32_t>(kBpf);
    target.egressCeilingBytes = kEgressCeilingFrames * kBpf;
    target.minTargetFrames = kDSPLead + static_cast<size_t>(kBlockIn * 2);

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);

    std::atomic<bool> stopSim{false};
    std::atomic<uint64_t> dropCount{0};
    std::atomic<uint64_t> dspBlocks{0};

    // Simulated DSPRun: consumes kBlockIn when ingress >= kDSPLead + kBlockIn, writes kBlockOut via writeDropOldestGen.
    std::thread dspWorker([&] {
        std::vector<uint8_t> inBuf(static_cast<size_t>(kBlockIn) * kBpf);
        std::vector<uint8_t> outBuf(kBlockOut * kBpf, 0x5A);
        while (!stopSim.load(std::memory_order_acquire)) {
            if (ingress.availableBytes() >= (kDSPLead + static_cast<size_t>(kBlockIn)) * kBpf) {
                const size_t got = ingress.read(inBuf.data(), inBuf.size());
                if (got == inBuf.size()) {
                    // Simulate 1M-tap FFT convolution time where ingress has dropped to kDSPLead before egress is written.
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    bool dropped = false;
                    (void)egress.writeDropOldestGen(
                        outBuf.data(),
                        outBuf.size(),
                        static_cast<int>(kBpf),
                        static_cast<int>(kEgressCeilingFrames * kBpf),
                        1,
                        false,
                        &dropped,
                        nullptr);
                    if (dropped) {
                        dropCount.fetch_add(1, std::memory_order_relaxed);
                    }
                    dspBlocks.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    });

    // Simulated DAC: drains egress steadily in 4096-frame callbacks.
    uint64_t dacFrames = 0;
    std::vector<uint8_t> dacBuf(4096 * kBpf);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
    while (std::chrono::steady_clock::now() < deadline) {
        const size_t n = egress.read(dacBuf.data(), dacBuf.size());
        if (n > 0) {
            dacFrames += n / kBpf;
        }
        FileFeederStatus st{};
        feeder.copyStatus(&st);
        if (st.reachedEOF) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    stopSim.store(true, std::memory_order_release);
    dspWorker.join();
    feeder.stop();

    QUANTAP_NATIVE_EXPECT_EQ(dropCount.load(), 0u);
    // s44_24 has 32768 source frames = 8 full 4096-frame blocks -> at least 8 * 65536 = 524288 egress frames with 0 drops.
    QUANTAP_NATIVE_EXPECT(dspBlocks.load() >= 8u);
    QUANTAP_NATIVE_EXPECT_EQ(dacFrames, dspBlocks.load() * kBlockOut);
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederRemoteRendererNoLocalDACDSPOffAndOn) {
    ensureMockRegistered();

    // Case 1: usesLocalDAC == 0, DSP OFF — undrained egressRing must NEVER stall pacing against packRing + httpRing.
    {
        LockFreePCMRingBuffer undrainedEgress(32768);
        LockFreePCMRingBuffer packRing(65536);
        LockFreePCMRingBuffer httpRing(65536);

        FileFeederTarget target{};
        target.egressRing = &undrainedEgress;
        target.pacingRing = &packRing;
        target.secondaryPacingRing = &httpRing;
        target.egressDropOldest = true;
        target.outBytesPerSample = 3;
        target.minTargetFrames = 1024;
        target.onEgressWrite = [&packRing](void*, const void* data, int length, int bpf, int ceiling) {
            (void)packRing.writeDropOldest(data, static_cast<size_t>(length), bpf, ceiling);
        };

        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);

        size_t totalDrainedBytes = 0;
        std::vector<uint8_t> drainBuf(4096);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (std::chrono::steady_clock::now() < deadline) {
            const size_t n = packRing.read(drainBuf.data(), drainBuf.size());
            if (n > 0) {
                totalDrainedBytes += n;
            } else {
                FileFeederStatus st{};
                feeder.copyStatus(&st);
                if (st.reachedEOF) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        // s44_24 has 32768 frames * 6 bytes/frame = 196608 bytes (> 6x undrainedEgress capacity).
        QUANTAP_NATIVE_EXPECT_EQ(totalDrainedBytes, static_cast<size_t>(32768 * 6));
        feeder.stop();
    }

    // Case 2: usesLocalDAC == 0, DSP ON — undrained egressRing filled past ceiling must NOT stall when packRing/httpRing drain.
    {
        LockFreePCMRingBuffer ingress(512 * 1024);
        LockFreePCMRingBuffer undrainedEgress(2 * 1024 * 1024);
        LockFreePCMRingBuffer packRing(512 * 1024);
        LockFreePCMRingBuffer httpRing(512 * 1024);

        // Pre-fill undrainedEgress above ceiling to prove pacing ignores undrainedEgress when pacingRing is set.
        std::vector<uint8_t> junk(1024 * 1024, 0);
        QUANTAP_NATIVE_EXPECT_EQ(undrainedEgress.write(junk.data(), junk.size()), junk.size());

        FileFeederTarget target{};
        target.ingressRing = &ingress;
        target.egressRing = &undrainedEgress;
        target.pacingRing = &packRing;
        target.secondaryPacingRing = &httpRing;
        target.outBytesPerSample = 4;
        target.dspMultiplier = 4;
        target.dspBlockFrames = 512;
        target.dspLeadFrames = 2048;
        target.egressBytesPerFrame = 8;
        target.egressCeilingBytes = 65536;
        target.minTargetFrames = 4096;

        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);

        size_t totalIngressFrames = 0;
        std::vector<uint8_t> drainBuf(4096 * 8);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (std::chrono::steady_clock::now() < deadline) {
            const size_t n = ingress.read(drainBuf.data(), drainBuf.size());
            if (n > 0) {
                totalIngressFrames += n / 8u;
            } else {
                FileFeederStatus st{};
                feeder.copyStatus(&st);
                if (st.reachedEOF) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(totalIngressFrames, 32768u);
        feeder.stop();
    }
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederDrainsTailBeforeEOFAndTracksPlayedFrame) {
    ensureMockRegistered();

    LockFreePCMRingBuffer egress(65536);
    FileFeederTarget target{};
    target.egressRing = &egress;
    target.outBytesPerSample = 2;
    target.waitForDrainBeforeEOF = true;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("mono16.qpcmtest", nullptr, target, nullptr), true);

    // Wait until all 128 frames (512 bytes) are in egress; reachedEOF must stay false while ring is non-empty.
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] { return egress.availableBytes() == static_cast<size_t>(128 * 4); }), true);
    FileFeederStatus st{};
    feeder.copyStatus(&st);
    QUANTAP_NATIVE_EXPECT_EQ(st.reachedEOF, false);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 0u);

    // Drain half the ring -> currentFrame advances, still not EOF.
    std::vector<uint8_t> half(64 * 4);
    QUANTAP_NATIVE_EXPECT_EQ(egress.read(half.data(), half.size()), half.size());
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus cur{};
                                 feeder.copyStatus(&cur);
                                 return cur.currentFrame == 64u;
                             }),
                             true);
    feeder.copyStatus(&st);
    QUANTAP_NATIVE_EXPECT_EQ(st.reachedEOF, false);

    // Drain remainder -> reachedEOF flips true and currentFrame == totalFrames (128).
    QUANTAP_NATIVE_EXPECT_EQ(egress.read(half.data(), half.size()), half.size());
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus cur{};
                                 feeder.copyStatus(&cur);
                                 return cur.reachedEOF && cur.currentFrame == 128u;
                             }),
                             true);
    feeder.stop();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederConcurrentSeekStress) {
    ensureMockRegistered();

    LockFreePCMRingBuffer egress(65536);
    FileFeederTarget target{};
    target.egressRing = &egress;
    target.outBytesPerSample = 3;
    target.egressBytesPerFrame = 6;
    target.egressCeilingBytes = 32768;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, target, nullptr), true);

    std::atomic<bool> stopDrain{false};
    std::thread drainer([&] {
        std::vector<uint8_t> buf(4096);
        while (!stopDrain.load(std::memory_order_relaxed)) {
            if (egress.read(buf.data(), buf.size()) == 0) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
    });

    std::atomic<int> flushCount{0};
    const uint64_t seekTargets[] = {16384, 0, 32000, 512, 32768, 4096, 24576, 1024};
    for (int iter = 0; iter < 48; ++iter) {
        const uint64_t frame = seekTargets[iter % 8];
        QUANTAP_NATIVE_EXPECT_EQ(feeder.seek(frame, [&] { flushCount.fetch_add(1, std::memory_order_relaxed); }), true);
        if ((iter & 3) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    QUANTAP_NATIVE_EXPECT_EQ(feeder.seek(32000, [&] { flushCount.fetch_add(1, std::memory_order_relaxed); }), true);
    QUANTAP_NATIVE_EXPECT_EQ(flushCount.load(std::memory_order_relaxed), 49);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.reachedEOF;
                             },
                                       2000),
                             true);

    stopDrain.store(true, std::memory_order_relaxed);
    drainer.join();
    feeder.stop();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederFormatSwitchMultiplierChange) {
    ensureMockRegistered();

    LockFreePCMRingBuffer ingress(256 * 1024);
    LockFreePCMRingBuffer egress(256 * 1024);
    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.egressRing = &egress;
    target.outBytesPerSample = 4;
    target.dspMultiplier = 4;
    target.dspBlockFrames = 512;
    target.dspLeadFrames = 1024;
    target.egressBytesPerFrame = 8;
    target.egressCeilingBytes = 65536;
    target.minTargetFrames = 1024;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s24_a.qpcmtest", "s96_32.qpcmtest", target, nullptr), true);

    std::vector<uint8_t> drainBuf(4096);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 (void)ingress.read(drainBuf.data(), drainBuf.size());
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.formatSwitchPending;
                             },
                                       1500),
                             true);

    AudioFileInfo pending{};
    const bool advanced = feeder.advanceAfterFormatSwitch([&](const AudioFileInfo& info, FileFeederTarget* nextOut) {
        pending = info;
        *nextOut = target;
        nextOut->dspMultiplier = 2;
        return true;
    });
    QUANTAP_NATIVE_EXPECT_EQ(advanced, true);
    QUANTAP_NATIVE_EXPECT_EQ(pending.sampleRate, 96000u);
    QUANTAP_NATIVE_EXPECT_EQ(pending.bitsPerSample, 32u);

    size_t track2Frames = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline) {
        const size_t n = ingress.read(drainBuf.data(), drainBuf.size());
        if (n > 0) {
            track2Frames += n / 8u;
        } else {
            FileFeederStatus st{};
            feeder.copyStatus(&st);
            if (st.reachedEOF) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(track2Frames, 64u);
    feeder.stop();
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederLiveReconfigureKeepsDecoderOpenAndConservesPosition) {
    ensureMockRegistered();

    LockFreePCMRingBuffer egress(65536);
    LockFreePCMRingBuffer ingress(65536);
    FileFeederTarget directTarget{};
    directTarget.egressRing = &egress;
    directTarget.outBytesPerSample = 3;
    directTarget.minTargetFrames = 2048;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("s44_24.qpcmtest", nullptr, directTarget, nullptr), true);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] { return egress.availableBytes() >= 4096 * 6; }), true);

    // Drain 4096 frames so played position advances past 0.
    std::vector<uint8_t> drain(4096 * 6);
    QUANTAP_NATIVE_EXPECT_EQ(egress.read(drain.data(), drain.size()), drain.size());
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] {
                                 FileFeederStatus st{};
                                 feeder.copyStatus(&st);
                                 return st.currentFrame >= 2048;
                             }),
                             true);

    FileFeederStatus before{};
    feeder.copyStatus(&before);
    QUANTAP_NATIVE_EXPECT(before.active);
    QUANTAP_NATIVE_EXPECT(before.currentFrame >= 2048);

    // Reconfigure live to DSP ingress without closing/reopening the file.
    int reconfigureCalls = 0;
    const bool okDSP = feeder.reconfigure([&](const AudioFileInfo& info, FileFeederTarget* out) {
        ++reconfigureCalls;
        QUANTAP_NATIVE_EXPECT_EQ(info.sampleRate, 44100u);
        QUANTAP_NATIVE_EXPECT_EQ(info.bitsPerSample, 24u);
        egress.wipe();
        ingress.wipe();
        FileFeederTarget dspTarget{};
        dspTarget.ingressRing = &ingress;
        dspTarget.egressRing = &egress;
        dspTarget.outBytesPerSample = 4;
        dspTarget.dspMultiplier = 2;
        dspTarget.dspBlockFrames = 512;
        dspTarget.dspLeadFrames = 256;
        dspTarget.egressBytesPerFrame = 8;
        dspTarget.egressCeilingBytes = 65536;
        *out = dspTarget;
        return true;
    });
    QUANTAP_NATIVE_EXPECT_EQ(okDSP, true);
    QUANTAP_NATIVE_EXPECT_EQ(reconfigureCalls, 1);
    QUANTAP_NATIVE_EXPECT(feeder.isActive());

    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] { return ingress.availableBytes() >= 512 * 8; }), true);
    FileFeederStatus afterDSP{};
    feeder.copyStatus(&afterDSP);
    QUANTAP_NATIVE_EXPECT(afterDSP.active);
    QUANTAP_NATIVE_EXPECT(afterDSP.currentFrame >= before.currentFrame - 1024);

    // Reconfigure live back to direct 16-bit egress while paused, verifying paused state is preserved.
    feeder.setPaused(true);
    const bool okDirect = feeder.reconfigure([&](const AudioFileInfo&, FileFeederTarget* out) {
        ingress.wipe();
        egress.wipe();
        FileFeederTarget next{};
        next.egressRing = &egress;
        next.outBytesPerSample = 2;
        next.minTargetFrames = 1024;
        *out = next;
        return true;
    });
    QUANTAP_NATIVE_EXPECT_EQ(okDirect, true);
    FileFeederStatus pausedStatus{};
    feeder.copyStatus(&pausedStatus);
    QUANTAP_NATIVE_EXPECT(pausedStatus.active);
    QUANTAP_NATIVE_EXPECT(pausedStatus.paused);
    QUANTAP_NATIVE_EXPECT_EQ(egress.availableBytes(), static_cast<size_t>(0));

    feeder.setPaused(false);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntil([&] { return egress.availableBytes() >= 1024 * 4; }), true);
    feeder.stop();
}

} // namespace
