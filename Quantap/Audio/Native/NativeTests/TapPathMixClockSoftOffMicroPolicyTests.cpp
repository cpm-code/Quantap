#include "NativeTestAssert.hpp"

#include "AudioDeadlinePolicy.h"
#include "StartIngestExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"
#include "TapSlidingGridTestHelpers.hpp"
#include "LockFreePCMRingBuffer.h"
#include "LockFreePCMRingBuffer.hpp"

#include <cmath>
#include <vector>

namespace {

using quantap::sliding_grid_test::gridMaterialLSB;
using quantap::sliding_grid_test::kOffUnitDyadicShapeBad;
using quantap::sliding_grid_test::scaled16Word;

/// Float residual in the Soft Off messy band (0.3125..0.45), not Hard.
float musicLikeSoftResidual() {
    const float scale = quantap_grid_thresholds().scale24;
    return (1234.f + 0.37f) / scale;
}

QuantapTapPath* openMusicMixdownFloatPath(double hz) {
    QuantapTapPath* path = quantap_tap_path_create();
    if (path == nullptr) return nullptr;
    QuantapTapPathPlan plan =
        quantap::native_test::makeDefaultTapPathPlan(nullptr, nullptr, 0, 1, 4, 2, 32, hz);
    quantap_tap_path_set_plan(path, &plan);
    return path;
}

void pushInterleaved(QuantapTapPath* path, int frames, float sample) {
    const int n = frames > 0 ? frames : 0;
    std::vector<float> buf((size_t)n * 2, sample);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    if (n > 0) {
        abl.mBuffers[0].mDataByteSize = (UInt32)(buf.size() * sizeof(float));
        abl.mBuffers[0].mData = buf.data();
    } else {
        abl.mBuffers[0].mDataByteSize = 0;
        abl.mBuffers[0].mData = nullptr;
    }
    quantap_tap_path_on_buffer(path, &abl, 0);
}

void pushSoftMinority(QuantapTapPath* path, int frames, float good, float soft, int softEvery) {
    const int n = frames > 0 ? frames : 0;
    std::vector<float> buf((size_t)n * 2, good);
    if (softEvery > 0) {
        for (int i = 0; i < n; ++i) {
            if ((i % softEvery) == 0) {
                buf[(size_t)i * 2] = soft;
                buf[(size_t)i * 2 + 1] = soft;
            }
        }
    }
    auto abl = quantap::native_test::makeStereoABL(buf.data(), (UInt32)(buf.size() * sizeof(float)));
    quantap_tap_path_on_buffer(path, &abl, 0);
}

int c16Of(QuantapTapPath* path) {
    const int bits = quantap_tap_path_sliding_confirm_bits(path);
    const int win = quantap_tap_path_sliding_confirm_windows(path);
    return bits == 16 ? win : 0;
}

void commitPathDepth(QuantapTapPath* path) {
    if (path == nullptr || path->slidingGrid == nullptr) return;
    quantap_sliding_grid_commit_depth_window(path->slidingGrid);
}

void testUnitDyadicGoodFloatThroughTapPathConfirms16() {
    QuantapTapPath* path = openMusicMixdownFloatPath(kPCMRate44100);
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    pushInterleaved(path, 64, scaled16Word());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    const int window = quantap_sliding_grid_live_window_frames(path->slidingGrid);
    QUANTAP_NATIVE_EXPECT(window >= 512);

    // Stereo feed counts L+R, so depthConsidered = 2 * frames.
    const int frames = (window + 1) / 2 + 64;
    pushInterleaved(path, frames, scaled16Word());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    commitPathDepth(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_bits(path), 16);
    QUANTAP_NATIVE_EXPECT(c16Of(path) >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_off_burst_hard(path), 0);
    quantap_tap_path_destroy(path);
}

void testMusicLikeSoftResidualFloatSoftOffClearsC16() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_float(musicLikeSoftResidual()), quantapGridSampleBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_float(kOffUnitDyadicShapeBad), quantapGridSampleBad);

    QuantapTapPath* path = openMusicMixdownFloatPath(kPCMRate44100);
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    pushInterleaved(path, 64, scaled16Word());
    const int window = quantap_sliding_grid_live_window_frames(path->slidingGrid);
    const int frames = (window + 1) / 2 + 64;
    pushInterleaved(path, frames, scaled16Word());
    commitPathDepth(path);
    QUANTAP_NATIVE_EXPECT(c16Of(path) >= 1);

    pushSoftMinority(path, 512, scaled16Word(), musicLikeSoftResidual(), 97);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_off_burst_hard(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(c16Of(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_bits(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_windows(path), 0);

    pushInterleaved(path, 32, scaled16Word());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    pushInterleaved(path, 8, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_off_burst_hard(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(c16Of(path), 0);

    pushInterleaved(path, 8, 1.5f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 1);
    QUANTAP_NATIVE_EXPECT(quantap_tap_path_off_burst_hard(path) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(c16Of(path), 0);
    quantap_tap_path_destroy(path);
}

void testMaterial24GoodThenSoftOffClearsConfirm() {
    QuantapTapPath* path = openMusicMixdownFloatPath(kPCMRate44100);
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    pushInterleaved(path, 64, gridMaterialLSB());
    const int window = quantap_sliding_grid_live_window_frames(path->slidingGrid);
    const int frames = (window + 1) / 2 + 64;
    pushInterleaved(path, frames, gridMaterialLSB());
    commitPathDepth(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_bits(path), 24);
    QUANTAP_NATIVE_EXPECT(quantap_tap_path_sliding_confirm_windows(path) >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(c16Of(path), 0);

    pushInterleaved(path, 4, musicLikeSoftResidual());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_off_burst_hard(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_bits(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_confirm_windows(path), 0);
    quantap_tap_path_destroy(path);
}

void testMusicRateMismatchDropMarksASeam() {
    QuantapPCMRing* ingress = quantap_pcm_ring_storage_create(64 * 1024);
    QuantapPCMRing* egress = quantap_pcm_ring_storage_create(64 * 1024);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(ingress != nullptr);
    QUANTAP_NATIVE_EXPECT(egress != nullptr);
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (ingress == nullptr || egress == nullptr || path == nullptr) {
        quantap_pcm_ring_storage_destroy(ingress);
        quantap_pcm_ring_storage_destroy(egress);
        quantap_tap_path_destroy(path);
        return;
    }
    QuantapTapPathPlan plan{};
    plan.ingressRing = quantap_pcm_ring_storage_raw(ingress);
    plan.egressRing = quantap_pcm_ring_storage_raw(egress);
    plan.ingestOn = 1;
    plan.musicClock = 1;
    plan.processHop = 0;
    plan.ioStartArmed = 1;
    plan.isFloat = 1;
    plan.containerBytes = 4;
    plan.channels = 2;
    plan.bits = 32;
    plan.outBytesPerSample = 3;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = 6;
    plan.packedCeiling = 64 * 6 * 32;
    plan.mixRate = kPCMRate44100;
    plan.tapRate = kPCMRate44100;
    plan.outRate = kPCMRate48000;
    quantap_tap_path_set_plan(path, &plan);
    pushInterleaved(path, 64, scaled16Word());
    auto* inRing = static_cast<LockFreePCMRingBuffer*>(plan.ingressRing);
    auto* outRing = static_cast<LockFreePCMRingBuffer*>(plan.egressRing);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(ingress), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(egress), 0);
    QUANTAP_NATIVE_EXPECT(inRing->takeDiscontinuity());
    QUANTAP_NATIVE_EXPECT(outRing->takeDiscontinuity());
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(ingress);
    quantap_pcm_ring_storage_destroy(egress);
}

void testNonFiniteCadenceIsLostNotAHugeRate() {
    double hz = 1;
    int lost = 0;
    quantap_tap_path_cadence_decode(quantap_tap_path_cadence_encode(INFINITY, 0), &hz, &lost);
    QUANTAP_NATIVE_EXPECT(hz == 0);
    QUANTAP_NATIVE_EXPECT_EQ(lost, 1);
    quantap_tap_path_cadence_decode(quantap_tap_path_cadence_encode(NAN, 0), &hz, &lost);
    QUANTAP_NATIVE_EXPECT(hz == 0);
    QUANTAP_NATIVE_EXPECT_EQ(lost, 1);
    quantap_tap_path_cadence_decode(quantap_tap_path_cadence_encode(kPCMRate44100, 0), &hz, &lost);
    QUANTAP_NATIVE_EXPECT(std::fabs(hz - kPCMRate44100) < 0.01);
    QUANTAP_NATIVE_EXPECT_EQ(lost, 0);
    quantap_tap_path_cadence_decode(quantap_tap_path_cadence_encode(0, 0), &hz, &lost);
    QUANTAP_NATIVE_EXPECT(hz == 0);
    QUANTAP_NATIVE_EXPECT_EQ(lost, 0);
}

void testDSPIngressMissMarksASeam() {
    QuantapPCMRing* ingress = quantap_pcm_ring_storage_create(64 * 1024);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(ingress != nullptr);
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (ingress == nullptr || path == nullptr) {
        quantap_pcm_ring_storage_destroy(ingress);
        quantap_tap_path_destroy(path);
        return;
    }
    QuantapTapPathPlan plan{};
    plan.ingressRing = quantap_pcm_ring_storage_raw(ingress);
    plan.ingestOn = 1;
    plan.musicClock = 1;
    plan.processHop = 2;
    plan.ioStartArmed = 1;
    plan.isFloat = 0;
    plan.containerBytes = 2;
    plan.channels = 2;
    plan.bits = 16;
    plan.mixRate = kPCMRate44100;
    plan.tapRate = kPCMRate44100;
    plan.outRate = kPCMRate44100;
    quantap_tap_path_set_plan(path, &plan);
    auto abl = quantap::native_test::makeStereoABL(nullptr, 64 * 4);
    quantap_tap_path_on_buffer(path, &abl, 0);
    auto* ring = static_cast<LockFreePCMRingBuffer*>(plan.ingressRing);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_available(ingress), 0);
    QUANTAP_NATIVE_EXPECT(ring->takeDiscontinuity());
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(ingress);
}

} // namespace

int runTapPathMixClockSoftOffMicroPolicyTestsMore();

QUANTAP_NATIVE_TEST(TapPathMixClockSoftOffMicroPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testUnitDyadicGoodFloatThroughTapPathConfirms16();
    testMusicLikeSoftResidualFloatSoftOffClearsC16();
    testMaterial24GoodThenSoftOffClearsConfirm();
    testMusicRateMismatchDropMarksASeam();
    testNonFiniteCadenceIsLostNotAHugeRate();
    testDSPIngressMissMarksASeam();
    if (runTapPathMixClockSoftOffMicroPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testNoteCadenceRateHopReanchorsWithoutDoubleRateSpike() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    uint64_t word = 0;
    QuantapTapPathPlan plan{};
    plan.cadenceWord = &word;
    plan.tapRate = 192000.0;
    plan.mixRate = 192000.0;
    constexpr int kPin = 2048;
    uint64_t now = 1'000'000'000ULL;
    const uint64_t step192 = static_cast<uint64_t>(std::llround((double)kPin / 192000.0 * 1e9));
    noteCadence(path, plan, kPin, now);
    for (int i = 0; i < 8; ++i) {
        now += step192;
        noteCadence(path, plan, kPin, now);
    }
    double measured = (double)(word & kCadenceMilliMask) / 1000.0;
    QUANTAP_NATIVE_EXPECT(std::fabs(measured - 192000.0) < 50.0);

    // Hop clears stale 192 kHz without marking lost; first 4096-frame window measures 44.1 kHz.
    plan.tapRate = 44100.0;
    plan.mixRate = 44100.0;
    const uint64_t step44 = static_cast<uint64_t>(std::llround((double)kPin / 44100.0 * 1e9));
    now += step44;
    noteCadence(path, plan, kPin, now);
    QUANTAP_NATIVE_EXPECT_EQ(word, uint64_t{0});
    now += step44;
    noteCadence(path, plan, kPin, now);
    QUANTAP_NATIVE_EXPECT_EQ(word, uint64_t{0});
    now += step44;
    noteCadence(path, plan, kPin, now);
    measured = (double)(word & kCadenceMilliMask) / 1000.0;
    QUANTAP_NATIVE_EXPECT_EQ((int)((word & kCadenceLostBit) != 0), 0);
    QUANTAP_NATIVE_EXPECT(std::fabs(measured - 44100.0) < 50.0);
    quantap_tap_path_destroy(path);
}

void testUpdateMixPackUpdatesPackedBytesPerFrame() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    QuantapTapPathPlan plan{};
    plan.outBytesPerSample = 2;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = 4;
    plan.outRate = 44100.0;
    plan.mixRate = 44100.0;
    quantap_tap_path_set_plan(path, &plan);
    const uint32_t genBefore = quantap_tap_path_generation(path);

    quantap_tap_path_update_mix_pack(path, 96000.0, 96000.0, 24, 2);
    QuantapTapPathPlan updated{};
    QUANTAP_NATIVE_EXPECT(path->plan.tryRead(updated));
    QUANTAP_NATIVE_EXPECT_EQ(updated.outBytesPerSample, 3);
    QUANTAP_NATIVE_EXPECT_EQ(updated.packedBytesPerFrame, 6);
    QUANTAP_NATIVE_EXPECT(quantap_tap_path_generation(path) > genBefore);
    quantap_tap_path_destroy(path);
}

} // namespace

int runTapPathMixClockSoftOffMicroPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testNoteCadenceRateHopReanchorsWithoutDoubleRateSpike();
    testUpdateMixPackUpdatesPackedBytesPerFrame();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runTapPathMixClockSoftOffMicroPolicyTestsMore() { return more_section::runTapPathMixClockSoftOffMicroPolicyTestsMore(); }
