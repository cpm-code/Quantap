#include "TapSlidingGridTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "TapSlidingGrid.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace sub_0 {
namespace {

using quantap::sliding_grid_test::SlidingGridScope;

using namespace quantap::sliding_grid_test;

void testSnapshotHuntMatchesIndividualGetters() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window);
    quantap_sliding_grid_commit_depth_window(grid);
    QuantapSlidingGridHuntSnapshot snap{};
    quantap_sliding_grid_snapshot_hunt(grid, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingOn, quantap_sliding_grid_is_on(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingOff, quantap_sliding_grid_is_off(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingBuilding, quantap_sliding_grid_is_building(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingGoodRun, quantap_sliding_grid_good_run(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthPadZeros, quantap_sliding_grid_depth_pad_zeros(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthConsidered, quantap_sliding_grid_depth_pad_considered(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthMaterialStrays, quantap_sliding_grid_depth_material_strays(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthFoldedBits, quantap_sliding_grid_depth_bits_folded(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmWindows, quantap_sliding_grid_confirm_windows(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmBits, quantap_sliding_grid_confirm_bits(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmWindows, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmBits, 24);
    feedShapeBad(grid, 3);
    quantap_sliding_grid_snapshot_hunt(grid, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingOff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.slidingOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.depthFoldedBits, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmWindows, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.confirmBits, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurst, quantap_sliding_grid_off_burst(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurstHard, quantap_sliding_grid_off_burst_hard(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurstFirstErr, quantap_sliding_grid_off_burst_first_err(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurstWorstErr, quantap_sliding_grid_off_burst_worst_err(grid));
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurst, 3);
    QUANTAP_NATIVE_EXPECT_EQ(snap.offBurstHard, 0);
    const double firstErr = quantap_sliding_grid_off_burst_first_err(grid);
    QUANTAP_NATIVE_EXPECT(firstErr > 0.31);
    QUANTAP_NATIVE_EXPECT(firstErr < 0.45);
}

void testInstantDyTurnsOn() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_building(grid), 1);
    feedOne(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_building(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_sliding_grid_probe_token(grid), "on") == 0);
}

void testOneRateBadResetsStrict() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window / 2);
    feedShapeBad(grid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 0);
    feedShapeBad(grid, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst_hard(grid), 0);
    const double err = quantap_sliding_grid_off_burst_first_err(grid);
    QUANTAP_NATIVE_EXPECT(err > 0.31);
    QUANTAP_NATIVE_EXPECT(err < 0.45);
}

void testOffBurstCountsSeriesAndIgnoresZeros() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 0);
    feedShapeBad(grid, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 3);
    feedOne(grid, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 3);
    feedOne(grid, kOffUnitDyadicShapeBad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 4);
    feedOne(grid, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 0);
}

void testCadenceBadBurstIsHard() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 32);
    feedOne(grid, gridMaterialLSB(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_off_burst_hard(grid), 1);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_off_burst_first_err(grid) < 0.12);
}

void testMaterialLSBOnRateGoodDoesNotResetGoodRun() {
    const int before = 500;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, before, gridMaterialLSB());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), before);
    QUANTAP_NATIVE_EXPECT(quantap_sliding_grid_depth_material_strays(grid) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 0);
}

void testCadenceBadIsInstantOff() {
    const int window = windowFrames();
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, window / 2);
    feedOne(grid, gridMaterialLSB(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
}

void testZerosAreUnknownNotBad() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 100);
    feedOne(grid, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 0);
}

void testOneOffUnitDyadicSamplePaintsOff() {
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    feedGood(grid, 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
    feedShapeBad(grid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(grid), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(grid), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_ioproc_first_off(grid), 0);
    feedGood(grid, 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(grid), 1);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridDyCadenceSnapshotPolicyTests) {
    testSnapshotHuntMatchesIndividualGetters();
    testInstantDyTurnsOn();
    testOneRateBadResetsStrict();
    testOffBurstCountsSeriesAndIgnoresZeros();
    testCadenceBadBurstIsHard();
    testMaterialLSBOnRateGoodDoesNotResetGoodRun();
    testCadenceBadIsInstantOff();
    testZerosAreUnknownNotBad();
    testOneOffUnitDyadicSamplePaintsOff();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using quantap::sliding_grid_test::SlidingGridScope;

using namespace quantap::sliding_grid_test;

void assertBlockFeedMatchesScalarGolden(
    const std::vector<float>& samples,
    int cadenceGood) {
    QuantapSlidingGrid* blockGrid = quantap_sliding_grid_create();
    QuantapSlidingGrid* scalarGrid = quantap_sliding_grid_create();
    if (blockGrid == nullptr || scalarGrid == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QuantapIOProcBlockVerdict blockVerdict{};
    quantap_sliding_grid_begin_ioproc(blockGrid);
    quantap_sliding_grid_feed_ioproc_block(blockGrid, samples.data(), (int32_t)samples.size(), cadenceGood, &blockVerdict);
    quantap_sliding_grid_begin_ioproc(scalarGrid);
    quantap_sliding_grid_feed_ioproc_block_scalar(scalarGrid, samples.data(), (int32_t)samples.size(), cadenceGood, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_state(blockGrid), quantap_sliding_grid_state(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(blockGrid), quantap_sliding_grid_good_run(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(blockGrid), quantap_sliding_grid_is_on(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_off(blockGrid), quantap_sliding_grid_is_off(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_pad_zeros(blockGrid),
        quantap_sliding_grid_depth_pad_zeros(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_pad_considered(blockGrid),
        quantap_sliding_grid_depth_pad_considered(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_material_strays(blockGrid),
        quantap_sliding_grid_depth_material_strays(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_bits_folded(blockGrid),
        quantap_sliding_grid_depth_bits_folded(scalarGrid));
    quantap_sliding_grid_destroy(blockGrid);
    quantap_sliding_grid_destroy(scalarGrid);
}

float f16Sample(int v) {
    return (float)(int16_t)v / 32768.f;
}

void testIOProcBlockGoodGridMatchesScalar() {
    assertBlockFeedMatchesScalarGolden(std::vector<float>(512, gridMaterialLSB()), 1);
}

void testIOProcBlockShapeBadStrictMatchesScalar() {
    std::vector<float> samples(64, gridMaterialLSB());
    samples.push_back(kOffUnitDyadicShapeBad);
    assertBlockFeedMatchesScalarGolden(samples, 1);
}

void testIOProcBlockHardBadCadenceMatchesScalar() {
    std::vector<float> samples(32, gridMaterialLSB());
    for (int i = 1; i <= 16; ++i) {
        samples.push_back(f16Sample(i * 37));
    }
    assertBlockFeedMatchesScalarGolden(samples, 0);
}

void testIOProcBlockQueenScaled16MatchesScalar() {
    std::vector<float> samples;
    samples.reserve(512);
    for (int i = 0; i < 512; ++i) {
        samples.push_back(scaled16FromInt16((int16_t)(i * 37 + 123)));
    }
    assertBlockFeedMatchesScalarGolden(samples, 1);
}

void testIOProcBlockMaterialStrayEarly24MatchesScalar() {
    assertBlockFeedMatchesScalarGolden({gridMaterialLSB()}, 1);
}

void testIOProcBlockStrictSingleShapeBadMatchesScalar() {
    std::vector<float> samples(100, gridMaterialLSB());
    samples.push_back(kOffUnitDyadicShapeBad);
    assertBlockFeedMatchesScalarGolden(samples, 1);
}

void testIOProcBlockStrictConsecutiveShapeBadMatchesScalar() {
    std::vector<float> samples(100, gridMaterialLSB());
    samples.push_back(kOffUnitDyadicShapeBad);
    samples.push_back(kOffUnitDyadicShapeBad);
    assertBlockFeedMatchesScalarGolden(samples, 1);
}

void testIOProcBlockStereoOnePassMatchesScalar() {
    const int count = windowFrames() + 512;
    std::vector<float> left((size_t)count, gridMaterialLSB());
    std::vector<float> right((size_t)count, gridMaterialLSB());
    for (int i = 64; i < count; i += 97) {
        left[(size_t)i] = kOffUnitDyadicShapeBad;
    }
    for (int i = 128; i < count; i += 211) {
        right[(size_t)i] = 0.0f;
    }
    QuantapSlidingGrid* blockGrid = quantap_sliding_grid_create();
    QuantapSlidingGrid* scalarGrid = quantap_sliding_grid_create();
    if (blockGrid == nullptr || scalarGrid == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_sliding_grid_feed_float(blockGrid, left.data(), 1, right.data(), 1, count, 1);
    quantap_sliding_grid_begin_ioproc(scalarGrid);
    quantap_sliding_grid_feed_ioproc_block_scalar(scalarGrid, left.data(), count, 1, nullptr);
    quantap_sliding_grid_feed_ioproc_block_scalar(scalarGrid, right.data(), count, 1, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_state(blockGrid), quantap_sliding_grid_state(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(blockGrid), quantap_sliding_grid_good_run(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_material_strays(blockGrid),
        quantap_sliding_grid_depth_material_strays(scalarGrid));
    quantap_sliding_grid_destroy(blockGrid);
    quantap_sliding_grid_destroy(scalarGrid);
}

void testIOProcBlockVerdictCountsGoodGrid() {
    const int count = 128;
    SlidingGridScope grid;
    if (!grid) {
        return;
    }
    const std::vector<float> samples((size_t)count, gridMaterialLSB());
    QuantapIOProcBlockVerdict verdict{};
    quantap_sliding_grid_feed_ioproc_block(
        grid, samples.data(), count, 1, &verdict);
    QUANTAP_NATIVE_EXPECT_EQ(verdict.dyGood, (uint32_t)count);
    QUANTAP_NATIVE_EXPECT_EQ(verdict.dyOff, 0u);
    QUANTAP_NATIVE_EXPECT(verdict.depthConsidered > 0);
    QUANTAP_NATIVE_EXPECT(verdict.materialStrays > 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapSlidingGridIOProcBlockPolicyTests) {
    testIOProcBlockGoodGridMatchesScalar();
    testIOProcBlockShapeBadStrictMatchesScalar();
    testIOProcBlockHardBadCadenceMatchesScalar();
    testIOProcBlockQueenScaled16MatchesScalar();
    testIOProcBlockMaterialStrayEarly24MatchesScalar();
    testIOProcBlockStrictSingleShapeBadMatchesScalar();
    testIOProcBlockStrictConsecutiveShapeBadMatchesScalar();
    testIOProcBlockStereoOnePassMatchesScalar();
    testIOProcBlockVerdictCountsGoodGrid();
}

} // namespace sub_1
