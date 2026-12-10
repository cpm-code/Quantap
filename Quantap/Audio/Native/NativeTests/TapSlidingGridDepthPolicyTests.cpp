#include "TapSlidingGridTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"

#include <cmath>
#include <cstdint>

namespace {

using namespace quantap::sliding_grid_test;

void testFoldedDepthULPOnlyStraysStillPerfect16() {
    const int window = windowFrames();
    const int32_t ulps[] = {0, 1, 2, 0xFE, 0xFF};
    const int32_t bases[] = {1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 12000, 14000};
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    for (int i = 0; i < window; ++i) {
        feedOne(grid, f24((bases[i % 12] << 8) | ulps[i % 5]));
    }
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_material_strays(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 16);
}

void testRateBadDoesNotClearInFlightDepthBatch() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 50);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_pad_considered(grid) > 0);
    feedShapeBad(grid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_pad_considered(grid) > 0);
}

void testCommitDepthWindowClearsInFlightAccum() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 32, scaled16Word());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_considered(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 0);
}

void testEarly24OnOneMaterialStray() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedOne(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 24);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_pad_considered(grid) > 0);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_pad_considered(grid) < window);
    QuantapSlidingGridHuntSnapshot snap{};
    quantap_sliding_grid_snapshot_hunt(grid, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthFoldedBits, 24);
}

void testFullWindowPadOnlyCommits16AtClose() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window - 1, scaled16FromInt16(1234));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 0);
    feedOne(grid, scaled16FromInt16(5678));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 0);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 16);
}

void testDepthGridBitsAsymmetricPolicy() {
    const int32_t w = windowFrames();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_grid_bits(0, 1, 1, 1, w), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_grid_bits(w - 1, w, 0, w - 1, w), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_grid_bits(w, w, 0, w, w), 16);
    const int32_t highPad = (int32_t)std::floor((float)w * 0.96f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_grid_bits(highPad, w, 1, w, w), 0);
}

void testFoldedDepthResolveCases() {
    const int window = windowFrames();
    struct Row {
        int scaled16;
        int tailMaterial;
        int wantFolded;
    };
    static const Row kRows[] = {
        {1, 0, 16},
        {0, 0, 24},
        {1, 1, 0},
    };
    for (const auto& row : kRows) {
        SlidingGridScope grid;
        if (!grid) {
            return;
        }
        const float sample = row.scaled16 != 0 ? scaled16FromInt16(1234) : gridMaterialLSB();
        if (row.tailMaterial != 0) {
            feedGood(grid, window - 1, sample);
            feedOne(grid, gridMaterialLSB());
        } else {
            feedGood(grid, window, sample);
        }
        if (row.scaled16 != 0 && row.tailMaterial == 0) {
            const int32_t pad = quantap_sliding_grid_depth_pad_zeros(grid);
            const int32_t cons = quantap_sliding_grid_depth_pad_considered(grid);
            const int32_t stray = quantap_sliding_grid_depth_material_strays(grid);
            quantap_sliding_grid_commit_depth_window(grid);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_sliding_grid_depth_grid_bits(pad, cons, stray, cons, window), 16);
        } else {
            quantap_sliding_grid_commit_depth_window(grid);
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_material_strays(grid), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), row.wantFolded);
    }
}

void testLastWindowInformativeClassifiesEveryWindowKind() {
    const int window = windowFrames();
    const int minConsidered = quantap_grid_thresholds().confirmMinConsidered;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    feedOneCommit(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    feedGoodCommit(grid, minConsidered);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    QUANTAP_NATIVE_EXPECT(minConsidered < window);
    feedGoodCommit(grid, minConsidered, scaled16Word());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    feedGoodCommit(grid, window, scaled16Word());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 16);
    feedGood(grid, window - 1, scaled16Word());
    feedOneCommit(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    feedGoodCommit(grid, window);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    feedGood(grid, 40, scaled16Word());
    feedOneCommit(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    feedOneCommit(grid, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    feedGoodCommit(grid, window);
    QuantapSlidingGridHuntSnapshot snap{};
    quantap_sliding_grid_snapshot_hunt(grid, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastWindowInformative, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastWindowInformative, quantap_sliding_grid_last_window_informative(grid));
    quantap_sliding_grid_reset_confirm(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_last_window_informative(nullptr), 0);
}

void testConfirmSparseWindowWithOffStillZeroes() {
    const int window = windowFrames();
    const int confirmCap = quantap_grid_thresholds().confirmWindows;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    for (int i = 0; i < confirmCap; ++i) {
        feedGoodCommit(grid, window);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), confirmCap);
    feedGood(grid, 16);
    feedOne(grid, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
}

void testOffIoprocOdometerCountsClosedOffIOProcsAndSurvivesResets() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 0);
    feedGood(grid, 128);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 0);
    std::vector<float> mixed(33, gridMaterialLSB());
    mixed[16] = kOffUnitDyadicShapeBad;
    feedBlock(grid, mixed);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_votes_step(grid), 1);
    feedGood(grid, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 1);
    quantap_sliding_grid_begin_ioproc(grid);
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 1);
    for (int i = 0; i < 3; ++i) {
        feedShapeBad(grid, 8);
    }
    feedGood(grid, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    for (auto reset :
         {quantap_sliding_grid_reset_rate, quantap_sliding_grid_reset_depth, quantap_sliding_grid_reset_confirm,
          quantap_sliding_grid_reset}) {
        reset(grid);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 4);
    }
    feedOne(grid, kOffUnitDyadicShapeBad);
    feedGood(grid, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 5);
    feedGood(grid, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_total(grid), 5);
}

void testConfirmZeroesOnEveryReset() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    auto arm = [&]() {
        feedGoodCommit(grid, window);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    };
    arm();
    quantap_sliding_grid_reset_confirm(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    for (auto reset :
         {quantap_sliding_grid_reset_rate, quantap_sliding_grid_reset_depth, quantap_sliding_grid_reset}) {
        arm();
        reset(grid);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(nullptr), 0);
    quantap_sliding_grid_reset_confirm(nullptr);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridDepthPolicyTests) {
    testFoldedDepthULPOnlyStraysStillPerfect16();
    testRateBadDoesNotClearInFlightDepthBatch();
    testCommitDepthWindowClearsInFlightAccum();
    testEarly24OnOneMaterialStray();
    testFullWindowPadOnlyCommits16AtClose();
    testDepthGridBitsAsymmetricPolicy();
    testFoldedDepthResolveCases();
    testLastWindowInformativeClassifiesEveryWindowKind();
    testConfirmSparseWindowWithOffStillZeroes();
    testOffIoprocOdometerCountsClosedOffIOProcsAndSurvivesResets();
    testConfirmZeroesOnEveryReset();
}
