#include "AudioDecoder.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPNativeBlockHelpers.hpp"
#include "FilePlaybackFeeder.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMRateConverter.h"
#include "PolicyTables.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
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

class AlignmentMockDecoder final : public AudioDecoder {
  public:
    AlignmentMockDecoder(uint32_t rate, uint16_t bits, uint64_t totalFrames) {
        mInfo.sampleRate = rate;
        mInfo.bitsPerSample = bits;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) return 0;
        const uint64_t toRead = std::min(mInfo.totalFrames - mFrame, frames);
        for (uint64_t f = 0; f < toRead; ++f) {
            outInterleaved[f * 2 + 0] = 0x11223300;
            outInterleaved[f * 2 + 1] = 0x44556600;
        }
        mFrame += toRead;
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) return false;
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
};

bool supportsFixMockExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qpcmfix") == 0;
}

std::unique_ptr<AudioDecoder> openFixMockPath(const char* path, bool, bool) {
    if (path == nullptr) return nullptr;
    const std::string p(path);
    if (p.find("align24") != std::string::npos) {
        return std::make_unique<AlignmentMockDecoder>(48000, 24, 512);
    }
    if (p.find("pause_drain") != std::string::npos) {
        return std::make_unique<AlignmentMockDecoder>(48000, 24, 64);
    }
    return nullptr;
}

void ensureFixMockRegistered() {
    static std::atomic<bool> registered{false};
    bool expected = false;
    if (registered.compare_exchange_strong(expected, true)) {
        AudioDecoderBackend backend{};
        backend.name = "mock-qpcmfix";
        backend.supportsExtension = supportsFixMockExt;
        backend.open = openFixMockPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
}

bool waitUntilFix(const std::function<bool()>& pred, int timeoutMs = 1500) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

// #2: discardNewest must refuse while claimRead holds mReading and never wedge freeSpace().
void testRingDiscardNewestDekkerAndNoWedge() {
    LockFreePCMRingBuffer ring(4096);
    const std::vector<uint8_t> block(128, 0x5A);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(block.data(), block.size()), block.size());

    LockFreePCMRingBuffer::ReadSpans spans{};
    QUANTAP_NATIVE_EXPECT_EQ(ring.claimRead(64, spans), 64u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.discardNewest(64), 0u);
    ring.finishRead(spans);

    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), 64u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.freeSpace(), 4096u - 64u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.discardNewest(64), 64u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.freeSpace(), 4096u);

    std::atomic<bool> stop{false};
    std::thread reader([&] {
        LockFreePCMRingBuffer::ReadSpans local{};
        while (!stop.load(std::memory_order_acquire)) {
            const size_t n = ring.claimRead(64, local);
            if (n > 0) {
                ring.finishRead(local);
            } else {
                std::this_thread::yield();
            }
        }
    });

    for (int i = 0; i < 4000; ++i) {
        const size_t w = ring.write(block.data(), 64);
        if (w > 0 && (i & 1) == 0) {
            (void)ring.discardNewest(64);
        }
        QUANTAP_NATIVE_EXPECT(ring.freeSpace() <= 4096u);
    }
    stop.store(true, std::memory_order_release);
    reader.join();

    ring.wipe();
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.freeSpace(), 4096u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(block.data(), 64), 64u);
}

// #5: compareSlots are pre-allocated in quantap_dsp_run_start and never reallocated while live.
void testCompareChromeSlotsPreallocatedNoReallocWhileLive() {
    constexpr int kBlock = 256;
    constexpr int kTaps = 31;
    dsp_native_test::TestDSPPipeline pipeA;
    dsp_native_test::TestDSPPipeline pipeB;
    QUANTAP_NATIVE_EXPECT(pipeA.arm(kBlock, kTaps, 1, kPCMRate44100, false));
    QUANTAP_NATIVE_EXPECT(pipeB.arm(kBlock, kTaps, 1, kPCMRate44100, false));
    if (pipeA.block == nullptr || pipeB.block == nullptr) return;

    LockFreePCMRingBuffer ingress(static_cast<size_t>(kBlock) * 8u * 16u);
    LockFreePCMRingBuffer egress(static_cast<size_t>(kBlock) * 8u * 16u);
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) return;

    quantap_dsp_run_set_bits(run, 32);
    quantap_dsp_run_set_transport(run, 8, 8);
    quantap_dsp_run_set_egress_lead(run, 0);
    quantap_dsp_run_set_chrome_mask(run, quantapDSPChromeMaskCompare);
    quantap_dsp_run_set_ingest(run, 1);
    quantap_dsp_run_start(run, pipeA.block, &ingress, &egress);

    std::array<const double*, QuantapDSPRun::kChromeSlots> initialL{};
    std::array<const double*, QuantapDSPRun::kChromeSlots> initialR{};
    for (int i = 0; i < QuantapDSPRun::kChromeSlots; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(run->compareSlots[i].outL.size()), pipeA.block->outFrames);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(run->compareSlots[i].outR.size()), pipeA.block->outFrames);
        initialL[static_cast<size_t>(i)] = run->compareSlots[i].outL.data();
        initialR[static_cast<size_t>(i)] = run->compareSlots[i].outR.data();
    }

    quantap_dsp_run_set_compare_aligned(run, pipeB.block, 0, 0, kBlock, 0);
    std::vector<int32_t> words(static_cast<size_t>(kBlock) * 2, 0x10000000);
    for (int iter = 0; iter < 8; ++iter) {
        quantap_dsp_run_set_compare_chrome(run, (iter & 1) == 0 ? 1 : 0);
        (void)ingress.write(words.data(), words.size() * sizeof(int32_t));
        quantap_dsp_run_kick_ingress(&ingress);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    quantap_dsp_run_set_compare_chrome(run, 1);
    for (int i = 0; i < QuantapDSPRun::kChromeSlots; ++i) {
        QUANTAP_NATIVE_EXPECT(run->compareSlots[i].outL.data() == initialL[static_cast<size_t>(i)]);
        QUANTAP_NATIVE_EXPECT(run->compareSlots[i].outR.data() == initialR[static_cast<size_t>(i)]);
    }

    quantap_dsp_run_request_stop(run);
    quantap_dsp_run_join(run);
    quantap_dsp_run_destroy(run);
}

// #6: SRC latency/has_current/current_matches are safe under concurrent rate switches and resets.
void testSRCConverterConcurrentQueriesAndRetire() {
    QuantapSRC* conv = quantap_src_converter_create();
    QUANTAP_NATIVE_EXPECT(conv != nullptr);
    if (conv == nullptr) return;

    QUANTAP_NATIVE_EXPECT_EQ(quantap_src_converter_has_current(conv), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_src_converter_latency(conv), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_src_converter_current_matches(conv, kPCMRate44100, kPCMRate48000), 0);

    quantap_src_converter_prepare(conv, kPCMRate44100, kPCMRate48000);
    std::vector<float> in(256 * 2, 0.1f);
    int32_t outFrames = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_src_converter_resample(conv, in.data(), 256, kPCMRate44100, kPCMRate48000, &outFrames),
        quantapSRCResultFrames);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_src_converter_has_current(conv), 1);
    QUANTAP_NATIVE_EXPECT(quantap_src_converter_latency(conv) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_src_converter_current_matches(conv, kPCMRate44100, kPCMRate48000), 1);

    std::atomic<bool> stop{false};
    std::thread observer([&] {
        while (!stop.load(std::memory_order_acquire)) {
            const int lat = quantap_src_converter_latency(conv);
            QUANTAP_NATIVE_EXPECT(lat >= 0);
            (void)quantap_src_converter_has_current(conv);
            (void)quantap_src_converter_current_matches(conv, kPCMRate44100, kPCMRate48000);
        }
    });

    const double pairs[3][2] = {
        {kPCMRate44100, kPCMRate48000},
        {kPCMRate48000, kPCMRate44100},
        {kPCMRate44100, kPCMRate96000},
    };
    for (int i = 0; i < 6; ++i) {
        const double inR = pairs[i % 3][0];
        const double outR = pairs[i % 3][1];
        quantap_src_converter_prepare(conv, inR, outR);
        (void)quantap_src_converter_resample(conv, in.data(), 128, inR, outR, &outFrames);
        quantap_src_converter_reset(conv);
        (void)quantap_src_converter_resample(conv, in.data(), 128, inR, outR, &outFrames);
        quantap_src_converter_wait(conv);
    }

    stop.store(true, std::memory_order_release);
    observer.join();
    quantap_src_converter_destroy(conv);
}

// #12a: FilePlaybackFeeder keeps 6-byte 24-bit stereo writes frame-aligned in power-of-2 rings.
void testFileFeederFrameAlignedWrites24Bit() {
    ensureFixMockRegistered();

    // 256 bytes is not divisible by 6 (256 % 6 == 4); unaligned writes would leave partial frames.
    LockFreePCMRingBuffer egress(256);
    std::atomic<int> misalignedWrites{0};
    FileFeederTarget target{};
    target.egressRing = &egress;
    target.outBytesPerSample = 3;
    target.onEgressWrite = [&misalignedWrites](void*, const void*, int length, int bpf, int) {
        if (bpf > 0 && (length % bpf) != 0) {
            misalignedWrites.fetch_add(1, std::memory_order_relaxed);
        }
    };

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("align24.qpcmfix", nullptr, target, nullptr), true);

    std::vector<uint8_t> drainBuf(60);
    size_t totalDrained = 0;
    const size_t expectedBytes = 512u * 6u;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (totalDrained < expectedBytes && std::chrono::steady_clock::now() < deadline) {
        QUANTAP_NATIVE_EXPECT_EQ(egress.availableBytes() % 6u, 0u);
        const size_t got = egress.read(drainBuf.data(), drainBuf.size());
        if (got > 0) {
            QUANTAP_NATIVE_EXPECT_EQ(got % 6u, 0u);
            totalDrained += got;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(totalDrained, expectedBytes);
    QUANTAP_NATIVE_EXPECT_EQ(misalignedWrites.load(), 0);
    feeder.stop();
}

// #12b: Pausing longer than kDrainSafetyTimeoutMs during EOF drain must not trigger premature EOF.
void testFileFeederPauseSuspendsEOFDrainTimeout() {
    ensureFixMockRegistered();

    LockFreePCMRingBuffer egress(4096);
    FileFeederTarget target{};
    target.egressRing = &egress;
    target.outBytesPerSample = 3;
    target.waitForDrainBeforeEOF = true;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("pause_drain.qpcmfix", nullptr, target, nullptr), true);

    const size_t expectedBytes = 64u * 6u;
    QUANTAP_NATIVE_EXPECT_EQ(waitUntilFix([&] { return egress.availableBytes() == expectedBytes; }), true);

    feeder.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(2650));

    FileFeederStatus st{};
    feeder.copyStatus(&st);
    QUANTAP_NATIVE_EXPECT_EQ(st.reachedEOF, false);

    feeder.setPaused(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    feeder.copyStatus(&st);
    QUANTAP_NATIVE_EXPECT_EQ(st.reachedEOF, false);

    std::vector<uint8_t> drainBuf(expectedBytes);
    QUANTAP_NATIVE_EXPECT_EQ(egress.read(drainBuf.data(), drainBuf.size()), expectedBytes);
    QUANTAP_NATIVE_EXPECT_EQ(waitUntilFix([&] {
                                 FileFeederStatus cur{};
                                 feeder.copyStatus(&cur);
                                 return cur.reachedEOF;
                             }),
                             true);
    feeder.stop();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(NativeDSPConcurrencyTests) {
    testRingDiscardNewestDekkerAndNoWedge();
    testCompareChromeSlotsPreallocatedNoReallocWhileLive();
    testSRCConverterConcurrentQueriesAndRetire();
    testFileFeederFrameAlignedWrites24Bit();
    testFileFeederPauseSuspendsEOFDrainTimeout();
}
