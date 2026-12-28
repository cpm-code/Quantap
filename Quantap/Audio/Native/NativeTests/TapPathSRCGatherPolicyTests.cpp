#include "NativeTestAssert.hpp"
#include "TapPathSRCGather.hpp"
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"
#include "PCMRingBridge.h"
#include <AudioToolbox/AudioToolbox.h>

namespace sub_0 {
namespace {

float pattern(int i) {
    if (i % 11 == 0) return -0.f;
    if (i % 11 == 1) return std::numeric_limits<float>::infinity();
    if (i % 11 == 2) return -std::numeric_limits<float>::infinity();
    if (i % 11 == 3) return std::numeric_limits<float>::quiet_NaN();
    if (i % 11 == 4) return std::numeric_limits<float>::denorm_min();
    return static_cast<float>(i - 20) * 0.125f;
}

void scalarGather(
    const float* left, int leftStride, const float* right, int rightStride, int frames, float* dest) {
    for (int i = 0; i < frames; ++i) {
        dest[i * 2] = left[i * leftStride];
        dest[i * 2 + 1] = right[i * rightStride];
    }
}

void expectGather(
    const float* left, int leftStride, const float* right, int rightStride, int frames) {
    const int outCount = frames > 0 ? frames * 2 : 0;
    std::vector<uint8_t> got(static_cast<size_t>(outCount) * sizeof(float) + 8, 0xA5);
    std::vector<uint8_t> want(got);
    const float* rightUse = right != nullptr ? right : left;
    const int rightStrideUse = right != nullptr ? rightStride : leftStride;
    if (frames > 0 && left != nullptr) {
        scalarGather(
            left, leftStride, rightUse, rightStrideUse, frames, reinterpret_cast<float*>(want.data()));
    }
    tap_src_gather::gather(left, leftStride, right, rightStride, frames, reinterpret_cast<float*>(got.data()));
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(got.data(), want.data(), got.size()), 0);
}

void fill(std::vector<float>* samples) {
    for (int i = 0; i < static_cast<int>(samples->size()); ++i)
        (*samples)[static_cast<size_t>(i)] = pattern(i + 1);
}

void testPlanarAndMono() {
    const int counts[] = {1, 3, 4, 5, 7, 8, 9};
    for (int frames : counts) {
        std::vector<float> left(static_cast<size_t>(frames) + 1);
        std::vector<float> right(static_cast<size_t>(frames) + 1);
        fill(&left);
        fill(&right);
        right[0] = 0.25f;
        expectGather(left.data(), 1, right.data(), 1, frames);
        expectGather(left.data() + 1, 1, right.data() + 1, 1, frames);
        expectGather(left.data(), 1, left.data(), 1, frames);
        expectGather(left.data(), 1, nullptr, 1, frames);
    }
}

void testInterleaved() {
    const int counts[] = {1, 4, 7, 8};
    for (int frames : counts) {
        std::vector<float> src(static_cast<size_t>(frames) * 2);
        fill(&src);
        expectGather(src.data(), 2, src.data() + 1, 2, frames);
    }
    std::vector<float> same(16);
    fill(&same);
    std::vector<float> other = same;
    tap_src_gather::gather(same.data(), 2, same.data() + 1, 2, 8, same.data());
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(same.data(), other.data(), same.size() * sizeof(float)), 0);

    std::vector<float> overlapped(20);
    std::vector<float> reference(20);
    fill(&overlapped);
    reference = overlapped;
    scalarGather(reference.data(), 2, reference.data() + 1, 2, 4, reference.data() + 1);
    tap_src_gather::gather(overlapped.data(), 2, overlapped.data() + 1, 2, 4, overlapped.data() + 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        std::memcmp(overlapped.data(), reference.data(), overlapped.size() * sizeof(float)), 0);
}

void testStridedAndIdle() {
    std::vector<float> left(128);
    std::vector<float> right(128);
    fill(&left);
    fill(&right);
    const int counts[] = {1, 3, 4, 5, 7, 8, 9, 11};
    const int strides[][2] = {{6, 6}, {3, 3}, {5, 2}, {2, 5}, {0, 1}, {1, 0}, {7, 1}, {1, 7}};
    for (int frames : counts) {
        for (const auto& s : strides) {
            expectGather(left.data(), s[0], right.data(), s[1], frames);
        }
        expectGather(left.data() + 40, -1, right.data() + 40, -3, frames);
    }
    expectGather(left.data(), 6, right.data(), 6, 5);
    expectGather(left.data(), 3, left.data() + 1, 3, 5);

    std::vector<float> overlapped(80);
    std::vector<float> reference(80);
    fill(&overlapped);
    reference = overlapped;
    scalarGather(reference.data(), 6, reference.data() + 1, 6, 8, reference.data() + 2);
    tap_src_gather::gather(overlapped.data(), 6, overlapped.data() + 1, 6, 8, overlapped.data() + 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        std::memcmp(overlapped.data(), reference.data(), overlapped.size() * sizeof(float)), 0);

    float dest = 1.f;
    tap_src_gather::gather(nullptr, 1, left.data(), 1, 4, &dest);
    QUANTAP_NATIVE_EXPECT_EQ(dest, 1.f);
    tap_src_gather::gather(left.data(), 1, right.data(), 1, 0, &dest);
    QUANTAP_NATIVE_EXPECT_EQ(dest, 1.f);
    tap_src_gather::gather(left.data(), 1, right.data(), 1, -1, &dest);
    QUANTAP_NATIVE_EXPECT_EQ(dest, 1.f);
    tap_src_gather::gather(left.data(), 1, right.data(), 1, 4, nullptr);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapPathSRCGatherPolicyTests) {
    testPlanarAndMono();
    testInterleaved();
    testStridedAndIdle();
}

} // namespace sub_0

namespace sub_1 {
namespace {

constexpr int kFrames = 256;
constexpr int kSeedSkip = 99;

/// Every on_buffer return publishes a skip code: never -1, never a stale one.
struct SkipFixture {
    QuantapPCMRing* egress = nullptr;
    QuantapPCMRing* ingress = nullptr;
    QuantapTapPath* path = nullptr;
    QuantapTapPathPlan plan{};
    std::vector<float> pcm = std::vector<float>((size_t)kFrames * 2, 0.25f);

    SkipFixture() {
        egress = quantap_pcm_ring_storage_create(1024 * 1024);
        ingress = quantap_pcm_ring_storage_create(1024 * 1024);
        path = quantap_tap_path_create();
        plan = quantap::native_test::makeDefaultTapPathPlan(
            nullptr, egress != nullptr ? quantap_pcm_ring_storage_raw(egress) : nullptr,
            1, 1, 4, 2, 32, kPCMRate48000);
        plan.outBytesPerSample = 3;
        plan.outChannels = 2;
        plan.packedBytesPerFrame = 6;
        plan.packedCeiling = kFrames * 6 * 32;
        plan.dspBytesPerFrame = 8;
        plan.dspCeiling = kFrames * 8 * 32;
        plan.ioStartArmed = 1;
    }

    ~SkipFixture() {
        if (path != nullptr) quantap_tap_path_destroy(path);
        quantap_pcm_ring_storage_destroy(egress);
        quantap_pcm_ring_storage_destroy(ingress);
    }

    bool ok() const { return egress != nullptr && ingress != nullptr && path != nullptr; }

    void useIngress() { plan.ingressRing = quantap_pcm_ring_storage_raw(ingress); }

    /// Feed one buffer and return the published skip code.
    int push(UInt32 buffers, bool nullData, UInt32 bytes = kFrames * 2 * sizeof(float)) {
        quantap_tap_path_set_plan(path, &plan);
        path->ioWriteSkip.store(kSeedSkip, std::memory_order_relaxed);
        AudioBufferList abl{};
        abl.mNumberBuffers = buffers;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = bytes;
        abl.mBuffers[0].mData = nullData ? nullptr : pcm.data();
        quantap_tap_path_on_buffer(path, &abl, 0);
        QuantapTapPathIOHealth io{};
        (void)quantap_tap_path_copy_io_health(path, &io);
        QUANTAP_NATIVE_EXPECT(io.writeSkip != -1);
        QUANTAP_NATIVE_EXPECT(io.writeSkip != kSeedSkip);
        return io.writeSkip;
    }
};

void testNoBuffersIsNoData() {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(0, false), quantapTapWriteSkipNoData);
}

void testZeroFramesIsFrames() {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, false, 0), quantapTapWriteSkipFrames);
}

void testHop2NullDataIsNoData() {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.plan.processHop = 2;
    fx.useIngress();
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, true), quantapTapWriteSkipNoData);
}

void testPackFailureIsPackCode(int hop) {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.plan.processHop = hop;
    if (hop == 1) fx.useIngress();
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, true), quantapTapWriteSkipPackFail);
    // Field logs print the number: pack failure stays skip=5 on every hop.
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, true), 5);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_available(fx.egress) == 0);
}

void testMusicRateMismatchWithoutIngressIsRateMismatch() {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.plan.musicClock = 1;
    fx.plan.processHop = 2;
    fx.plan.outRate = 96000.0;
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, false), quantapTapWriteSkipRateMismatch);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_available(fx.egress) == 0);
}

void testHop2FloatWritesIngress() {
    SkipFixture fx;
    if (!fx.ok()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.plan.processHop = 2;
    fx.useIngress();
    QUANTAP_NATIVE_EXPECT_EQ(fx.push(1, false), quantapTapWriteOk);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(fx.ingress), kFrames * 8);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_available(fx.egress) == 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapPathWriteSkipPolicyTests) {
    testNoBuffersIsNoData();
    testZeroFramesIsFrames();
    testHop2NullDataIsNoData();
    testPackFailureIsPackCode(0);
    testPackFailureIsPackCode(1);
    testMusicRateMismatchWithoutIngressIsRateMismatch();
    testHop2FloatWritesIngress();
}

} // namespace sub_1
