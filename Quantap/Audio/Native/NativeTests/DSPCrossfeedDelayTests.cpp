#include "DSPCrossfeedTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include <cstdio>
#include <cinttypes>
#include <limits>

namespace sub_0 {
namespace {

using namespace xfeedtest;

std::vector<double> contralateral(int32_t code, double fs) {
    auto xf = make(fs, code);
    Stereo s = impulseLeft(kImpulseFrames);
    run(xf.get(), s, 4096);
    return s.r;
}

/// Taps the stage loads for delay `d` (samples), read back from the struct.
std::unique_ptr<QuantapCrossfeed> tapsFor(double d) {
    auto owned = std::make_unique<QuantapCrossfeed>();
    QuantapCrossfeed& xf = *owned;
    quantap_crossfeed_prepare(&xf, kPCMRate48000);
    xf.delay = d;
    xf.tapDelay = -1;
    // One slew step with zero step size reloads taps for the current delay.
    xf.slewLeft = 2;
    xf.delayTo = d;
    xf.gbTo = xf.gb;
    xf.bTo = xf.b;
    xf.a1To = xf.a1;
    xf.depthTo = xf.depth;
    xf.fadeAt = xf.fadeGoal = xf.fadeFrames;
    xf.weight = 1;
    xf.primed = 1;
    double l = 0, r = 0;
    quantap_crossfeed_process(&xf, &l, &r, 1);
    return owned;
}

void testContralateralGroupDelayIsTauEveryPresetAndRate() {
    double worstUs = 0;
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const double gdSeconds = groupDelayDC(contralateral(p, fs)) / fs;
            const double errUs = std::fabs(gdSeconds - d.tauSeconds) * 1e6;
            worstUs = std::max(worstUs, errUs);
            std::fprintf(stderr, "crossfeed delay %6.0f Hz preset %d: %.4f us (want %.0f us, err %.2e us)\n",
                         fs, p, gdSeconds * 1e6, d.tauSeconds * 1e6, errUs);
            QUANTAP_NATIVE_EXPECT(errUs < 0.01);
        }
    }
    std::fprintf(stderr, "crossfeed delay worst error: %.2e us\n", worstUs);
}

void testGroupDelayIndependentOfBlockSize() {
    for (int block : {1, 33, 4096}) {
        auto xf = make(96000, 3);
        Stereo s = impulseLeft(kImpulseFrames);
        run(xf.get(), s, block);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(groupDelayDC(s.r) / 96000, 310e-6, 1e-11);
    }
}

void testLagrangeTapsSumToOneAndReproduceLines() {
    for (double d = 0; d < 12; d += 0.0625) {
        const auto xf = tapsFor(d);
        double sum = 0, first = 0;
        for (int j = 0; j < 4; ++j) {
            sum += xf->taps[j];
            first += xf->taps[j] * (double)(xf->tapBase + (uint32_t)j);
        }
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(sum, 1.0, 1e-14);
        // A ramp delayed by d: Σ h_j·(base + j) = d.
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(first, d, 1e-12);
    }
}

void testLagrangeWindowIsCentred() {
    for (double d = 1; d < 12; d += 0.25) {
        const auto xf = tapsFor(d);
        const double node = d - (double)xf->tapBase;
        QUANTAP_NATIVE_EXPECT(node >= 1);
        QUANTAP_NATIVE_EXPECT(node < 2);
    }
    QUANTAP_NATIVE_EXPECT_EQ(tapsFor(0.4)->tapBase, 0u);
}

void testIntegerDelayIsPureShift() {
    for (int k = 0; k < 10; ++k) {
        const auto xf = tapsFor((double)k);
        for (int j = 0; j < 4; ++j) {
            const double want = (xf->tapBase + (uint32_t)j == (uint32_t)k) ? 1.0 : 0.0;
            QUANTAP_NATIVE_EXPECT_NEAR_EPS(xf->taps[j], want, 1e-15);
        }
    }
}

void testTapsContinuousAcrossIntegerBoundary() {
    for (int k = 1; k < 10; ++k) {
        const auto below = tapsFor((double)k - 1e-9);
        const auto at = tapsFor((double)k);
        // Compare as kernels over absolute offsets: the window moves but the kernel does not jump.
        double kb[16] = {}, ka[16] = {};
        for (int j = 0; j < 4; ++j) {
            kb[below->tapBase + (uint32_t)j] = below->taps[j];
            ka[at->tapBase + (uint32_t)j] = at->taps[j];
        }
        double worst = 0;
        for (int i = 0; i < 16; ++i) worst = std::max(worst, std::fabs(ka[i] - kb[i]));
        QUANTAP_NATIVE_EXPECT(worst < 1e-7);
    }
}

void testFractionalDelayErrorBelowMinus46dB() {
    double worst = -400;
    for (double fs : {kPCMRate44100, kPCMRate48000, kPCMRate96000}) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const std::vector<double> h = contralateral(p, fs);
            for (double f = 100; f <= 20000; f += 100) {
                const double err = std::abs(dft(h, f, fs) - idealCross(d, f));
                worst = std::max(worst, dB(err));
            }
        }
    }
    std::fprintf(stderr, "crossfeed Lagrange error vs ideal delay (re side): %.1f dB\n", worst);
    QUANTAP_NATIVE_EXPECT(worst < -46);
}

void testDelayHoldsAtTopRate() {
    const QuantapCrossfeedDesign d = design(3, 768000);
    // The 2nd-order 950 Hz low-pass alone carries ~215 µs at 768 kHz; the line adds the other ~95 µs.
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.delaySamples, (310e-6 - 1 / (768000 * d.w0)) * 768000, 1e-9);
    QUANTAP_NATIVE_EXPECT(d.delaySamples > 40);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(groupDelayDC(contralateral(3, 768000)) / 768000, 310e-6, 1e-11);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedDelayTests) {
    testContralateralGroupDelayIsTauEveryPresetAndRate();
    testGroupDelayIndependentOfBlockSize();
    testLagrangeTapsSumToOneAndReproduceLines();
    testLagrangeWindowIsCentred();
    testIntegerDelayIsPureShift();
    testTapsContinuousAcrossIntegerBoundary();
    testFractionalDelayErrorBelowMinus46dB();
    testDelayHoldsAtTopRate();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace xfeedtest;

struct Golden {
    const char* name;
    double fs;
    int32_t code;
    uint64_t hash;
};

// Captured from this implementation; any change to the maths or ramps moves them.
constexpr Golden kGoldens[] = {
    {"subtle 44.1k", kPCMRate44100, 1, 0x3c28678c2314885eULL},
    {"natural 48k", kPCMRate48000, 2, 0xa8d89e0054709808ULL},
    {"wide 96k", 96000, 3, 0xc8d0c21b87d78ed2ULL},
    {"wide+bass 192k", 192000, 7, 0xece0f95f81496353ULL},
    {"natural+bass 384k", 384000, 6, 0x53ae68dc29c30a7dULL},
};

Stereo goldenInput(double fs) {
    Stereo s = noise(8192, 2026);
    const Stereo tone = sine(8192, 440, fs, 0.25, -0.1);
    for (size_t i = 0; i < s.l.size(); ++i) {
        s.l[i] = 0.5 * s.l[i] + tone.l[i];
        s.r[i] = 0.5 * s.r[i] + tone.r[i];
    }
    return s;
}

void expectGolden(const char* name, uint64_t got, uint64_t want) {
    if (got != want) std::fprintf(stderr, "crossfeed golden %s: 0x%016" PRIx64 "ULL\n", name, got);
    QUANTAP_NATIVE_EXPECT_EQ(got, want);
}

void testSteadyOutputMatchesGoldens() {
    for (const Golden& g : kGoldens) {
        auto xf = make(g.fs, g.code);
        Stereo s = goldenInput(g.fs);
        run(xf.get(), s, 512);
        expectGolden(g.name, fnv(s), g.hash);
    }
}

void testTransitionSequenceMatchesGolden() {
    auto xf = make(kPCMRate48000, 0);
    Stereo s = goldenInput(kPCMRate48000);
    run(xf.get(), s, 256, 0, 1000);
    quantap_crossfeed_request(xf.get(), 1);
    run(xf.get(), s, 256, 1000, 3000);
    quantap_crossfeed_request(xf.get(), 7);
    run(xf.get(), s, 256, 3000, 5500);
    quantap_crossfeed_request(xf.get(), 0);
    run(xf.get(), s, 256, 5500, 8192);
    expectGolden("transition 48k", fnv(s), 0x2d9df956e2256a13ULL);
}

void testGoldenSamples() {
    auto xf = make(kPCMRate48000, 2);
    Stereo s = impulseLeft(64);
    run(xf.get(), s, 64);
    const QuantapCrossfeedDesign d = design(2, kPCMRate48000);
    // Contralateral impulse: the first sample is g·b²·h0 where h0 is tap 0 of the delay.
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(s.l[0] + s.r[0], 1.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(s.r[0], d.gb * d.b * xf->taps[0] * (xf->tapBase == 0 ? 1.0 : 0.0), 1e-15);
    double sum = 0;
    for (double x : s.r) sum += x;
    QUANTAP_NATIVE_EXPECT(sum > 0);
    QUANTAP_NATIVE_EXPECT(sum < d.crossGain);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedGoldenTests) {
    testSteadyOutputMatchesGoldens();
    testTransitionSequenceMatchesGolden();
    testGoldenSamples();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace xfeedtest;

void testCodeMakeRoundTripsEveryPresetAndBass() {
    for (int32_t p = 1; p <= 3; ++p) {
        for (int32_t bass = 0; bass <= 1; ++bass) {
            const int32_t code = quantap_crossfeed_code_make(p, bass);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_preset(code), p);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_bass_centre(code), bass);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_clamp(code), code);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(quantapCrossfeedWide, 1), 7);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(quantapCrossfeedSubtle, 5), 5);
}

void testCodeOffDropsBassBit() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(quantapCrossfeedOff, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_clamp(quantapCrossfeedBassCentre), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_bass_centre(quantapCrossfeedBassCentre), 0);
}

void testCodeClampDropsUnknownBitsAndBadPresets() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_clamp(0x7f2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_clamp(-1), 7);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(4, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(-3, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_code_make(99, 1), 0);
}

void testRestoreWithoutSavedRowIsOff() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(0, 3), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(0, 0), 0);
}

void testRestoreKeepsSavedCodeClamped() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(1, 6), 6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(1, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(1, 0x101), 1);
}

void testPresetTable() {
    const QuantapCrossfeedDesign s = design(quantapCrossfeedSubtle, kPCMRate48000);
    const QuantapCrossfeedDesign n = design(quantapCrossfeedNatural, kPCMRate48000);
    const QuantapCrossfeedDesign w = design(quantapCrossfeedWide, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_DBL(s.tauSeconds, 220e-6);
    QUANTAP_NATIVE_EXPECT_DBL(s.cutoffHz, 1100.0);
    QUANTAP_NATIVE_EXPECT_DBL(s.feedRatio, std::pow(10.0, -9.0 / 20.0));
    QUANTAP_NATIVE_EXPECT_DBL(n.tauSeconds, 261e-6);
    QUANTAP_NATIVE_EXPECT_DBL(n.cutoffHz, 1000.0);
    QUANTAP_NATIVE_EXPECT_DBL(n.feedRatio, std::pow(10.0, -6.5 / 20.0));
    QUANTAP_NATIVE_EXPECT_DBL(w.tauSeconds, 310e-6);
    QUANTAP_NATIVE_EXPECT_DBL(w.cutoffHz, 950.0);
    QUANTAP_NATIVE_EXPECT_DBL(w.feedRatio, std::pow(10.0, -5.0 / 20.0));
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(s.feedRatio), -9.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(n.feedRatio), -6.5, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(w.feedRatio), -5.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ(s.preset, 1);
    QUANTAP_NATIVE_EXPECT_EQ(w.preset, 3);
}

void testCrossGainIsFeedRatioOverOnePlus() {
    for (int32_t p : kPresets) {
        const QuantapCrossfeedDesign d = design(p, 96000);
        QUANTAP_NATIVE_EXPECT_DBL(d.crossGain, d.feedRatio / (1 + d.feedRatio));
        QUANTAP_NATIVE_EXPECT_DBL(d.gb, d.crossGain * d.b);
        // Hard-left DC: contra / ipsi = g / (1 − g) = gx.
        QUANTAP_NATIVE_EXPECT_DBL(d.crossGain / (1 - d.crossGain), d.feedRatio);
    }
}

void testLowPassCoefficientsMatchBilinearClosedForm() {
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const double w0 = std::tan(M_PI * d.cutoffHz / fs) / std::sqrt(std::sqrt(2.0) - 1.0);
            QUANTAP_NATIVE_EXPECT_DBL(d.w0, w0);
            QUANTAP_NATIVE_EXPECT_DBL(d.a1, (w0 - 1) / (w0 + 1));
            QUANTAP_NATIVE_EXPECT_DBL(d.b, w0 / (1 + w0));
            // Unity DC gain: b·2 / (1 + a1) = 1.
            QUANTAP_NATIVE_EXPECT_DBL(2 * d.b / (1 + d.a1), 1.0);
            // Stable pole.
            QUANTAP_NATIVE_EXPECT(std::fabs(d.a1) < 1);
        }
    }
}

void testDelayPlusLowPassDelayEqualsTau() {
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const double lowPass = 1 / (fs * d.w0);
            QUANTAP_NATIVE_EXPECT(d.delaySamples > 0);
            QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.delaySamples / fs + lowPass, d.tauSeconds, 1e-15);
        }
    }
}

void testDelayStaysInsideRingAndOneMillisecond() {
    const double rates[] = {kPCMRate44100, kPCMRate192000, kPCMRate384000, kPCMRate768000, 1e9};
    for (double fs : rates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            QUANTAP_NATIVE_EXPECT(d.delaySamples <= quantap_crossfeed_max_delay_seconds() * d.sampleRate + 1e-9);
            QUANTAP_NATIVE_EXPECT(d.delaySamples + 4 < QuantapCrossfeed::kRing - 8);
        }
    }
}

void testRateClampedToStageRange() {
    QUANTAP_NATIVE_EXPECT_DBL(design(2, 0).sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_DBL(design(2, -5).sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_DBL(design(2, std::numeric_limits<double>::quiet_NaN()).sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_DBL(design(2, 1e9).sampleRate, 768000.0);
    QUANTAP_NATIVE_EXPECT_DBL(design(2, std::numeric_limits<double>::infinity()).sampleRate, 768000.0);
    QUANTAP_NATIVE_EXPECT_DBL(design(2, kPCMRate44100).sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(std::isfinite(design(3, 8000).a1));
}

void testOffDesignIsInactiveWithZeroGain() {
    const QuantapCrossfeedDesign d = design(quantapCrossfeedOff | quantapCrossfeedBassCentre, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(d.active, 0);
    QUANTAP_NATIVE_EXPECT_EQ(d.preset, 0);
    QUANTAP_NATIVE_EXPECT_DBL(d.gb, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(d.crossGain, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(d.bassDepth, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(d.delaySamples, 0.0);
}

void testBassCentreDepthOnlyWithBassBit() {
    QUANTAP_NATIVE_EXPECT_DBL(design(2, kPCMRate48000).bassDepth, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(design(2 | quantapCrossfeedBassCentre, kPCMRate48000).bassDepth, 0.8);
    // Bass bit does not change the cross path.
    const QuantapCrossfeedDesign a = design(3, 96000);
    const QuantapCrossfeedDesign b = design(3 | quantapCrossfeedBassCentre, 96000);
    QUANTAP_NATIVE_EXPECT_DBL(a.gb, b.gb);
    QUANTAP_NATIVE_EXPECT_DBL(a.a1, b.a1);
    QUANTAP_NATIVE_EXPECT_DBL(a.delaySamples, b.delaySamples);
}

void testBassLowPassIs100HzBilinear() {
    for (double fs : kRates) {
        const QuantapCrossfeedDesign d = design(1 | quantapCrossfeedBassCentre, fs);
        const double w0 = std::tan(M_PI * 100 / fs);
        QUANTAP_NATIVE_EXPECT_DBL(d.bassA1, (w0 - 1) / (w0 + 1));
        QUANTAP_NATIVE_EXPECT_DBL(d.bassB, w0 / (1 + w0));
        // −3 dB at 100 Hz for the low-pass itself.
        const double w = 2 * M_PI * 100 / fs;
        const Cx z1 = std::polar(1.0, -w);
        const double mag = std::abs(d.bassB * (1.0 + z1) / (1.0 + d.bassA1 * z1));
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(mag), -3.0103, 1e-3);
    }
}

void testBassShelfTableMatchesDesign() {
    const QuantapCrossfeedDesign d = design(2 | quantapCrossfeedBassCentre, kPCMRate48000);
    const double hz[] = {10, 20, 50, 100, 200, 500, 1000};
    const double want[] = {-13.05, -11.14, -6.35, -2.84, -0.93, -0.16, -0.04};
    for (int i = 0; i < 7; ++i) QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(std::abs(idealBassSide(d, hz[i]))), want[i], 0.01);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(std::abs(idealBassSide(d, 0))), dB(0.2), 1e-9);
}

void testDesignNullOutIsSafe() {
    quantap_crossfeed_design(2, kPCMRate48000, nullptr);
    QUANTAP_NATIVE_EXPECT(true);
}

void testTimingConstants() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_crossfeed_fade_seconds(), 0.015);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_crossfeed_slew_seconds(), 0.020);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_crossfeed_max_delay_seconds(), 0.001);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedMathTests) {
    testCodeMakeRoundTripsEveryPresetAndBass();
    testCodeOffDropsBassBit();
    testCodeClampDropsUnknownBitsAndBadPresets();
    testRestoreWithoutSavedRowIsOff();
    testRestoreKeepsSavedCodeClamped();
    testPresetTable();
    testCrossGainIsFeedRatioOverOnePlus();
    testLowPassCoefficientsMatchBilinearClosedForm();
    testDelayPlusLowPassDelayEqualsTau();
    testDelayStaysInsideRingAndOneMillisecond();
    testRateClampedToStageRange();
    testOffDesignIsInactiveWithZeroGain();
    testBassCentreDepthOnlyWithBassBit();
    testBassLowPassIs100HzBilinear();
    testBassShelfTableMatchesDesign();
    testDesignNullOutIsSafe();
    testTimingConstants();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using namespace xfeedtest;

/// Left-only impulse through a freshly snapped preset: {ipsilateral, contralateral}.
Stereo impulseResponse(int32_t code, double fs, int frames = kImpulseFrames) {
    auto xf = make(fs, code);
    Stereo s = impulseLeft(frames);
    run(xf.get(), s, 4096);
    return s;
}

void testMonoBitExactEveryPresetRateAndBass() {
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            for (int32_t bass = 0; bass <= 1; ++bass) {
                auto xf = make(fs, quantap_crossfeed_code_make(p, bass));
                const Stereo in = mono(4096, (uint32_t)(fs + p * 10 + bass));
                Stereo out = in;
                run(xf.get(), out, 512);
                QUANTAP_NATIVE_EXPECT(sameBits(in, out));
            }
        }
    }
}

void testMidSumUnchangedForStereo() {
    auto xf = make(kPCMRate48000, 3 | quantapCrossfeedBassCentre);
    const Stereo in = noise(8192, 11);
    Stereo out = in;
    run(xf.get(), out, 256);
    double worst = 0;
    for (size_t i = 0; i < in.l.size(); ++i) {
        worst = std::max(worst, std::fabs((out.l[i] + out.r[i]) - (in.l[i] + in.r[i])));
    }
    QUANTAP_NATIVE_EXPECT(worst < 2e-15);
}

void testHardLeftDCContraOverIpsiIsFeedRatio() {
    for (int32_t p : kPresets) {
        const Stereo h = impulseResponse(p, kPCMRate48000);
        const double ipsi = dft(h.l, 0, kPCMRate48000).real();
        const double contra = dft(h.r, 0, kPCMRate48000).real();
        const QuantapCrossfeedDesign d = design(p, kPCMRate48000);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(contra, d.crossGain, 1e-9);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(ipsi, 1 - d.crossGain, 1e-9);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(contra / ipsi), dB(d.feedRatio), 1e-6);
    }
}

void testContralateralMatchesAnalyticModel() {
    const double hz[] = {20, 100, 300, 700, 1000, 2000};
    double worst = 0;
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const Stereo h = impulseResponse(p, fs);
            for (double f : hz) {
                const double got = dB(std::abs(dft(h.r, f, fs)));
                const double want = dB(std::abs(idealCross(d, f)));
                worst = std::max(worst, std::fabs(got - want));
            }
        }
    }
    std::fprintf(stderr, "crossfeed contralateral vs model ≤2 kHz: %.5f dB\n", worst);
    QUANTAP_NATIVE_EXPECT(worst < 0.003);
}

void testIpsilateralMatchesAnalyticModel() {
    const double hz[] = {20, 200, 1000, 3000, 8000, 15000};
    double worst = 0;
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const Stereo h = impulseResponse(p, fs);
            for (double f : hz) {
                const double got = dB(std::abs(dft(h.l, f, fs)));
                const double want = dB(std::abs(1.0 - idealCross(d, f)));
                worst = std::max(worst, std::fabs(got - want));
            }
        }
    }
    std::fprintf(stderr, "crossfeed ipsilateral vs model: %.5f dB\n", worst);
    QUANTAP_NATIVE_EXPECT(worst < 0.03);
}

void testCutoffIsThreeDecibelsDownOnCrossPath() {
    for (double fs : kRates) {
        for (int32_t p : kPresets) {
            const QuantapCrossfeedDesign d = design(p, fs);
            const Stereo h = impulseResponse(p, fs);
            const double dc = std::abs(dft(h.r, 0, fs));
            const double atFc = std::abs(dft(h.r, d.cutoffHz, fs));
            QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(atFc / dc), -3.0103, 0.005);
        }
    }
}

void testHighFrequencyCrossfeedIsSmall() {
    for (int32_t p : kPresets) {
        const Stereo h = impulseResponse(p, kPCMRate44100);
        const double contra = std::abs(dft(h.r, 15000, kPCMRate44100));
        const double ipsi = std::abs(dft(h.l, 15000, kPCMRate44100));
        QUANTAP_NATIVE_EXPECT(dB(contra / ipsi) < -25);
        QUANTAP_NATIVE_EXPECT(std::fabs(dB(ipsi)) < 0.5);
    }
}

void testNyquistIsUntouched() {
    for (double fs : {kPCMRate44100, kPCMRate96000, kPCMRate384000}) {
        const Stereo h = impulseResponse(2, fs);
        QUANTAP_NATIVE_EXPECT(std::abs(dft(h.r, fs / 2, fs)) < 1e-9);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(std::abs(dft(h.l, fs / 2, fs)), 1.0, 1e-9);
    }
}

void testStepSettlesToFeedRatio() {
    auto xf = make(kPCMRate48000, 2);
    Stereo s{std::vector<double>(kPCMIntRate48000, 1.0), std::vector<double>(kPCMIntRate48000, 0.0)};
    run(xf.get(), s, 1000);
    const QuantapCrossfeedDesign d = design(2, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(s.r.back(), d.crossGain, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(s.l.back(), 1 - d.crossGain, 1e-12);
    // First-order low-pass: the step never overshoots.
    for (double x : s.r) QUANTAP_NATIVE_EXPECT(x <= d.crossGain + 1e-12);
}

void testBassCentreShelfMeasured() {
    const double fs = kPCMRate48000;
    const int32_t plain = 2;
    const int32_t bass = 2 | quantapCrossfeedBassCentre;
    auto sideResponse = [fs](int32_t code, double f) {
        auto xf = make(fs, code);
        Stereo s{std::vector<double>(1 << 17, 0.0), std::vector<double>(1 << 17, 0.0)};
        s.l[0] = 0.5;
        s.r[0] = -0.5;
        run(xf.get(), s, 4096);
        std::vector<double> side(s.l.size());
        for (size_t i = 0; i < side.size(); ++i) side[i] = s.l[i] - s.r[i];
        return dft(side, f, fs);
    };
    const QuantapCrossfeedDesign d = design(bass, fs);
    for (double f : {10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0}) {
        const Cx ratio = sideResponse(bass, f) / sideResponse(plain, f);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(dB(std::abs(ratio)), dB(std::abs(idealBassSide(d, f))), 0.002);
    }
}

void testBassCentreBarelyTouchesHighFrequencies() {
    const double fs = 96000;
    auto a = make(fs, 3);
    auto b = make(fs, 3 | quantapCrossfeedBassCentre);
    Stereo x = sine(96000, 8000, fs, 1, 0);
    Stereo y = x;
    run(a.get(), x, 1024);
    run(b.get(), y, 1024);
    double worst = 0;
    for (size_t i = static_cast<size_t>(kPCMIntRate48000); i < x.l.size(); ++i) worst = std::max(worst, std::fabs(x.l[i] - y.l[i]));
    // About β·|LP100(8 kHz)|/2 ≈ 0.005 of a full-scale side: under 0.1 dB.
    QUANTAP_NATIVE_EXPECT(worst < 0.01);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedResponseTests) {
    testMonoBitExactEveryPresetRateAndBass();
    testMidSumUnchangedForStereo();
    testHardLeftDCContraOverIpsiIsFeedRatio();
    testContralateralMatchesAnalyticModel();
    testIpsilateralMatchesAnalyticModel();
    testCutoffIsThreeDecibelsDownOnCrossPath();
    testHighFrequencyCrossfeedIsSmall();
    testNyquistIsUntouched();
    testStepSettlesToFeedRatio();
    testBassCentreShelfMeasured();
    testBassCentreBarelyTouchesHighFrequencies();
}

} // namespace sub_3
