#include "DSPBlock.h"
#include "DSPCrossfeedTestSupport.hpp"
#include "NativeTestAssert.hpp"

#include <atomic>
#include <thread>
#include <utility>

namespace {

using namespace xfeedtest;

constexpr double kFs = kPCMRate48000;
const int kFade = (int)std::llround(0.015 * kFs);
const int kSlew = (int)std::llround(0.020 * kFs);

void step(QuantapCrossfeed* xf, double l = 0.3, double r = -0.1) { quantap_crossfeed_process(xf, &l, &r, 1); }

void testFirstBlockSnapsWithoutRamp() {
    auto xf = make(kFs, 2);
    step(xf.get());
    QUANTAP_NATIVE_EXPECT_DBL(xf->weight, 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(xf->fadeAt, kFade);
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, 0);
    QUANTAP_NATIVE_EXPECT_DBL(xf->gb, design(2, kFs).gb);
}

void testFrameCountsFollowRate() {
    for (double fs : kRates) {
        auto xf = make(fs, 0);
        QUANTAP_NATIVE_EXPECT_EQ(xf->fadeFrames, (int32_t)std::llround(0.015 * fs));
        QUANTAP_NATIVE_EXPECT_EQ(xf->slewFrames, (int32_t)std::llround(0.020 * fs));
    }
}

void testOffToOnFadesOverFifteenMilliseconds() {
    auto xf = make(kFs, 0);
    step(xf.get());
    quantap_crossfeed_request(xf.get(), 2);
    for (int n = 1; n <= kFade; ++n) {
        step(xf.get());
        const double want = 0.5 - 0.5 * std::cos(M_PI * (double)n / kFade);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(xf->weight, want, 1e-15);
    }
    QUANTAP_NATIVE_EXPECT_DBL(xf->weight, 1.0);
    // Turning on from idle snaps the parameters: nothing is audible yet.
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, 0);
}

void testOnToOffFadesThenGoesIdle() {
    auto xf = make(kFs, 3);
    Stereo warm = noise(4096, 21);
    run(xf.get(), warm, 256);
    quantap_crossfeed_request(xf.get(), 0);
    for (int n = 1; n < kFade; ++n) {
        step(xf.get());
        QUANTAP_NATIVE_EXPECT(xf->weight > 0);
        QUANTAP_NATIVE_EXPECT(xf->weight < 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_is_active(xf.get()), 1);
    step(xf.get());
    QUANTAP_NATIVE_EXPECT_DBL(xf->weight, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_is_active(xf.get()), 0);
    const Stereo in = noise(1000, 22);
    Stereo out = in;
    run(xf.get(), out, 1000);
    QUANTAP_NATIVE_EXPECT(sameBits(in, out));
}

void testFadeWeightNeverJumps() {
    auto xf = make(kFs, 0);
    step(xf.get());
    quantap_crossfeed_request(xf.get(), 1);
    double prev = xf->weight, worst = 0;
    for (int n = 0; n < kFade + 10; ++n) {
        step(xf.get());
        worst = std::max(worst, std::fabs(xf->weight - prev));
        prev = xf->weight;
    }
    QUANTAP_NATIVE_EXPECT(worst <= M_PI / (2.0 * kFade) + 1e-12);
}

void testPresetChangeSlewsOverTwentyMilliseconds() {
    auto xf = make(kFs, 1);
    step(xf.get());
    const QuantapCrossfeedDesign from = design(1, kFs);
    const QuantapCrossfeedDesign to = design(3, kFs);
    quantap_crossfeed_request(xf.get(), 3);
    step(xf.get());
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, kSlew - 1);
    QUANTAP_NATIVE_EXPECT_DBL(xf->weight, 1.0);
    double prevDelay = xf->delay, worstStep = 0;
    for (int n = 1; n < kSlew; ++n) {
        step(xf.get());
        worstStep = std::max(worstStep, std::fabs(xf->delay - prevDelay));
        prevDelay = xf->delay;
    }
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, 0);
    QUANTAP_NATIVE_EXPECT_EQ(xf->gb, to.gb);
    QUANTAP_NATIVE_EXPECT_EQ(xf->a1, to.a1);
    QUANTAP_NATIVE_EXPECT_EQ(xf->delay, to.delaySamples);
    QUANTAP_NATIVE_EXPECT_EQ(xf->depth, 0.0);
    QUANTAP_NATIVE_EXPECT(worstStep <= std::fabs(to.delaySamples - from.delaySamples) / kSlew + 1e-12);
}

double worstOutputStep(const Stereo& s, int from, int to) {
    double worst = 0;
    for (int i = from + 1; i < to; ++i) {
        worst = std::max({worst, std::fabs(s.l[(size_t)i] - s.l[(size_t)i - 1]), std::fabs(s.r[(size_t)i] - s.r[(size_t)i - 1])});
    }
    return worst;
}

void testPresetSlewHasNoOutputJump() {
    auto xf = make(kFs, 1);
    Stereo s = sine(kPCMRate48000, 300, kFs, 0.9, -0.2);
    run(xf.get(), s, 256, 0, 24000);
    quantap_crossfeed_request(xf.get(), 3);
    run(xf.get(), s, 256, 24000, kPCMRate48000);
    const double steady = worstOutputStep(s, 2000, 24000);
    const double during = worstOutputStep(s, 24000, 24000 + kSlew + 10);
    QUANTAP_NATIVE_EXPECT(during <= steady * 1.05);
}

void testBassToggleSlewsDepth() {
    auto xf = make(kFs, 2);
    step(xf.get());
    quantap_crossfeed_request(xf.get(), 2 | quantapCrossfeedBassCentre);
    double prev = 0;
    for (int n = 1; n <= kSlew; ++n) {
        step(xf.get());
        QUANTAP_NATIVE_EXPECT(xf->depth >= prev);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(xf->depth, 0.8 * (double)n / kSlew, 1e-12);
        prev = xf->depth;
    }
    QUANTAP_NATIVE_EXPECT_DBL(xf->depth, 0.8);
}

void testReturnDuringFadeOutIsContinuous() {
    auto xf = make(kFs, 2);
    Stereo warm = noise(2048, 23);
    run(xf.get(), warm, 2048);
    quantap_crossfeed_request(xf.get(), 0);
    for (int n = 0; n < kFade / 2; ++n) step(xf.get());
    const double mid = xf->weight;
    QUANTAP_NATIVE_EXPECT(mid > 0.3);
    QUANTAP_NATIVE_EXPECT(mid < 0.7);
    QUANTAP_NATIVE_EXPECT(xf->y != 0);
    quantap_crossfeed_request(xf.get(), 2);
    step(xf.get());
    QUANTAP_NATIVE_EXPECT(xf->weight > mid);
    QUANTAP_NATIVE_EXPECT(xf->weight - mid < M_PI / (2.0 * kFade) + 1e-12);
    // Same preset back: state kept, no slew.
    QUANTAP_NATIVE_EXPECT(xf->y != 0);
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, 0);
}

void testSameCodeRequestIsNoOp() {
    auto xf = make(kFs, 3);
    step(xf.get());
    quantap_crossfeed_request(xf.get(), 3);
    step(xf.get());
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewLeft, 0);
    QUANTAP_NATIVE_EXPECT_DBL(xf->weight, 1.0);
}

Stereo scheduled(int block) {
    const std::pair<int, int32_t> changes[] = {{0, 2}, {3000, 3}, {5000, 7}, {9000, 0}, {9500, 1}, {14000, 5}, {20000, 0}};
    Stereo s = noise(24000, 31);
    auto xf = make(kFs, quantapCrossfeedOff);
    const int n = (int)(sizeof(changes) / sizeof(changes[0]));
    for (int k = 0; k < n; ++k) {
        quantap_crossfeed_request(xf.get(), changes[k].second);
        const int end = k + 1 < n ? changes[k + 1].first : 24000;
        run(xf.get(), s, block, changes[k].first, end);
    }
    return s;
}

void testBlockSizeIndependence() {
    const Stereo ref = scheduled(1);
    for (int block : {7, 64, 480, 4096}) QUANTAP_NATIVE_EXPECT(sameBits(scheduled(block), ref));
}

void testResetClearsStateAndSnaps() {
    auto xf = make(kFs, 3);
    Stereo warm = noise(4096, 41);
    run(xf.get(), warm, 512);
    quantap_crossfeed_request(xf.get(), 1);
    step(xf.get());
    quantap_crossfeed_reset(xf.get());
    auto fresh = make(kFs, 1);
    Stereo a = noise(4096, 42);
    Stereo b = a;
    run(xf.get(), a, 512);
    run(fresh.get(), b, 512);
    QUANTAP_NATIVE_EXPECT(sameBits(a, b));
}

void testRateChangePreparesAndSnaps() {
    auto xf = make(kFs, 2);
    Stereo warm = noise(4096, 51);
    run(xf.get(), warm, 512);
    quantap_crossfeed_prepare(xf.get(), 96000);
    QUANTAP_NATIVE_EXPECT_EQ(xf->fadeFrames, 1440);
    QUANTAP_NATIVE_EXPECT_EQ(xf->slewFrames, 1920);
    auto fresh = make(96000, 2);
    Stereo a = noise(4096, 52);
    Stereo b = a;
    run(xf.get(), a, 512);
    run(fresh.get(), b, 512);
    QUANTAP_NATIVE_EXPECT(sameBits(a, b));
    QUANTAP_NATIVE_EXPECT_DBL(xf->delay, design(2, 96000).delaySamples);
}

void testRequestFromAnotherThreadIsSafe() {
    auto xf = make(kFs, 1);
    std::atomic<int> stop{0};
    std::thread writer([&] {
        int32_t code = 0;
        while (stop.load() == 0) quantap_crossfeed_request(xf.get(), (code++) & 7);
    });
    bool finite = true;
    double peak = 0;
    for (int b = 0; b < 200; ++b) {
        Stereo s = noise(256, (uint32_t)(60 + b));
        run(xf.get(), s, 256);
        for (size_t i = 0; i < s.l.size(); ++i) {
            finite = finite && std::isfinite(s.l[i]) && std::isfinite(s.r[i]);
            peak = std::max({peak, std::fabs(s.l[i]), std::fabs(s.r[i])});
        }
    }
    stop.store(1);
    writer.join();
    QUANTAP_NATIVE_EXPECT(finite);
    QUANTAP_NATIVE_EXPECT(peak < 1.5);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPCrossfeedTransitionTests) {
    testFirstBlockSnapsWithoutRamp();
    testFrameCountsFollowRate();
    testOffToOnFadesOverFifteenMilliseconds();
    testOnToOffFadesThenGoesIdle();
    testFadeWeightNeverJumps();
    testPresetChangeSlewsOverTwentyMilliseconds();
    testPresetSlewHasNoOutputJump();
    testBassToggleSlewsDepth();
    testReturnDuringFadeOutIsContinuous();
    testSameCodeRequestIsNoOp();
    testBlockSizeIndependence();
    testResetClearsStateAndSnaps();
    testRateChangePreparesAndSnaps();
    testRequestFromAnotherThreadIsSafe();
}
