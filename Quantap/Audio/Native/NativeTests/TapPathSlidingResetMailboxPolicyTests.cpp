#include "NativeTestAssert.hpp"
#include "TapPath.h"
#include "TapPathTestSupport.hpp"
#include "TapSlidingGridTestHelpers.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <vector>

namespace {

using quantap::sliding_grid_test::gridMaterialLSB;

int goodRun(int frames) { return frames * 2; }

void pushFrames(QuantapTapPath* path, int frames, float sample) {
    const int nFrames = frames > 0 ? frames : 0;
    std::vector<float> samples((size_t)nFrames * 2, sample);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    if (frames > 0) {
        abl.mBuffers[0].mDataByteSize = (UInt32)(samples.size() * sizeof(float));
        abl.mBuffers[0].mData = samples.data();
    } else {
        abl.mBuffers[0].mDataByteSize = 0;
        abl.mBuffers[0].mData = nullptr;
    }
    quantap_tap_path_on_buffer(path, &abl, 0);
}

void testSlidingResetMailboxNilSafe() {
    quantap_tap_path_reset_sliding_grid(nullptr);
    quantap_tap_path_reset_sliding_rate(nullptr);
    quantap_tap_path_reset_sliding_depth(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(nullptr), 0u);
}

void testSlidingResetMailboxAppliedAtPackWindow() {
    QuantapTapPath* path = quantap_tap_path_create();
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    auto plan = quantap::native_test::makeDefaultTapPathPlan(nullptr, nullptr, 0, 1, 4, 2, 32, kPCMRate44100);
    quantap_tap_path_set_plan(path, &plan);

    const float good = gridMaterialLSB();
    pushFrames(path, 512, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    const int run = quantap_tap_path_sliding_good_run(path);
    QUANTAP_NATIVE_EXPECT_EQ(run, goodRun(512));
    QUANTAP_NATIVE_EXPECT(quantap_tap_path_sliding_depth_material(path) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);

    quantap_tap_path_reset_sliding_grid(path);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_path_sliding_reset_pending(path),
        (uint32_t)(quantapSlidingResetRate | quantapSlidingResetDepth));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), run);

    pushFrames(path, 32, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), goodRun(32));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);

    quantap_tap_path_reset_sliding_rate(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), (uint32_t)quantapSlidingResetRate);
    quantap_tap_path_reset_sliding_depth(path);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_path_sliding_reset_pending(path),
        (uint32_t)(quantapSlidingResetRate | quantapSlidingResetDepth));

    pushFrames(path, 8, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), goodRun(8));

    quantap_tap_path_reset_sliding_depth(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), (uint32_t)quantapSlidingResetDepth);
    quantap_tap_path_reset_sliding_rate(path);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_path_sliding_reset_pending(path),
        (uint32_t)(quantapSlidingResetRate | quantapSlidingResetDepth));

    pushFrames(path, 16, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), goodRun(16));

    pushFrames(path, 64, good);
    const int kept = quantap_tap_path_sliding_good_run(path);
    QUANTAP_NATIVE_EXPECT_EQ(kept, goodRun(16 + 64));
    quantap_tap_path_reset_sliding_depth(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), kept);

    pushFrames(path, 4, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), kept + goodRun(4));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);

    quantap_tap_path_reset_sliding_rate(path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), (uint32_t)quantapSlidingResetRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), kept + goodRun(4));

    pushFrames(path, 12, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), goodRun(12));

    quantap_tap_path_reset_sliding_grid(path);
    quantap_tap_path_reset_sliding_rate(path);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_path_sliding_reset_pending(path),
        (uint32_t)(quantapSlidingResetRate | quantapSlidingResetDepth));

    pushFrames(path, 0, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_building(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), 0);

    pushFrames(path, 1, good);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_reset_pending(path), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_good_run(path), goodRun(1));

    quantap_tap_path_destroy(path);
}

void testSlidingStatusMatchesGetters() {
    QuantapTapSlidingStatus missing{};
    quantap_tap_path_sliding_status(nullptr, &missing);
    QUANTAP_NATIVE_EXPECT_EQ(missing.on, 0);
    QUANTAP_NATIVE_EXPECT_EQ(missing.offIoprocTotal, 0u);

    QuantapTapPath* path = quantap_tap_path_create();
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    auto plan = quantap::native_test::makeDefaultTapPathPlan(nullptr, nullptr, 0, 1, 4, 2, 32, kPCMRate44100);
    quantap_tap_path_set_plan(path, &plan);
    pushFrames(path, 0, gridMaterialLSB());
    QuantapTapSlidingStatus status{};
    quantap_tap_path_sliding_status(path, &status);
    QUANTAP_NATIVE_EXPECT_EQ(status.on, quantap_tap_path_sliding_is_on(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.off, quantap_tap_path_sliding_is_off(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.building, quantap_tap_path_sliding_is_building(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.sawOffUnitDyadic, quantap_tap_path_ioproc_saw_off_unit_dyadic(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.confirmWindows, quantap_tap_path_sliding_confirm_windows(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.offIoprocRun, quantap_tap_path_off_ioproc_run(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.ioprocBudget, quantap_tap_path_ioproc_budget(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.budgetIoprocUsed, quantap_tap_path_budget_ioproc_used(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.offBurstHard, quantap_tap_path_off_burst_hard(path));
    QUANTAP_NATIVE_EXPECT_EQ(status.offIoprocTotal, quantap_tap_path_off_ioproc_total(path));
    quantap_tap_path_sliding_status(path, nullptr);
    quantap_tap_path_destroy(path);
}

void pushPlanarFrames(QuantapTapPath* path, int frames, float sample) {
    const int nFrames = frames > 0 ? frames : 0;
    std::vector<float> left((size_t)nFrames, sample);
    std::vector<float> right((size_t)nFrames, sample);
    alignas(AudioBufferList) uint8_t ablStorage[sizeof(AudioBufferList) + sizeof(AudioBuffer)]{};
    auto* abl = reinterpret_cast<AudioBufferList*>(ablStorage);
    abl->mNumberBuffers = 2;
    abl->mBuffers[0].mNumberChannels = 1;
    abl->mBuffers[1].mNumberChannels = 1;
    if (nFrames > 0) {
        abl->mBuffers[0].mDataByteSize = (UInt32)(left.size() * sizeof(float));
        abl->mBuffers[0].mData = left.data();
        abl->mBuffers[1].mDataByteSize = (UInt32)(right.size() * sizeof(float));
        abl->mBuffers[1].mData = right.data();
    }
    quantap_tap_path_on_buffer(path, abl, 0);
}

/// Stale-plan gap: Source→Sink published a stale int/interleaved plan while Music
/// stereo mixdown is planar float32. Heal planar+isFloat so feed_float
/// unit-dyadic classify can confirm (Capture syncTapPackPlan keeps this live).
void testStaleIntPlanOnMixdownFloatFeedsOnGrid() {
    QuantapTapPath* path = quantap_tap_path_create();
    if (path == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    auto plan = quantap::native_test::makeDefaultTapPathPlan(nullptr, nullptr, 0, 0, 4, 2, 32, kPCMRate44100);
    quantap_tap_path_set_plan(path, &plan);

    const float good = gridMaterialLSB();
    for (int i = 0; i < 8; ++i) {
        pushPlanarFrames(path, 512, good);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 0);

    // Interleaved float still heals isFloat.
    quantap_tap_path_reset_sliding_grid(path);
    for (int i = 0; i < 8; ++i) {
        pushFrames(path, 512, good);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_on(path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_sliding_is_off(path), 0);
    quantap_tap_path_destroy(path);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TapPathSlidingResetMailboxPolicyTests) {
    testSlidingResetMailboxNilSafe();
    testSlidingResetMailboxAppliedAtPackWindow();
    testSlidingStatusMatchesGetters();
    testStaleIntPlanOnMixdownFloatFeedsOnGrid();
}
