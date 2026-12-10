#include "TapSlidingGridTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"

#include <cmath>
#include <vector>

namespace {
using namespace quantap::sliding_grid_test;

void testIoprocYesWithSomeOffUnitDyadicMarksScrubDot() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedBlock(grid, std::vector<float>(4, kOffUnitDyadicShapeBad));
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_saw_off_unit_dyadic(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_votes_step(grid), 0);
    feedBlock(grid, std::vector<float>(8, 0.0f));
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_saw_off_unit_dyadic(grid), 1);
    feedBlock(grid, std::vector<float>(3, kOffUnitDyadicShapeBad));
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_saw_off_unit_dyadic(grid), 1);
}

void testIoprocVoteIsNoOnOneOffUnitDyadicSample() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedOne(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_votes_step(grid), 0);
    feedBlock(grid, {kOffUnitDyadicShapeBad});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_votes_step(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), 0);
}

void testIOProcFirstOffIsTheEarliestLane() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), -1);
    feedBlock(grid, {0.0f, kOffUnitDyadicShapeBad, 0.0f, kOffUnitDyadicShapeBad, 0.0f});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), 1);
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), -1);
}

void testOneOffSamplePaintsOffWhileBuildingAndWhileOn() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedShapeBad(grid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_building(grid), 0);
    SlidingGridScope onGrid;
    if (!onGrid) {
        return;
    }
    feedGood(onGrid, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(onGrid), 1);
    feedShapeBad(onGrid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(onGrid), 1);
}

void testLaterGoodSampleInTheSameIOProcStaysOff() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 32);
    const float samples[] = {kOffUnitDyadicShapeBad, gridMaterialLSB()};
    QuantapIOProcBlockVerdict verdict{};
    quantap_sliding_grid_begin_ioproc(grid);
    quantap_sliding_grid_feed_ioproc_block(grid, samples, 2, 1, &verdict);
    QUANTAP_NATIVE_EXPECT_EQ(verdict.dyOff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 0);
}

void testCleanIOProcAfterAnOffOnePaintsOn() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 16);
    feedShapeBad(grid, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    feedGood(grid, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), -1);
}

void testLockIoprocCountStaysOnTheLandedRate() {
    static constexpr struct {
        int offRun;
        int budget;
        int used;
    } kNullApi[] = {
        {.offRun = 0, .budget = 0, .used = 0},
    };
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(nullptr), kNullApi[0].offRun);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(nullptr), kNullApi[0].budget);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(nullptr), kNullApi[0].used);
    quantap_sliding_grid_note_lock(nullptr);
    quantap_sliding_grid_presented_ioproc(nullptr);
    quantap_sliding_grid_set_ioproc_budget(nullptr, 21);
    quantap_sliding_grid_set_budget_ioproc_used(nullptr, 4);

    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    const std::vector<float> bad(4, kOffUnitDyadicShapeBad);
    const std::vector<float> clean(8, 0.0f);
    quantap_sliding_grid_set_ioproc_budget(grid, 21);
    beginIoprocPresented(grid);
    feedBlock(grid, bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(grid), 21);
    quantap_sliding_grid_set_budget_ioproc_used(grid, -5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 0);
    quantap_sliding_grid_set_budget_ioproc_used(grid, 2000000000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 1000000000);
    quantap_sliding_grid_set_budget_ioproc_used(grid, 2);
    quantap_sliding_grid_begin_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 1);
    beginIoprocPresented(grid);
    feedBlock(grid, bad);
    beginIoprocPresented(grid);
    feedOne(grid, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 3);
    beginIoprocPresented(grid);
    feedBlock(grid, clean);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    quantap_sliding_grid_note_lock(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(grid), 21);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 2);
    quantap_sliding_grid_set_ioproc_budget(grid, 5);
    quantap_sliding_grid_set_budget_ioproc_used(grid, 9);
    beginIoprocPresented(grid);
    feedBlock(grid, clean);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(grid), 21);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 2);
    quantap_sliding_grid_reset(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(grid), 21);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 2);
    quantap_sliding_grid_note_lock(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    beginIoprocPresented(grid);
    feedBlock(grid, bad);
    quantap_sliding_grid_presented_ioproc(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 4);
    quantap_sliding_grid_set_ioproc_budget(grid, 5);
    quantap_sliding_grid_set_budget_ioproc_used(grid, 1);
    quantap_sliding_grid_note_lock(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(grid), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(grid), 1);
    quantap_sliding_grid_reset_depth(grid);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(grid), 2);

    SlidingGridScope fresh;
    if (!fresh) {
        return;
    }
    quantap_sliding_grid_set_ioproc_budget(fresh, 21);
    beginIoprocPresented(fresh);
    quantap_sliding_grid_presented_ioproc(fresh);
    quantap_sliding_grid_set_budget_ioproc_used(fresh, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(fresh), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(fresh), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(fresh), 21);
    quantap_sliding_grid_set_ioproc_budget(fresh, -4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(fresh), 0);
    quantap_sliding_grid_reset_rate(fresh);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_ioproc_run(fresh), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_budget(fresh), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_budget_ioproc_used(fresh), 0);
}

void testLiveRateHopResetsGoodRunAndScalesTheDepthWindow() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 100);
    static constexpr struct {
        double hz;
        int32_t goodRun;
        int window;
        int checkKept;
    } kHopRows[] = {
        {.hz = 192000.0, .goodRun = 100, .window = 16384, .checkKept = 0},
        {.hz = 192000.4, .goodRun = 100, .window = -1, .checkKept = 0},
        {.hz = kPCMRate44100, .goodRun = 0, .window = 4096, .checkKept = 0},
    };
    for (const auto& row : kHopRows) {
        quantap_sliding_grid_set_live_rate(grid, row.hz);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), row.goodRun);
        if (row.hz == kPCMRate44100) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_pad_considered(grid), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(grid), 0);
        }
        if (row.window > 0) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_live_window_frames(grid), row.window);
        }
    }
    feedGood(grid, 50);
    quantap_sliding_grid_set_live_rate(grid, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_live_window_frames(grid), 4096);
    feedGood(grid, 10);
    const int32_t kept = quantap_sliding_grid_good_run(grid);
    quantap_sliding_grid_set_live_rate(grid, 0.0);
    quantap_sliding_grid_set_live_rate(grid, NAN);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), kept);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_live_window_frames(grid), 4096);
    feedGood(grid, 5000, scaled16FromInt16(1234));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 4096);

    auto bitsScenario = [](QuantapSlidingGrid* bits) {
        quantap_sliding_grid_set_live_rate(bits, kPCMRate44100);
        const int live = quantap_sliding_grid_live_window_frames(bits);
        feedGood(bits, live - 1, scaled16FromInt16(1234));
        quantap_sliding_grid_commit_depth_window(bits);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(bits), 0);
        feedGood(bits, live, scaled16FromInt16(1234));
        quantap_sliding_grid_commit_depth_window(bits);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(bits), 16);
    };
    SlidingGridScope bits;
    if (bits) {
        bitsScenario(bits);
    } else {
        QUANTAP_NATIVE_EXPECT(false);
    }

    SlidingGridScope early;
    if (early) {
        quantap_sliding_grid_set_live_rate(early, kPCMRate44100);
        feedOne(early, gridMaterialLSB());
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_depth_bits_folded(early), 24);
        QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_pad_considered(early) < 4096);
    }

    SlidingGridScope dense;
    if (dense) {
        quantap_sliding_grid_set_live_rate(dense, kPCMRate44100);
        static constexpr int kConfirm[] = {1, 2, 2};
        for (int expect : kConfirm) {
            feedGood(dense, 2048, gridMaterialLSB());
            quantap_sliding_grid_commit_depth_window(dense);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(dense), expect);
        }
    }

    SlidingGridScope sparse;
    if (sparse) {
        quantap_sliding_grid_set_live_rate(sparse, kPCMRate44100);
        feedGood(sparse, 2047, gridMaterialLSB());
        quantap_sliding_grid_commit_depth_window(sparse);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_confirm_windows(sparse), 0);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridIoprocPolicyTests) {
    testIoprocYesWithSomeOffUnitDyadicMarksScrubDot();
    testIoprocVoteIsNoOnOneOffUnitDyadicSample();
    testIOProcFirstOffIsTheEarliestLane();
    testOneOffSamplePaintsOffWhileBuildingAndWhileOn();
    testLaterGoodSampleInTheSameIOProcStaysOff();
    testCleanIOProcAfterAnOffOnePaintsOn();
    testLockIoprocCountStaysOnTheLandedRate();
    testLiveRateHopResetsGoodRunAndScalesTheDepthWindow();
}
