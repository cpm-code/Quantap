#include "TapSlidingGridTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
using namespace quantap::sliding_grid_test;

void testFeedFloatSIMDParityCadenceBadAndStrict() {
    const std::vector<float> samples = f16Ramp2048();
    for (int cadenceGood : {0, 1}) {
        StrictSimdScalarPair pair;
        if (!pair) {
            return;
        }
        feedSimdScalar(pair, samples.data(), 1, nullptr, 1, 2048, cadenceGood);
        expectFeedParity(pair.simd, pair.scalar, 0);
    }
}

void testFeedFloatStereoPlanarMatchesTwoPass() {
    const int count = windowFrames() + 512;
    // Distinct channels: shape-bad strays on the left, zero pads on the right.
    std::vector<float> left((size_t)count, gridMaterialLSB());
    std::vector<float> right((size_t)count, gridMaterialLSB());
    for (int i = 64; i < count; i += 97) {
        left[(size_t)i] = kOffUnitDyadicShapeBad;
    }
    for (int i = 128; i < count; i += 211) {
        right[(size_t)i] = 0.0f;
    }
    StrictSimdScalarPair pair;
    if (!pair) {
        return;
    }
    QuantapSlidingGrid* twoPass = quantap_sliding_grid_create();
    if (twoPass == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    feedSimdScalar(pair, left.data(), 1, right.data(), 1, count, 1);
    quantap_sliding_grid_feed_float(twoPass, left.data(), 1, nullptr, 1, count, 1);
    quantap_sliding_grid_feed_float(twoPass, nullptr, 1, right.data(), 1, count, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_state(pair.simd), quantapSlidingStateOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_state(twoPass), quantapSlidingStateOn);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(pair.simd), 0);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_good_run(twoPass) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_zeros(pair.simd), quantap_sliding_grid_depth_pad_zeros(twoPass));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_pad_considered(pair.simd),
        quantap_sliding_grid_depth_pad_considered(twoPass));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_material_strays(pair.simd),
        quantap_sliding_grid_depth_material_strays(twoPass));
    quantap_sliding_grid_destroy(twoPass);
}

void testConfirmCountsCleanWindowsAtCommitAndCaps() {
    const int window = windowFrames();
    const int confirmCap = quantap_grid_thresholds().confirmWindows;
    QUANTAP_NATIVE_EXPECT(confirmCap >= 2);
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    for (int n = 1; n <= confirmCap + 2; ++n) {
        if (n > 1) {
            feedGood(grid, window, gridMaterialLSB());
        }
        quantap_sliding_grid_commit_depth_window(grid);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), std::min(n, confirmCap));
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 24);
    }
}

void testConfirmCounts16AndRestartsWhenTheFoldKindChanges() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    static constexpr struct {
        int use24Material;
        int expectCount;
        int expectBits;
    } kRows[] = {
        {.use24Material = 0, .expectCount = 1, .expectBits = 16},
        {.use24Material = 0, .expectCount = 2, .expectBits = 16},
        {.use24Material = 1, .expectCount = 1, .expectBits = 24},
    };
    for (const auto& row : kRows) {
        feedGood(grid, window, row.use24Material ? gridMaterialLSB() : scaled16Word());
        quantap_sliding_grid_commit_depth_window(grid);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), row.expectCount);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), row.expectBits);
    }
}

void testConfirmResetsAtTheFirstOffSampleAndTheTaintedWindowDoesNotCount() {
    const int window = windowFrames();
    const int confirmCap = quantap_grid_thresholds().confirmWindows;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    for (int i = 0; i < confirmCap; ++i) {
        feedGood(grid, window, gridMaterialLSB());
        quantap_sliding_grid_commit_depth_window(grid);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), confirmCap);
    feedGood(grid, window / 2, gridMaterialLSB());
    feedOne(grid, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 0);
    feedGood(grid, window, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    feedGood(grid, window, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 24);
}

void testConfirmResetsOnModifiedFoldAndKeepsOnShortWindow() {
    const int window = windowFrames();
    const int confirmCap = quantap_grid_thresholds().confirmWindows;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    for (int i = 0; i < confirmCap; ++i) {
        feedGood(grid, window, gridMaterialLSB());
        quantap_sliding_grid_commit_depth_window(grid);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), confirmCap);
    feedGood(grid, 8, scaled16Word());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), confirmCap);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 24);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), confirmCap);
    feedGood(grid, window - 1, scaled16Word());
    feedOne(grid, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 0);
}

void testQueen441ShapedAt96MixGoesOffStrict() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, windowFrames());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    for (int i = 1; i <= 64; ++i) {
        feedOne(grid, f16Sample(i * 37), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
}

void testRateClassifierAPI() {
    static constexpr struct {
        float sample;
        int32_t expect;
    } kRows[] = {
        {.sample = 0.0f, .expect = quantapGridSampleUnknown},
    };
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_float(gridMaterialLSB()), quantapGridSampleGood);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_float(kOffUnitDyadicShapeBad), quantapGridSampleBad);
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_float(row.sample), row.expect);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_sample_rate_kind_integer(f24(0x00100000)), quantapGridSampleGood);
}

void testClassifySIMDParityMatchesScalar() {
    std::vector<float> samples = {
        0.0f,
        gridMaterialLSB(),
        kOffUnitDyadicShapeBad,
        f24(0x00100000),
        f24(0x00123456),
        f16Sample(1234),
        f16Sample(-9000),
        std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN(),
        1.5f,
        1.0f / 32768.f,
        1.0f / 32769.f,
    };
    for (int i = 0; i < 256; ++i) {
        samples.push_back(f24(1000 + i * 37));
        samples.push_back(f16Sample(i * 13 - 4000));
    }
    std::vector<int32_t> simdKinds(samples.size());
    quantap_grid_sample_rate_kinds_float(
        samples.data(), (int32_t)samples.size(), simdKinds.data());
    for (size_t i = 0; i < samples.size(); ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(simdKinds[i], quantap_grid_sample_rate_kind_float(samples[i]));
    }
}

void testFeedFloatSIMDParityMatchesScalar() {
    std::vector<float> samples;
    fillDistortedMaterial(samples, windowFrames() + 512);
    StrictSimdScalarPair pair;
    if (!pair) {
        return;
    }
    feedSimdScalar(pair, samples.data(), 1, nullptr, 1, (int)samples.size(), 1);
    expectFeedParity(pair.simd, pair.scalar, 1);
}

void testFeedFloatInterleavedSIMDParityMatchesScalar() {
    std::vector<float> interleaved;
    fillInterleavedF16Ramp(interleaved, 2048);
    for (int cadenceGood : {0, 1}) {
        StrictSimdScalarPair pair;
        if (!pair) {
            return;
        }
        float* base = interleaved.data();
        feedSimdScalar(pair, base, 2, base + 1, 2, 2048, cadenceGood);
        expectFeedParity(pair.simd, pair.scalar, 1);
    }
}

void testFeedIntegerContiguousSIMDMatchesStridedScalar() {
    std::vector<float> mono = {
        0.0f,
        -0.0f,
        f24(0x00100000),
        f24(-0x00123456),
        f16Sample(12345),
        f16Sample(-32768),
        1.0f / 8388607.f, // non-dyadic -> Bad
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        1.5f,
        -1.25f,
    };
    for (int i = 0; i < 67; ++i) {
        mono.push_back(f24((i - 33) * 257));
    }
    std::vector<float> strided(mono.size() * 2, 0.f);
    for (size_t i = 0; i < mono.size(); ++i) {
        strided[i * 2] = mono[i];
    }
    for (int cadenceGood : {0, 1}) {
        QuantapSlidingGrid* simd = quantap_sliding_grid_create();
        QuantapSlidingGrid* scalar = quantap_sliding_grid_create();
        QUANTAP_NATIVE_EXPECT(simd != nullptr);
        QUANTAP_NATIVE_EXPECT(scalar != nullptr);
        if (simd != nullptr && scalar != nullptr) {
            quantap_sliding_grid_begin_ioproc(simd);
            quantap_sliding_grid_begin_ioproc(scalar);
            quantap_sliding_grid_feed_integer(
                simd, mono.data(), 1, mono.data(), 1, (int)mono.size(), cadenceGood);
            quantap_sliding_grid_feed_integer(
                scalar, strided.data(), 2, strided.data(), 2, (int)mono.size(), cadenceGood);
            expectFeedParity(simd, scalar, 1);
        }
        quantap_sliding_grid_destroy(simd);
        quantap_sliding_grid_destroy(scalar);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridFeedConfirmPolicyTests) {
    testFeedFloatSIMDParityCadenceBadAndStrict();
    testFeedFloatStereoPlanarMatchesTwoPass();
    testConfirmCountsCleanWindowsAtCommitAndCaps();
    testConfirmCounts16AndRestartsWhenTheFoldKindChanges();
    testConfirmResetsAtTheFirstOffSampleAndTheTaintedWindowDoesNotCount();
    testConfirmResetsOnModifiedFoldAndKeepsOnShortWindow();
    testQueen441ShapedAt96MixGoesOffStrict();
    testRateClassifierAPI();
    testClassifySIMDParityMatchesScalar();
    testFeedFloatSIMDParityMatchesScalar();
    testFeedFloatInterleavedSIMDParityMatchesScalar();
    testFeedIntegerContiguousSIMDMatchesStridedScalar();
}
