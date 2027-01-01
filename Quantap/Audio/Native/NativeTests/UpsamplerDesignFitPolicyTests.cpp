#include "NativeTestAssert.hpp"
#include "DSPToneEQ.h"
#include "UpsamplerDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"

#include <cmath>
#include <numeric>
#include <vector>

namespace {

void testRemezTypeIDesignAndBounds() {
    struct Case {
        long length;
        long multiplier;
        double cutoff;
    };
    const Case kValid[] = {
        {15, 2, 0.45},
        {31, 4, 0.25},
        {63, 2, 0.48},
    };
    for (const auto& c : kValid) {
        std::vector<double> taps(static_cast<size_t>(c.length), 0.0);
        const bool ok = quantap_dsp_design::remezTypeI(taps.data(), c.length, c.cutoff, c.multiplier);
        QUANTAP_NATIVE_EXPECT(ok);
        double sum = 0.0;
        for (long i = 0; i < c.length; ++i) {
            const double t = taps[static_cast<size_t>(i)];
            QUANTAP_NATIVE_EXPECT(std::isfinite(t));
            sum += t;
            QUANTAP_NATIVE_EXPECT(
                std::fabs(t - taps[static_cast<size_t>(c.length - 1 - i)]) < 1e-10);
        }
        QUANTAP_NATIVE_EXPECT(std::fabs(sum - static_cast<double>(c.multiplier)) < 0.35 * static_cast<double>(c.multiplier));
    }

    // Degenerate lengths fail closed without writing NaN/Inf.
    std::vector<double> tiny(16, 0.0);
    QUANTAP_NATIVE_EXPECT(!quantap_dsp_design::remezTypeI(tiny.data(), 2, 0.45, 2));
    QUANTAP_NATIVE_EXPECT(!quantap_dsp_design::remezTypeI(tiny.data(), 16, 0.45, 2));
    (void)quantap_dsp_design::remezTypeI(tiny.data(), 7, 0.0, 2);
    for (int i = 0; i < 7; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(tiny[static_cast<size_t>(i)]));
    }
}

void testWeightedLeastSquaresDesignSymmetryAndDCGain() {
    struct Case {
        long length;
        long multiplier;
        double cutoff;
    };
    const Case kCases[] = {
        {15, 2, 0.45},
        {31, 4, 0.25},
        {63, 2, 0.45},
        {127, 4, 0.25},
    };
    for (const auto& c : kCases) {
        std::vector<double> taps(static_cast<size_t>(c.length), 0.0);
        quantap_dsp_design::weightedLeastSquares(taps.data(), c.length, c.multiplier, c.cutoff);
        double sum = 0.0;
        for (long i = 0; i < c.length; ++i) {
            const double t = taps[static_cast<size_t>(i)];
            QUANTAP_NATIVE_EXPECT(std::isfinite(t));
            sum += t;
            QUANTAP_NATIVE_EXPECT(
                std::fabs(t - taps[static_cast<size_t>(c.length - 1 - i)]) < 1e-10);
        }
        QUANTAP_NATIVE_EXPECT(std::fabs(sum - static_cast<double>(c.multiplier)) < 0.15);
    }
}

void testWeightedLeastSquaresKaiserStopbandRejection() {
    constexpr long kLength = 1024;
    constexpr long kMult = 2;
    std::vector<double> taps(static_cast<size_t>(kLength), 0.0);
    quantap_dsp_design::weightedLeastSquares(taps.data(), kLength, kMult, 0.45);
    // Evaluate stopband magnitude at w = 0.75 * pi (well past 0.45 * pi cutoff).
    const double w = 0.75 * 3.14159265358979323846;
    double re = 0.0;
    double im = 0.0;
    for (long i = 0; i < kLength; ++i) {
        re += taps[static_cast<size_t>(i)] * std::cos(w * static_cast<double>(i));
        im -= taps[static_cast<size_t>(i)] * std::sin(w * static_cast<double>(i));
    }
    const double mag = std::hypot(re, im) / static_cast<double>(kMult);
    QUANTAP_NATIVE_EXPECT(mag < 1e-4); // < -80 dB stopband (was ~ -21 dB without window)
    // R3-DSP-2: even tap count must preserve exact Type-II linear-phase symmetry.
    for (long i = 0; i < kLength; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(taps[static_cast<size_t>(i)] - taps[static_cast<size_t>(kLength - 1 - i)]) < 1e-10);
    }
}

double dtftMagNormalized(const std::vector<double>& taps, double normFreq, double gain) {
    // normFreq is in [0, 1] where 1.0 = upsampled Nyquist (omega = pi * normFreq).
    const double w = kDSPPi * normFreq;
    double re = 0.0;
    double im = 0.0;
    const size_t n = taps.size();
    for (size_t i = 0; i < n; ++i) {
        const double ang = w * static_cast<double>(i);
        re += taps[i] * std::cos(ang);
        im -= taps[i] * std::sin(ang);
    }
    return std::hypot(re, im) / gain;
}

void testDeepStopbandKaiserOnLongKernels() {
    constexpr long kLen64k = 65536;
    constexpr long kMult = 16;
    std::vector<double> taps(static_cast<size_t>(kLen64k), 0.0);
    quantap_dsp_make_kaiser_sinc(taps.data(), kLen64k, kMult, 1.0 / static_cast<double>(kMult));
    for (long i = 0; i < kLen64k; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(taps[static_cast<size_t>(i)]));
    }
    // At 64k taps (beta = 16.0), ultrasonic imaging well past 1/16 Nyquist must be <= -145 dB.
    const double passMag = dtftMagNormalized(taps, 0.5 / static_cast<double>(kMult), static_cast<double>(kMult));
    const double stopMag = dtftMagNormalized(taps, 1.25 / static_cast<double>(kMult), static_cast<double>(kMult));
    QUANTAP_NATIVE_EXPECT(std::fabs(passMag - 1.0) < 1e-4);
    QUANTAP_NATIVE_EXPECT(stopMag < 5.6e-8); // < -145 dB
}

void testNyquistAlignedApodizingCutoffAndStopband() {
    constexpr int kLen64k = 65536;
    constexpr int kMult = 16; // 44.1 kHz -> 705.6 kHz
    std::vector<double> taps(static_cast<size_t>(kLen64k), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_kernel_fill(taps.data(), kLen64k, kMult, quantapDSPPhaseApodizing, 0, 0, 0, 0),
        kLen64k);
    // 20.0 kHz on 44.1 kHz master = (20.0 / 22.05) / L; original Nyquist = 1.0 / L.
    const double mag20k = dtftMagNormalized(taps, (20.0 / 22.05) / static_cast<double>(kMult), static_cast<double>(kMult));
    const double magNyq = dtftMagNormalized(taps, 1.0 / static_cast<double>(kMult), static_cast<double>(kMult));
    const double err20kDb = std::fabs(20.0 * std::log10(std::max(mag20k, 1e-18)));
    QUANTAP_NATIVE_EXPECT(err20kDb < 0.01); // flat through 20 kHz
    QUANTAP_NATIVE_EXPECT(magNyq < 5.6e-8); // <= -145 dB deep stopband at original Nyquist (22.05 kHz)
}

void testLinearPhaseEQScaledKaiserBeta() {
    // -96000 Hz selects 16384-tap linear-phase graphic EQ (Kaiser beta = 8.5).
    const int n16k = quantap_tone_graphic_tap_count_for_rate(-96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(n16k, 16384);
    const double hz[5] = {20.0, 100.0, 1000.0, 10000.0, 20000.0};
    const double db[5] = {4.0, 4.0, 0.0, -3.0, -3.0};
    std::vector<double> ir16k(static_cast<size_t>(n16k), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_make(hz, db, 5, -96000.0, ir16k.data()), 1);
    const int oddN = n16k - 1;
    QUANTAP_NATIVE_EXPECT_EQ(ir16k[static_cast<size_t>(oddN)], 0.0);
    for (int i = 0; i < oddN / 2; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(ir16k[static_cast<size_t>(i)] - ir16k[static_cast<size_t>(oddN - 1 - i)]) < 1e-12);
    }
    const auto magDbAt = [&](double fHz) {
        const double norm = fHz / 48000.0; // fs = 96000 Hz -> Nyquist = 48000 Hz
        const double mag = dtftMagNormalized(ir16k, norm, 1.0);
        return 20.0 * std::log10(std::max(mag, 1e-18));
    };
    QUANTAP_NATIVE_EXPECT(std::fabs(magDbAt(100.0) - 4.0) < 0.15);
    QUANTAP_NATIVE_EXPECT(std::fabs(magDbAt(1000.0) - 0.0) < 0.10);
    QUANTAP_NATIVE_EXPECT(std::fabs(magDbAt(10000.0) - (-3.0)) < 0.10);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(UpsamplerDesignFitPolicyTests) {
    testRemezTypeIDesignAndBounds();
    testWeightedLeastSquaresDesignSymmetryAndDCGain();
    testWeightedLeastSquaresKaiserStopbandRejection();
    testDeepStopbandKaiserOnLongKernels();
    testNyquistAlignedApodizingCutoffAndStopband();
    testLinearPhaseEQScaledKaiserBeta();
}
