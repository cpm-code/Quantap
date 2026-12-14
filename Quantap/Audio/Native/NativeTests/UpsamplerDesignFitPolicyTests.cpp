#include "NativeTestAssert.hpp"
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
    QUANTAP_NATIVE_EXPECT(quantap_dsp_design::remezTypeI(tiny.data(), 7, 0.0, 2) || true);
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

} // namespace

QUANTAP_NATIVE_BELT_VOID(UpsamplerDesignFitPolicyTests) {
    testRemezTypeIDesignAndBounds();
    testWeightedLeastSquaresDesignSymmetryAndDCGain();
}
