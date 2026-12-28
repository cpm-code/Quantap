#include "TapGridBins.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
#include "TapGridWindowVoterBridge.h"
#include "TapDepthBridge.h"

namespace sub_TapGridWindowVoterBridgePolicyTests {
namespace {

QuantapGridVerdict blankOnGrid() {
    QuantapGridVerdict v{};
    std::memset(&v, 0, sizeof(v));
    v.kind = quantapGridOn;
    v.tapBitDepth = 16;
    return v;
}

void testAbsorbSilenceDoesNotAdvance() {
    QuantapTapGridWindowVoter voter{};
    quantap_tap_grid_window_voter_clear(&voter);
    QuantapGridVerdict silence{};
    std::memset(&silence, 0, sizeof(silence));
    silence.kind = quantapGridSilence;
    silence.samples = 0;
    QuantapGridVerdict outW{};
    int outZ = 0, outC = 0, outD = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_grid_window_voter_absorb(
            &voter, &silence, 16384, 0.95f, &outW, &outZ, &outC, &outD),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(voter.sampleAcc, 0);
    QUANTAP_NATIVE_EXPECT_EQ(voter.commits, 0);
}

void testAbsorbShortPadStaysModified24() {
    // Mirrors AudioFormatAnalyzerGoldenProbeULTests.testWindowVoterShortPadStaysModified24.
    const int window = 16384;
    QuantapTapGridWindowVoter shortV{};
    quantap_tap_grid_window_voter_clear(&shortV);
    QuantapGridVerdict thin = blankOnGrid();
    thin.samples = window;
    thin.padZeros = 100;
    thin.padConsidered = 100;
    thin.padMaterialStrays = 0;
    QuantapGridVerdict outW{};
    int outZ = 0, outC = 0, outD = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_grid_window_voter_absorb(
            &shortV, &thin, window, 0.95f, &outW, &outZ, &outC, &outD),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(outD, quantapTapDepthModified24);
    QUANTAP_NATIVE_EXPECT_EQ(shortV.hasLastDepth, 1);
    QUANTAP_NATIVE_EXPECT_EQ(shortV.lastDepth, quantapTapDepthModified24);
    QUANTAP_NATIVE_EXPECT_EQ(shortV.commits, 1);
    QUANTAP_NATIVE_EXPECT_EQ(shortV.sampleAcc, 0); // reset after commit

    QuantapTapGridWindowVoter full{};
    quantap_tap_grid_window_voter_clear(&full);
    QuantapGridVerdict thick = blankOnGrid();
    thick.samples = window;
    thick.padZeros = window;
    thick.padConsidered = window;
    thick.padMaterialStrays = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_grid_window_voter_absorb(
            &full, &thick, window, 0.95f, &outW, &outZ, &outC, &outD),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(outD, quantapTapDepthPerfect16);
    QUANTAP_NATIVE_EXPECT_EQ(full.lastDepth, quantapTapDepthPerfect16);
}

void testAbsorbOffGridDoesNotAddPadCounters() {
    const int window = 16384;
    QuantapTapGridWindowVoter v{};
    quantap_tap_grid_window_voter_clear(&v);
    QuantapGridVerdict off = blankOnGrid();
    off.kind = quantapGridOff;
    off.samples = window / 2;
    off.padZeros = 500;
    off.padConsidered = 500;
    off.meanBest = 0.3f;
    QuantapGridVerdict outW{};
    int outZ = 0, outC = 0, outD = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_window_voter_absorb(&v, &off, window, 0.95f, &outW, &outZ, &outC, &outD), 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.padZeros, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.padConsidered, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.sampleAcc, window / 2);
}

void testAbsorbUsesAccumulateNotMerge() {
    // Two half-windows: cool+hot blend stays on; voter commits once full.
    const int window = 8192;
    QuantapTapGridWindowVoter v{};
    quantap_tap_grid_window_voter_clear(&v);
    QuantapGridVerdict cool = blankOnGrid();
    cool.samples = 4096;
    cool.meanBest = 0.08f;
    cool.padZeros = 10;
    cool.padConsidered = 4000;
    QuantapGridVerdict outW{};
    int outZ = 0, outC = 0, outD = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_window_voter_absorb(&v, &cool, window, 0.95f, &outW, &outZ, &outC, &outD), 0);
    QuantapGridVerdict hot = blankOnGrid();
    hot.kind = quantapGridOff;
    hot.samples = 4096;
    hot.meanBest = 0.14f;
    hot.padZeros = 10;
    hot.padConsidered = 4000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_window_voter_absorb(&v, &hot, window, 0.95f, &outW, &outZ, &outC, &outD), 1);
    // Blended mean 0.11 → on-grid window in commit (accumulate, not OR).
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outW.meanBest, 0.11f);
    QUANTAP_NATIVE_EXPECT_EQ(outW.kind, quantapGridOn);
}

} // namespace

int runTapGridWindowVoterBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testAbsorbSilenceDoesNotAdvance();
    testAbsorbShortPadStaysModified24();
    testAbsorbOffGridDoesNotAddPadCounters();
    testAbsorbUsesAccumulateNotMerge();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_TapGridWindowVoterBridgePolicyTests

namespace {

QuantapGridVerdict blank() {
    QuantapGridVerdict v{};
    std::memset(&v, 0, sizeof(v));
    v.kind = quantapGridSilence;
    v.tapBitDepth = 24;
    return v;
}

void testAccumulateBlendsMeansDoesNotORCallbackOffGrid() {
    // Mirrors AudioFormatAnalyzerGoldenTests.testAccumulateBlendsMeansDoesNotORCallbackOffGrid.
    QuantapGridVerdict cool = blank();
    cool.kind = quantapGridOn;
    cool.samples = 4096;
    cool.meanBest = 0.08f;
    cool.padZeros = 10;
    cool.padConsidered = 4000;
    cool.tapBitDepth = 24;

    QuantapGridVerdict hot = blank();
    hot.kind = quantapGridOff;
    hot.samples = 4096;
    hot.meanBest = 0.14f;
    hot.padZeros = 10;
    hot.padConsidered = 4000;
    hot.tapBitDepth = 24;

    quantap_grid_accumulate(&cool, &hot);
    QUANTAP_NATIVE_EXPECT_EQ(cool.samples, 8192);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(cool.meanBest, 0.11f);
    QUANTAP_NATIVE_EXPECT_EQ(cool.kind, quantapGridOn);
}

void testAccumulateSustainedHotWindowStaysOffGrid() {
    QuantapGridVerdict a = blank();
    a.kind = quantapGridOff;
    a.samples = 4096;
    a.meanBest = 0.20f;
    QuantapGridVerdict b = a;
    b.meanBest = 0.22f;
    quantap_grid_accumulate(&a, &b);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.meanBest, 0.21f);
    QUANTAP_NATIVE_EXPECT_EQ(a.kind, quantapGridOff);
}

void testAccumulateFloatPCMUnitDyadicStaysOnGrid() {
    QuantapGridVerdict a = blank();
    a.kind = quantapGridOn;
    a.samples = 4096;
    a.meanBest = 0.25f;
    a.messyRate = 0.f;
    a.floatPCMUnitDyadic = 1;
    a.padConsidered = 3000;
    a.padZeros = 12;
    a.padMaterialStrays = 2900;
    a.tapBitDepth = 24;
    QuantapGridVerdict b = a;
    quantap_grid_accumulate(&a, &b);
    QUANTAP_NATIVE_EXPECT_EQ(a.kind, quantapGridOn);
    QUANTAP_NATIVE_EXPECT_EQ(a.floatPCMUnitDyadic, 1);
}

void testAccumulateBimodalHotWindowStaysOnGrid() {
    QuantapGridVerdict a = blank();
    a.kind = quantapGridOff;
    a.samples = 4096;
    a.meanBest = 0.13f;
    a.hitRate = 0.74f;
    a.halfRate = 0.26f;
    a.padConsidered = 3000;
    a.padZeros = 12;
    a.padMaterialStrays = 2900;
    a.tapBitDepth = 24;
    QuantapGridVerdict b = a;
    quantap_grid_accumulate(&a, &b);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.meanBest, 0.13f);
    QUANTAP_NATIVE_EXPECT_EQ(a.kind, quantapGridOn);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.hitRate, 0.74f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.halfRate, 0.26f);
}

void testAccumulateEmptyOtherIsNoop() {
    QuantapGridVerdict a = blank();
    a.kind = quantapGridOn;
    a.samples = 100;
    a.meanBest = 0.05f;
    QuantapGridVerdict empty = blank();
    quantap_grid_accumulate(&a, &empty);
    QUANTAP_NATIVE_EXPECT_EQ(a.samples, 100);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.meanBest, 0.05f);
    QUANTAP_NATIVE_EXPECT_EQ(a.kind, quantapGridOn);
}

void testAccumulateOntoEmptyCopiesOther() {
    QuantapGridVerdict a = blank();
    QuantapGridVerdict other = blank();
    other.kind = quantapGridOff;
    other.samples = 512;
    other.meanBest = 0.3f;
    quantap_grid_accumulate(&a, &other);
    QUANTAP_NATIVE_EXPECT_EQ(a.samples, 512);
    QUANTAP_NATIVE_EXPECT_EQ(a.kind, quantapGridOff);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(a.meanBest, 0.3f);
}

void testAccumulateIsNotMergeOROfKinds() {
    // A merge would OR Off; accumulate re-votes the blended mean on-grid.
    QuantapGridVerdict cool = blank();
    cool.kind = quantapGridOn;
    cool.samples = 4096;
    cool.meanBest = 0.08f;
    cool.padZeros = 10;
    cool.padConsidered = 4000;

    QuantapGridVerdict hot = blank();
    hot.kind = quantapGridOff;
    hot.samples = 4096;
    hot.meanBest = 0.14f;
    hot.padZeros = 10;
    hot.padConsidered = 4000;

    QuantapGridVerdict merged = cool;
    quantap_grid_merge(&merged, &hot);
    QUANTAP_NATIVE_EXPECT_EQ(merged.kind, quantapGridOff);

    QuantapGridVerdict acc = cool;
    quantap_grid_accumulate(&acc, &hot);
    QUANTAP_NATIVE_EXPECT_EQ(acc.kind, quantapGridOn);
}

} // namespace

int runTapGridAccumulatePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testAccumulateBlendsMeansDoesNotORCallbackOffGrid();
    testAccumulateSustainedHotWindowStaysOffGrid();
    testAccumulateFloatPCMUnitDyadicStaysOnGrid();
    testAccumulateBimodalHotWindowStaysOnGrid();
    testAccumulateEmptyOtherIsNoop();
    testAccumulateOntoEmptyCopiesOther();
    testAccumulateIsNotMergeOROfKinds();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(TapGridAccumulatePolicyTests) {
    if (runTapGridAccumulatePolicyTestsBase() != 0) return 1;
    if (sub_TapGridWindowVoterBridgePolicyTests::runTapGridWindowVoterBridgePolicyTests() != 0) return 1;
    return 0;
}
