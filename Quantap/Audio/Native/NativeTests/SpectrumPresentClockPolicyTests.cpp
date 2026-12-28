#include "NativeTestAssert.hpp"
#include "SpectrumFFTInternal.h"
#include "SpectrumFFT.h"
#include "SpectrumPresentClock.hpp"
#include "SpectrumPresentSim.hpp"

#include <cmath>
#include <vector>

namespace {

namespace present = quantapSpectrumPresent;
namespace sim = quantapSpectrumPresentSim;

void testBallisticBlendFollowsRealTime() {
    QUANTAP_NATIVE_EXPECT_DBL9(present::ballisticBlend(0.15, 1.0 / 120.0, 120.0), 0.15);
    QUANTAP_NATIVE_EXPECT_DBL(present::ballisticBlend(1.0, 0.5, 120.0), 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::ballisticBlend(0.0, 0.5, 120.0), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::ballisticBlend(0.4, 0.0, 120.0), 0.4);
    const double half = present::ballisticBlend(0.15, 1.0 / 240.0, 120.0);
    QUANTAP_NATIVE_EXPECT_DBL9((1.0 - half) * (1.0 - half), 0.85);
    QUANTAP_NATIVE_EXPECT_DBL9(1.0 - present::ballisticBlend(0.15, 1.0 / 60.0, 120.0), 0.85 * 0.85);
    const double tau = -1.0 / (120.0 * std::log(0.85));
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(tau, 0.0513, 0.0001);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(present::ballisticBlend(0.15, tau, 120.0), 1.0 - std::exp(-1.0), 1e-9);
}

void testBinHzIsCentreOfEachBin() {
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(0, kPCMRate48000, 32768), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(1, kPCMRate48000, 32768), kPCMRate48000 / 32768.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(16384, kPCMRate48000, 32768), 24000.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(1, kPCMRate44100, 32768) - present::binHz(0, kPCMRate44100, 32768), kPCMRate44100 / 32768.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(-1, kPCMRate48000, 32768), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(present::binHz(3, kPCMRate48000, 0), 0.0);
}

void testFrameClockStampsByContent() {
    present::FrameClock clock;
    sim::Rng rng{3};
    const double chunk = 512.0 / kPCMRate48000;
    double last = 0;
    double worst = 0;
    for (int k = 1; k <= 400; ++k) {
        const double content = k * chunk;
        const double arrival = 10.0 + content + rng.between(0.0003, 0.004);
        const double stamp = clock.stamp(content, arrival);
        QUANTAP_NATIVE_EXPECT(stamp <= arrival + 1e-9);
        if (k > 1) {
            QUANTAP_NATIVE_EXPECT(stamp > last);
            if (k > 100) {
                worst = std::max(worst, std::fabs((stamp - last) - chunk));
            }
        }
        last = stamp;
    }
    QUANTAP_NATIVE_EXPECT(worst < 0.0004);
    const double after = clock.stamp(0.01, last + 0.012);
    QUANTAP_NATIVE_EXPECT(after > last);
    QUANTAP_NATIVE_EXPECT(clock.stamp(0.0, after + 0.01) > after);
}

void testSamplerMonotonicBoundedAndSteady() {
    present::Sampler sampler;
    QUANTAP_NATIVE_EXPECT_DBL(sampler.tick(1.0), 0.0);
    QUANTAP_NATIVE_EXPECT(!sampler.running);
    const double chunk = 512.0 / kPCMRate48000;
    double content = 0;
    double previous = 0;
    int checked = 0;
    for (int i = 1; i <= 600; ++i) {
        const double target = i / 120.0;
        while (content + chunk <= target - 0.002) {
            content += chunk;
            sampler.noteFrame(content, content + 0.002);
        }
        const double p = sampler.tick(target);
        QUANTAP_NATIVE_EXPECT(p >= previous);
        QUANTAP_NATIVE_EXPECT(p <= sampler.newestStamp);
        if (i > 240) {
            QUANTAP_NATIVE_EXPECT_NEAR_EPS(p - previous, 1.0 / 120.0, 0.0002);
            ++checked;
        }
        previous = p;
    }
    QUANTAP_NATIVE_EXPECT(checked > 300);
    QUANTAP_NATIVE_EXPECT(sampler.latency() >= present::kMinLatencySeconds);
    QUANTAP_NATIVE_EXPECT(sampler.latency() <= 0.02);
    QUANTAP_NATIVE_EXPECT_DBL(sampler.tick(5.0), previous);
    QUANTAP_NATIVE_EXPECT_DBL(sampler.tick(4.0), previous);
}

void testBracketAndLerp() {
    const double stamps[] = {1.0, 1.01, 1.02, 1.5};
    present::Bracket b = present::bracketAt(stamps, 4, 1.015);
    QUANTAP_NATIVE_EXPECT_EQ(b.older, 1);
    QUANTAP_NATIVE_EXPECT_EQ(b.newer, 2);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(b.weight, 0.5f, 1e-4f);
    b = present::bracketAt(stamps, 4, 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(b.older, 0);
    QUANTAP_NATIVE_EXPECT_EQ(b.newer, 0);
    b = present::bracketAt(stamps, 4, 2.0);
    QUANTAP_NATIVE_EXPECT_EQ(b.newer, 3);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(b.weight, 1.0f, 1e-6f);
    b = present::bracketAt(stamps, 4, 1.03);
    QUANTAP_NATIVE_EXPECT_EQ(b.newer, 3);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(b.weight, 1.0f, 1e-6f);
    b = present::bracketAt(nullptr, 0, 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(b.older, -1);
    const float older[] = {-60.0f, -INFINITY, -30.0f};
    const float newer[] = {-40.0f, -50.0f, -INFINITY};
    float out[3] = {};
    present::lerpBins(older, newer, 3, 0.25f, out);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(out[0], -55.0f, 1e-4f);
    QUANTAP_NATIVE_EXPECT(std::isinf(out[1]));
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(out[2], -30.0f, 1e-4f);
}

sim::Scenario steady(double rate, int hop, double displayHz) {
    sim::Scenario s;
    s.sampleRate = rate;
    s.hopFrames = hop;
    s.displayHz = displayHz;
    return s;
}

void expectFluid(const sim::Motion& m, double stallPctMax) {
    QUANTAP_NATIVE_EXPECT(m.stallPct <= stallPctMax);
    QUANTAP_NATIVE_EXPECT_DBL(m.skipPct, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(m.backwards, 0);
    QUANTAP_NATIVE_EXPECT_DBL(m.panePct, 0.0);
    QUANTAP_NATIVE_EXPECT(m.maxStep < 1.25);
    QUANTAP_NATIVE_EXPECT(m.maxJerk < 0.75);
    QUANTAP_NATIVE_EXPECT(m.timeJitter < 0.2);
}

void testLegacyReproducesSkipAndStall() {
    const sim::Scenario slow = steady(kPCMRate48000, 256, 120.0);
    const sim::Motion legacy = sim::measure(slow, sim::runLegacy(slow), 0.5);
    QUANTAP_NATIVE_EXPECT(legacy.stallPct > 20.0);
    QUANTAP_NATIVE_EXPECT(legacy.skipPct > 5.0);
    QUANTAP_NATIVE_EXPECT(legacy.maxStep > 2.0);
    QUANTAP_NATIVE_EXPECT(legacy.maxJerk > 2.0);
    expectFluid(sim::measure(slow, sim::runPresented(slow), 0.5), 0.0);
    const sim::Scenario fast = steady(96000.0, 512, 60.0);
    QUANTAP_NATIVE_EXPECT(sim::measure(fast, sim::runLegacy(fast), 0.5).skipPct > 5.0);
    expectFluid(sim::measure(fast, sim::runPresented(fast), 0.5), 0.0);
}

void testPresentedIsFluidAcrossRates() {
    for (const double displayHz : {60.0, 120.0}) {
        for (const int io : {256, 512, 1024}) {
            sim::Scenario s = steady(kPCMRate48000, 256, displayHz);
            s.ioFrames = io;
            expectFluid(sim::measure(s, sim::runPresented(s), 0.5), 0.0);
        }
        const sim::Scenario hi = steady(96000.0, 512, displayHz);
        expectFluid(sim::measure(hi, sim::runPresented(hi), 0.5), 0.0);
    }
}

void testLateBurstsDropsRateChangeAndPause() {
    sim::Scenario late = steady(kPCMRate48000, 256, 120.0);
    late.stallEvery = 0.5;
    late.stallFor = 0.03;
    late.dropChance = 0.05;
    const sim::Motion legacy = sim::measure(late, sim::runLegacy(late), 0.5);
    QUANTAP_NATIVE_EXPECT(legacy.stallPct > 20.0);
    expectFluid(sim::measure(late, sim::runPresented(late), 0.5), 1.0);
    expectFluid(sim::measure(late, sim::runPresented(late), 1.2), 0.5);

    sim::Scenario rate = steady(kPCMRate48000, 256, 120.0);
    rate.rateChangeAt = 2.0;
    rate.rateAfter = 96000.0;
    expectFluid(sim::measure(rate, sim::runPresented(rate), 0.5, 1.95, 2.3), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(sim::measure(rate, sim::runPresented(rate), 0.5).backwards, 0);

    sim::Scenario pause = steady(kPCMRate48000, 256, 120.0);
    pause.seconds = 5.0;
    pause.stallEvery = 2.0;
    pause.stallFor = 0.8;
    const sim::Screen screen = sim::runPresented(pause);
    QUANTAP_NATIVE_EXPECT_EQ(sim::measure(pause, screen, 0.5).backwards, 0);
    expectFluid(sim::measure(pause, screen, 3.2, 3.95, 9.0), 0.0);
}

void testRiseTimeIndependentOfDisplayAndHopRate() {
    double lo = 1e9;
    double hi = -1e9;
    double legacyLo = 1e9;
    double legacyHi = -1e9;
    for (const int io : {256, 512, 1024}) {
        double byDisplay[2] = {};
        for (int d = 0; d < 2; ++d) {
            sim::Scenario s;
            s.alpha = 0.15;
            s.stepAt = 1.0;
            s.seconds = 2.0;
            s.ioFrames = io;
            s.displayHz = d == 0 ? 60.0 : 120.0;
            byDisplay[d] = sim::riseTime(s, sim::runPresented(s));
            const double legacy = sim::riseTime(s, sim::runLegacy(s));
            legacyLo = std::min(legacyLo, legacy);
            legacyHi = std::max(legacyHi, legacy);
            lo = std::min(lo, byDisplay[d]);
            hi = std::max(hi, byDisplay[d]);
        }
        QUANTAP_NATIVE_EXPECT(byDisplay[0] > 0.0);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(byDisplay[0], byDisplay[1], 0.005);
    }
    QUANTAP_NATIVE_EXPECT(lo > 0.030);
    QUANTAP_NATIVE_EXPECT(hi < 0.062);
    QUANTAP_NATIVE_EXPECT(hi - lo < 0.025);
    QUANTAP_NATIVE_EXPECT(legacyHi - legacyLo > 0.05);
}

void testLerpBinsAndPaintDbVectorizedEdgeCases() {
    constexpr int n = 9; // 2 NEON quads + 1 scalar tail
    const float older[n] = {-10.f, -20.f, NAN, -40.f, -50.f, -60.f, -70.f, INFINITY, -90.f};
    const float newer[n] = {-2.f, -4.f, -30.f, -INFINITY, -10.f, -20.f, -30.f, -80.f, -10.f};
    for (float w : {0.25f, 0.75f}) {
        float out[n]{};
        quantapSpectrumPresent::lerpBins(older, newer, n, w, out);
        QUANTAP_NATIVE_EXPECT_FLOAT6(out[0], -10.f + 8.f * w);
        QUANTAP_NATIVE_EXPECT_FLOAT6(out[1], -20.f + 16.f * w);
        if (w < 0.5f) {
            QUANTAP_NATIVE_EXPECT(std::isnan(out[2]));
            QUANTAP_NATIVE_EXPECT_FLOAT6(out[3], -40.f);
            QUANTAP_NATIVE_EXPECT(std::isinf(out[7]));
            QUANTAP_NATIVE_EXPECT(out[7] > 0.f);
        } else {
            QUANTAP_NATIVE_EXPECT_FLOAT6(out[2], -30.f);
            QUANTAP_NATIVE_EXPECT(std::isinf(out[3]));
            QUANTAP_NATIVE_EXPECT(out[3] < 0.f);
            QUANTAP_NATIVE_EXPECT_FLOAT6(out[7], -80.f);
        }
        QUANTAP_NATIVE_EXPECT_FLOAT6(out[4], -50.f + 40.f * w);
        QUANTAP_NATIVE_EXPECT_FLOAT6(out[8], -90.f + 80.f * w);
    }
    // 0.3333333f weight catches contracted scalar tail mismatch on narrow read.
    const float prefixOlder[4] = {-60.f, -20.f, -10.f, -4.f};
    const float prefixNewer[4] = {-40.f, -40.f, -30.f, -8.f};
    float wide[4]{};
    float narrow[2]{};
    quantapSpectrumPresent::lerpBins(prefixOlder, prefixNewer, 4, 0.3333333f, wide);
    quantapSpectrumPresent::lerpBins(prefixOlder, prefixNewer, 2, 0.3333333f, narrow);
    QUANTAP_NATIVE_EXPECT(narrow[0] == wide[0]);
    QUANTAP_NATIVE_EXPECT(narrow[1] == wide[1]);

    const double mags[7] = {1.0, 0.5, 0.0, -0.5, INFINITY, -INFINITY, NAN};
    float raw[7]{};
    quantap_spectrum_fft_raw_db(mags, 7, -120.0, raw);
    QUANTAP_NATIVE_EXPECT_FLOAT6(raw[0], 0.0f);
    QUANTAP_NATIVE_EXPECT(std::fabs(raw[1] - (-6.0205999f)) < 1e-4f);
    for (int i = 2; i < 7; ++i) {
        QUANTAP_NATIVE_EXPECT_FLOAT6(raw[i], -120.0f);
    }
    float grid24[7]{};
    quantap_spectrum_fft_kernel_paint_grid_db(nullptr, mags, 7, -120.0, 24, grid24);
    QUANTAP_NATIVE_EXPECT_FLOAT6(grid24[0], 0.0f);
    for (int i = 2; i < 7; ++i) {
        QUANTAP_NATIVE_EXPECT_FLOAT6(grid24[i], -144.49f);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SpectrumPresentClockPolicyTests) {
    testBallisticBlendFollowsRealTime();
    testBinHzIsCentreOfEachBin();
    testFrameClockStampsByContent();
    testSamplerMonotonicBoundedAndSteady();
    testBracketAndLerp();
    testLegacyReproducesSkipAndStall();
    testPresentedIsFluidAcrossRates();
    testLateBurstsDropsRateChangeAndPause();
    testRiseTimeIndependentOfDisplayAndHopRate();
    testLerpBinsAndPaintDbVectorizedEdgeCases();
}
