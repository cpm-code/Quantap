#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMRingDoor.h"

#include <AudioToolbox/AudioToolbox.h>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace {

QuantapTapPath* makePath() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    return path;
}

void testCopyIOHealthPublishesPackStages() {
    QuantapTapPath* path = makePath();
    if (path == nullptr) return;
    TapIOHealthStages stages;
    stages.totalNs = 68'000;
    stages.gridNs = 42'000;
    stages.huntNs = 3'500;
    stages.convertNs = 4'500;
    stages.stereoNs = 11'000;
    stages.writeNs = 5'500;
    postSideHealth(path, 512, kPCMRate44100, stages, 1);

    QuantapTapPathIOHealth io{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_copy_io_health(path, &io), 1);
    QUANTAP_NATIVE_EXPECT_EQ(io.callbacks, static_cast<uint64_t>(1));
    QUANTAP_NATIVE_EXPECT_EQ(io.ingestOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(io.bufferFrames, 512);
    QUANTAP_NATIVE_EXPECT_DBL(io.totalUs, 68.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.gridUs, 42.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.huntUs, 3.5);
    QUANTAP_NATIVE_EXPECT_DBL(io.packUs, 21.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.convertUs, 4.5);
    QUANTAP_NATIVE_EXPECT_DBL(io.stereoPackUs, 11.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.writeUs, 5.5);
    QUANTAP_NATIVE_EXPECT_EQ(io.writeSkip, 0);
    QUANTAP_NATIVE_EXPECT_EQ(io.processHop, 0);
    path->ioWriteSkip.store(quantapTapWriteSkipPackFail, std::memory_order_relaxed);
    path->ioProcessHop.store(2, std::memory_order_relaxed);
    path->ioIsFloat.store(1, std::memory_order_relaxed);
    path->ioContainerBytes.store(4, std::memory_order_relaxed);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_copy_io_health(path, &io), 1);
    QUANTAP_NATIVE_EXPECT_EQ(io.writeSkip, quantapTapWriteSkipPackFail);
    QUANTAP_NATIVE_EXPECT_EQ(io.processHop, 2);
    QUANTAP_NATIVE_EXPECT_EQ(io.isFloat, 1);
    QUANTAP_NATIVE_EXPECT_EQ(io.containerBytes, 4);
    quantap_tap_path_destroy(path);
}

void testPackStageWindowAveragesOnLaterCallbacks() {
    QuantapTapPath* path = makePath();
    if (path == nullptr) return;
    TapIOHealthStages first;
    first.totalNs = 100'000;
    first.convertNs = 10'000;
    first.stereoNs = 20'000;
    first.writeNs = 30'000;
    postSideHealth(path, 512, kPCMRate44100, first, 1);

    TapIOHealthStages second;
    second.totalNs = 0;
    second.convertNs = 0;
    second.stereoNs = 0;
    second.writeNs = 0;
    postSideHealth(path, 512, kPCMRate44100, second, 1);

    QuantapTapPathIOHealth io{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_copy_io_health(path, &io), 1);
    QUANTAP_NATIVE_EXPECT_EQ(io.callbacks, static_cast<uint64_t>(2));
    QUANTAP_NATIVE_EXPECT_DBL(io.totalUs, 50.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.packUs, 30.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.convertUs, 5.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.stereoPackUs, 10.0);
    QUANTAP_NATIVE_EXPECT_DBL(io.writeUs, 15.0);
    quantap_tap_path_destroy(path);
}

void testCopyIOHealthRejectsNull() {
    QuantapTapPathIOHealth io{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_copy_io_health(nullptr, &io), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_copy_io_health(nullptr, nullptr), 0);
}

void testWriteSkipReasonOrder() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(0, 0, 1, 1, 1, 1), quantapTapWriteSkipIngestOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 0, 1, 1, 1, 1), quantapTapWriteSkipHold);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 1, 1, 1, 1, 1), quantapTapWriteSkipPrerollOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 1, 0, 1, 1, 1), quantapTapWriteSkipCadence);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 1, 0, 0, 1, 1), quantapTapWriteSkipRateMismatch);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 1, 0, 0, 0, 1), quantapTapWriteSkipPackFail);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_write_skip_reason(1, 1, 0, 0, 0, 0), quantapTapWriteOk);
}

struct ZeroRunFixture {
    static constexpr int kFrames = 256;
    QuantapPCMRing* egress = quantap_pcm_ring_storage_create(1024 * 1024);
    QuantapTapPath* path = quantap_tap_path_create();
    QuantapTapPathPlan plan{};
    std::vector<uint8_t> left = std::vector<uint8_t>(kFrames * 2 * 4, 0);
    std::vector<uint8_t> right = std::vector<uint8_t>(kFrames * 4, 0);

    ZeroRunFixture(int isFloat, int planar, int container, int bits) {
        plan = quantap::native_test::makeDefaultTapPathPlan(
            nullptr, egress != nullptr ? quantap_pcm_ring_storage_raw(egress) : nullptr,
            1, isFloat, container, 2, bits, kPCMRate48000, 1, planar);
        plan.outBytesPerSample = 3;
        plan.outChannels = 2;
        plan.packedBytesPerFrame = 6;
        plan.packedCeiling = kFrames * 6 * 32;
        plan.dspBytesPerFrame = 8;
        plan.dspCeiling = kFrames * 8 * 32;
        plan.ioStartArmed = 1;
        if (path != nullptr) quantap_tap_path_set_plan(path, &plan);
    }
    ~ZeroRunFixture() {
        if (path != nullptr) quantap_tap_path_destroy(path);
        quantap_pcm_ring_storage_destroy(egress);
    }
    bool ok() const { return egress != nullptr && path != nullptr; }

    uint32_t push(bool lsb, int ch = 0) {
        std::fill(left.begin(), left.end(), 0);
        std::fill(right.begin(), right.end(), 0);
        const int c = plan.containerBytes;
        if (lsb) {
            uint8_t* at = plan.planar ? (ch == 0 ? left.data() : right.data()) + 100 * c : left.data() + (100 * 2 + ch) * c;
            if (plan.isFloat) {
                const float v = 1.f / 8388608.f;
                std::memcpy(at, &v, 4);
            } else {
                at[0] = 1;
            }
        }
        struct {
            AudioBufferList list;
            AudioBuffer second;
        } abl{};
        abl.list.mNumberBuffers = plan.planar ? 2 : 1;
        abl.list.mBuffers[0] = {plan.planar ? 1U : 2U, static_cast<UInt32>(kFrames * c * (plan.planar ? 1 : 2)), left.data()};
        abl.second = {1, static_cast<UInt32>(kFrames * c), right.data()};
        quantap_tap_path_on_buffer(path, &abl.list, 0);
        QuantapTapPathIOHealth io{};
        (void)quantap_tap_path_copy_io_health(path, &io);
        return io.zeroRunFrames;
    }
};

void expectZeroRunCounts(int isFloat, int planar, int container, int bits) {
    ZeroRunFixture fx(isFloat, planar, container, bits);
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    constexpr auto n = static_cast<uint32_t>(ZeroRunFixture::kFrames);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), n);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), 2 * n);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), 3 * n);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(true, 0), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), n);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(true, 1), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), n);
}

void testZeroRunEveryFormat() {
    expectZeroRunCounts(1, 1, 4, 32);
    expectZeroRunCounts(1, 0, 4, 32);
    expectZeroRunCounts(0, 0, 2, 16);
    expectZeroRunCounts(0, 0, 4, 24);
}

void testZeroRunSaturates() {
    ZeroRunFixture fx(1, 0, 4, 32);
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.path->ingressZeroRunFrames.store(UINT32_MAX - 10, std::memory_order_relaxed);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(true), 0u);
}

void testZeroRunIgnoresRejectedBuffers() {
    ZeroRunFixture fx(1, 0, 4, 32);
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(false), static_cast<uint32_t>(ZeroRunFixture::kFrames));
    AudioBufferList none{};
    quantap_tap_path_on_buffer(fx.path, &none, 0);
    QuantapTapPathIOHealth io{};
    (void)quantap_tap_path_copy_io_health(fx.path, &io);
    QUANTAP_NATIVE_EXPECT_EQ(io.zeroRunFrames, static_cast<uint32_t>(ZeroRunFixture::kFrames));
}

void testDestroyWaitsForSpectrumReader() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    quantap_tap_path_retain(nullptr);
    quantap_tap_path_release(nullptr);
    quantap_tap_path_retain(path);
    std::atomic<int> phase{0};
    std::thread worker([&] {
        phase.store(1, std::memory_order_release);
        quantap_tap_path_destroy(path);
        phase.store(2, std::memory_order_release);
    });
    while (phase.load(std::memory_order_acquire) == 0) {
        std::this_thread::yield();
    }
    for (int i = 0; i < 2000 && phase.load(std::memory_order_acquire) == 1; ++i) {
        std::this_thread::yield();
    }
    QUANTAP_NATIVE_EXPECT_EQ(phase.load(std::memory_order_acquire), 1);
    if (phase.load(std::memory_order_acquire) == 1) quantap_tap_path_release(path);
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(phase.load(std::memory_order_acquire), 2);
}

void testSpectrumReadDrainsInterleavedRing() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    const float src[4] = {0.25f, -0.25f, 0.25f, -0.25f};
    QUANTAP_NATIVE_EXPECT(path->spectrumRing->write(src, sizeof(src)) == sizeof(src));
    path->spectrumRingPlanar.store(0, std::memory_order_relaxed);
    path->spectrumGridBits.store(24, std::memory_order_relaxed);
    path->spectrumRate.store(kPCMRate48000, std::memory_order_relaxed);
    float dst[4] = {};
    double rate = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_read_spectrum(path, dst, 2, &rate), 2);
    QUANTAP_NATIVE_EXPECT_DBL(rate, kPCMRate48000);
    quantap_tap_path_destroy(path);
}

void testSpectrumReadMultiCallbackLargeMaxFramesPreservesStereo() {
    QuantapPCMRing* egress = quantap_pcm_ring_storage_create(1024 * 1024);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(egress != nullptr && path != nullptr);
    if (egress == nullptr || path == nullptr) {
        quantap_pcm_ring_storage_destroy(egress);
        if (path != nullptr) quantap_tap_path_destroy(path);
        return;
    }
    uint32_t spectrumArmed = 1;
    path->spectrumArmed = &spectrumArmed;

    constexpr int kChunk = 2048;
    constexpr int kChunks = 6;
    std::vector<float> planeL(kChunk, 0.5f);
    std::vector<float> planeR(kChunk, -0.25f);
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } ablStorage{};
    ablStorage.list.mNumberBuffers = 2;
    ablStorage.list.mBuffers[0] = {1, kChunk * static_cast<UInt32>(sizeof(float)), planeL.data()};
    ablStorage.second = {1, kChunk * static_cast<UInt32>(sizeof(float)), planeR.data()};

    QuantapTapPathPlan plan = quantap::native_test::makeDefaultTapPathPlan(
        nullptr, quantap_pcm_ring_storage_raw(egress),
        1, 1, 4, 2, 32, kPCMRate48000, 1, 1);
    plan.outBytesPerSample = 3;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = 6;
    plan.packedCeiling = kChunk * 6 * 32;
    plan.dspBytesPerFrame = 8;
    plan.dspCeiling = kChunk * 8 * 32;
    plan.sourceOutBits = 24;
    plan.ioStartArmed = 1;
    quantap_tap_path_set_plan(path, &plan);

    for (int i = 0; i < kChunks; ++i) {
        quantap_tap_path_on_buffer(path, &ablStorage.list, 1);
    }

    std::vector<float> dst(16384 * 2, 0.0f);
    double rate = 0;
    const int got = quantap_tap_path_read_spectrum(path, dst.data(), 16384, &rate);
    QUANTAP_NATIVE_EXPECT_EQ(got, kChunk * kChunks);
    QUANTAP_NATIVE_EXPECT_DBL(rate, kPCMRate48000);
    for (int i = 0; i < got; ++i) {
        QUANTAP_NATIVE_EXPECT(std::abs(dst[static_cast<size_t>(i) * 2] - 0.5f) < 1e-4f);
        QUANTAP_NATIVE_EXPECT(std::abs(dst[static_cast<size_t>(i) * 2 + 1] + 0.25f) < 1e-4f);
    }
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(egress);
}

void testInt32LoudSignalNotMisclassifiedAsFloat() {
    constexpr int kFrames = 256;
    std::vector<int32_t> pcm(static_cast<size_t>(kFrames) * 2, 0);
    for (int i = 0; i < kFrames; ++i) {
        // Sweep across -7 dBFS..0 dBFS where raw int32 bit patterns overlap finite float32 [1e-6, 4.0],
        // plus small quiet values that produce subnormal float patterns.
        const double phase = static_cast<double>(i) / static_cast<double>(kFrames);
        const int32_t sample = i == 0 ? 1024 : static_cast<int32_t>(std::llround(0.45 * static_cast<double>(INT32_MAX) * std::sin(phase * 6.283185307179586)));
        pcm[static_cast<size_t>(i) * 2] = sample;
        pcm[static_cast<size_t>(i) * 2 + 1] = sample;
    }
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(pcm.size() * sizeof(int32_t));
    abl.mBuffers[0].mData = pcm.data();
    QUANTAP_NATIVE_EXPECT_EQ(tapABLIsFloat(&abl, 0, 2, kFrames, 4, 0), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapPathIOHealthPolicyTests) {
    testDestroyWaitsForSpectrumReader();
    testSpectrumReadDrainsInterleavedRing();
    testSpectrumReadMultiCallbackLargeMaxFramesPreservesStereo();
    testCopyIOHealthPublishesPackStages();
    testPackStageWindowAveragesOnLaterCallbacks();
    testCopyIOHealthRejectsNull();
    testWriteSkipReasonOrder();
    testZeroRunEveryFormat();
    testZeroRunSaturates();
    testZeroRunIgnoresRejectedBuffers();
    testInt32LoudSignalNotMisclassifiedAsFloat();
}
