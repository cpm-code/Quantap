#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"
#include "TapSlidingGridTestHelpers.hpp"

#include <cmath>
#include <vector>

namespace {

using quantap::sliding_grid_test::SlidingGridScope;
using namespace quantap::sliding_grid_test;

void testDepthWindowFollowsLiveReadQuantum() {
    const int window = quantap_sliding_grid_window_frames();
    QUANTAP_NATIVE_EXPECT_EQ(window, 16384);
    QUANTAP_NATIVE_EXPECT_EQ(window, (int)quantapDepthWindowFrames);
    QUANTAP_NATIVE_EXPECT_EQ(window, quantap_grid_depth_window_frames(192000.0));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_thresholds().confirmWindows, 2);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(static_cast<double>(quantap_grid_thresholds().maxMeanResidual), 0.12);

    struct Row {
        double hz;
        int quantum;
    };
    static constexpr Row kRows[] = {
        {kPCMRate44100, 512},
        {kPCMRate48000, 512},
        {88200.0, 1024},
        {96000.0, 1024},
        {176400.0, 2048},
        {192000.0, 2048},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_read_quantum(row.hz), row.quantum);
        const int live = 8 * row.quantum;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_depth_window_frames(row.hz), live);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_depth_window_reached(live - 1, row.hz), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_depth_window_reached(live, row.hz), 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_read_quantum(0.0), 512);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_read_quantum(NAN), 512);
}

void testAllZeroWindowsNeverConfirmButReal16Does() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    const std::vector<float> zeros((size_t)window, 0.0f);
    for (int n = 1; n <= 4; ++n) {
        feedBlock(grid, zeros);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_considered(grid), window);
        quantap_sliding_grid_commit_depth_window(grid);
        QuantapSlidingGridHuntSnapshot snap{};
        quantap_sliding_grid_snapshot_hunt(grid, &snap);
        QUANTAP_NATIVE_EXPECT_EQ(snap.confirmWindows, 0);
        QUANTAP_NATIVE_EXPECT_EQ(snap.lastWindowInformative, 0);
        QUANTAP_NATIVE_EXPECT_EQ(snap.depthFoldedBits, 0);
    }
    std::vector<float> pcm16((size_t)window);
    for (int i = 0; i < window; ++i) {
        const int16_t word = (int16_t)((i * 7919) % 20000 - 10000);
        pcm16[(size_t)i] = (float)word / 32768.f;
    }
    feedBlock(grid, pcm16);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 16);
}

void testRateResetClearsOffDepthResetDoesNot() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 16);
    feedShapeBad(grid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    quantap_sliding_grid_reset_depth(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    quantap_sliding_grid_reset_rate(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_building(grid), 1);
    feedGood(grid, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
}

void testKeepLockInheritsRateResetsDepthOnly() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    const int runBefore = quantap_sliding_grid_good_run(grid);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_material_strays(grid) > 0);
    quantap_sliding_grid_reset_depth(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), runBefore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_material_strays(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_zeros(grid), 0);
}

void testFullResetClearsRateAndDepth() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window);
    quantap_sliding_grid_reset(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_material_strays(grid), 0);
}

void testConfirmIgnoresSparseWindowsAndCountsDenseOnes() {
    const int window = windowFrames();
    const int minConsidered = quantap_grid_thresholds().confirmMinConsidered;
    QUANTAP_NATIVE_EXPECT_EQ(minConsidered, window / 2);
    QUANTAP_NATIVE_EXPECT(minConsidered > 1);
    QUANTAP_NATIVE_EXPECT(minConsidered < window);

    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedOne(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_considered(grid), 1);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(grid), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 0);

    feedGood(grid, minConsidered - 1, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);

    feedGood(grid, minConsidered, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_bits(grid), 24);

    feedGood(grid, 64, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    feedGood(grid, window, gridMaterialLSB());
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 2);

    quantap_sliding_grid_reset_confirm(grid);
    feedGood(grid, window / 4, gridMaterialLSB());
    feedGood(grid, (window * 3) / 4, 1e-30f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_considered(grid), window);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 1);
    feedGood(grid, window / 2, gridMaterialLSB());
    feedGood(grid, window / 2, 1e-30f);
    quantap_sliding_grid_commit_depth_window(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 2);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridMetaPolicyTests) {
    testDepthWindowFollowsLiveReadQuantum();
    testAllZeroWindowsNeverConfirmButReal16Does();
    testRateResetClearsOffDepthResetDoesNot();
    testKeepLockInheritsRateResetsDepthOnly();
    testFullResetClearsRateAndDepth();
    testConfirmIgnoresSparseWindowsAndCountsDenseOnes();
}
