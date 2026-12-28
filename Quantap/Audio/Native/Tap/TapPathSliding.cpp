#include "AudioDeadline.h"
#include "TapPathInternal.hpp"
#include "TapSlidingGrid.h"
#include <cstdint>
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "KeepLeaveBridge.h"
#include "PolicyTables.h"
#include "TapSlidingGridInternal.hpp"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"
#include "QuantapPCMWord.hpp"

extern "C" {

int quantap_tap_path_sliding_is_on(const QuantapTapPath* path) {
    return quantap_sliding_grid_is_on(tapPathSlidingGrid(path));
}

int quantap_tap_path_ioproc_first_off(const QuantapTapPath* path) {
    QuantapSlidingGrid* grid = tapPathSlidingGrid(path);
    if (grid == nullptr) return -1;
    return quantap_sliding_grid_ioproc_first_off(grid);
}

int quantap_tap_path_ioproc_saw_off_unit_dyadic(const QuantapTapPath* path) {
    return quantap_sliding_grid_ioproc_saw_off_unit_dyadic(tapPathSlidingGrid(path));
}

uint32_t quantap_tap_path_off_ioproc_total(const QuantapTapPath* path) {
    QuantapSlidingGrid* grid = tapPathSlidingGrid(path);
    if (grid == nullptr) return 0u;
    return quantap_sliding_grid_off_ioproc_total(grid);
}

int quantap_tap_path_off_ioproc_run(const QuantapTapPath* path) {
    return quantap_sliding_grid_off_ioproc_run(tapPathSlidingGrid(path));
}

int quantap_tap_path_ioproc_budget(const QuantapTapPath* path) {
    return quantap_sliding_grid_ioproc_budget(tapPathSlidingGrid(path));
}

int quantap_tap_path_budget_ioproc_used(const QuantapTapPath* path) {
    return quantap_sliding_grid_budget_ioproc_used(tapPathSlidingGrid(path));
}

int quantap_tap_path_sliding_is_off(const QuantapTapPath* path) {
    return quantap_sliding_grid_is_off(tapPathSlidingGrid(path));
}

int quantap_tap_path_off_burst_hard(const QuantapTapPath* path) {
    return quantap_sliding_grid_off_burst_hard(tapPathSlidingGrid(path));
}

int quantap_tap_path_sliding_is_building(const QuantapTapPath* path) {
    return quantap_sliding_grid_is_building(tapPathSlidingGrid(path));
}

int quantap_tap_path_sliding_good_run(const QuantapTapPath* path) {
    return quantap_sliding_grid_good_run(tapPathSlidingGrid(path));
}

int quantap_tap_path_sliding_depth_material(const QuantapTapPath* path) {
    return quantap_sliding_grid_depth_material_strays(tapPathSlidingGrid(path));
}

int quantap_tap_path_sliding_confirm_windows(const QuantapTapPath* path) {
    return quantap_sliding_grid_confirm_windows(tapPathSlidingGrid(path));
}

void quantap_tap_path_sliding_status(const QuantapTapPath* path, QuantapTapSlidingStatus* out) {
    if (out == nullptr) return;
    *out = QuantapTapSlidingStatus{};
    QuantapSlidingGrid* grid = tapPathSlidingGrid(path);
    if (grid == nullptr) return;
    SlidingGridPublishedSnap snap{};
    (void)grid->published.tryRead(snap);
    out->on = snap.state == quantapSlidingStateOn ? 1 : 0;
    out->off = snap.state == quantapSlidingStateOff ? 1 : 0;
    out->building = snap.state == quantapSlidingStateBuilding ? 1 : 0;
    out->sawOffUnitDyadic =
        (snap.ioprocBadCount > 0 ||
         (snap.ioprocSawUntilNs != 0 && quantap_now_ns() < snap.ioprocSawUntilNs))
            ? 1
            : 0;
    out->confirmWindows = snap.confirmWindows;
    out->offIoprocRun = snap.lockIoprocCount > 0 ? snap.lockIoprocCount : snap.ioprocVisit;
    out->ioprocBudget = snap.lockIoprocCount > 0 ? snap.lockIoprocBudget : snap.visitBudget;
    out->budgetIoprocUsed =
        snap.lockIoprocCount > 0 ? snap.lockBudgetIoprocUsed : snap.budgetIoprocUsed;
    out->offBurstHard = snap.offBurstHard;
    out->offIoprocTotal = snap.offIoprocTotal;
}

int quantap_tap_path_sliding_confirm_bits(const QuantapTapPath* path) {
    QuantapSlidingGrid* grid = tapPathSlidingGrid(path);
    if (grid == nullptr) return 0;
    SlidingGridPublishedSnap snap{};
    (void)grid->published.tryRead(snap);
    return snap.confirmBits;
}

} // extern "C"

namespace {

void feedSlidingGridFloatRT(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& feedPlan,
    int frames,
    int channels,
    double measuredHz,
    int lost,
    uint64_t hostNs,
    int cadenceGood,
    int feedCadenceGood,
    int huntingStepOff,
    int skipOffVote) QUANTAP_RT {
    if (abl->mBuffers[0].mData == nullptr) return;
    const float* left = (const float*)abl->mBuffers[0].mData;
    const float* right = left;
    int leftStride = 1;
    int rightStride = 1;
    if (feedPlan.planar) {
        if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = (const float*)abl->mBuffers[1].mData;
        }
    } else {
        leftStride = channels;
        right = channels > 1 ? left + 1 : left;
        rightStride = leftStride;
    }
    quantap_sliding_grid_feed_float(
        path->slidingGrid, left, leftStride, right, rightStride, frames, feedCadenceGood);
    if (huntingStepOff && !skipOffVote) {
        huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
        notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
    }
}

bool feedSlidingGridIntegerNeonRT(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& feedPlan,
    int frames,
    int channels,
    double measuredHz,
    int lost,
    uint64_t hostNs,
    int cadenceGood,
    int feedCadenceGood,
    int huntingStepOff,
    int skipOffVote) QUANTAP_RT {
    float* dstL = path->gridFloatScratch.get();
    float* dstR = path->gridFloatScratch.get() + frames;
    if (!widenTapIntegerABLToPlanarFloatNeon(abl, feedPlan, frames, dstL, dstR)) {
        return false;
    }
    float* feedR = (!feedPlan.planar && channels <= 1) ? dstL : dstR;
    if (!huntingStepOff || skipOffVote) {
        quantap_sliding_grid_feed_integer(path->slidingGrid, dstL, 1, feedR, 1, frames, feedCadenceGood);
        return true;
    }
    // Hunt can stop mid-buffer; convert once, then feed a frame at a time.
    for (int i = 0; i < frames; i++) {
        quantap_sliding_grid_feed_integer(path->slidingGrid, dstL + i, 1, feedR + i, 1, 1, feedCadenceGood);
        if (huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood)) {
            return true;
        }
    }
    notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
    return true;
}

void feedSlidingGridIntegerScalarRT(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& feedPlan,
    int frames,
    int channels,
    double measuredHz,
    int lost,
    uint64_t hostNs,
    int cadenceGood,
    int feedCadenceGood,
    int huntingStepOff,
    int skipOffVote) QUANTAP_RT {
    if (abl->mBuffers[0].mData == nullptr) return;
    const int container = std::max((int)feedPlan.containerBytes, 1);
    const auto* lBase = (const uint8_t*)abl->mBuffers[0].mData;
    const uint8_t* rBase = lBase;
    int lStride = container;
    int rStride = container;
    if (feedPlan.planar) {
        if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            rBase = (const uint8_t*)abl->mBuffers[1].mData;
        }
    } else {
        lStride = container * channels;
        rStride = lStride;
        rBase = channels > 1 ? lBase + container : lBase;
    }
    for (int i = 0; i < frames; i++) {
        const int32_t wl = loadPCMWord(lBase + i * lStride, container, feedPlan.bits, feedPlan.alignedHigh);
        const int32_t wr = loadPCMWord(rBase + i * rStride, container, feedPlan.bits, feedPlan.alignedHigh);
        float pair[2] = {
            (float)wl / quantap::pcm::kInt32FullScaleF,
            (float)wr / quantap::pcm::kInt32FullScaleF};
        quantap_sliding_grid_feed_integer(path->slidingGrid, pair, 1, pair + 1, 1, 1, feedCadenceGood);
        if (huntingStepOff && !skipOffVote &&
            huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood)) {
            return;
        }
    }
    if (huntingStepOff && !skipOffVote) {
        notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
    }
}

} // namespace

bool feedSlidingGrid(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    double measuredHz,
    int lost,
    uint64_t hostNs) {
    if (path == nullptr || path->slidingGrid == nullptr || abl == nullptr || frames <= 0) return false;
    QuantapTapPathPlan feedPlan = plan;
    logTapClassifyDump(path, abl, plan, feedPlan, frames);
    quantap_sliding_grid_begin_ioproc(path->slidingGrid);
    quantap_sliding_grid_presented_ioproc(path->slidingGrid);
    const int channels = std::max(feedPlan.channels, 1);
    QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
    double want = 0;
    if (hunt != nullptr && quantap_grid_hunt_is_armed(hunt)) {
        want = quantap_grid_hunt_candidate_hz(hunt);
    }
    if (!(want >= kPCMMinRate)) {
        want = huntPackHz(feedPlan);
    }
    const double gridHz = (std::isfinite(feedPlan.tapRate) && feedPlan.tapRate >= kPCMMinRate) ? feedPlan.tapRate : want;
    quantap_sliding_grid_set_live_rate(path->slidingGrid, gridHz);
    quantap_sliding_grid_set_ioproc_budget(path->slidingGrid, ioprocBudgetForRate(want));
    int cadenceGood = cadenceAllows(measuredHz, want, lost);
    if (gaplessKeepMatches(huntPackHz(feedPlan))) cadenceGood = 1;
    const int huntingStepOff =
        hunt != nullptr && quantap_grid_hunt_state(hunt) == quantapGridHuntStateHunting;
    // On cadence mismatch, keep feeding the grid without voting Off so `cadenceReady` is not reset between cadence windows.
    int skipOffVote = 0;
    int feedCadenceGood = cadenceGood;
    const int huntArmed = hunt != nullptr && quantap_grid_hunt_is_armed(hunt);
    if (quantap_tap_sliding_feed_skip_off_vote(huntArmed ? 1 : 0, cadenceGood ? 1 : 0) != 0) {
        quantap_sliding_grid_set_budget_ioproc_used(path->slidingGrid, 0);
        skipOffVote = 1;
        feedCadenceGood = 1;
    }
    if (feedPlan.isFloat && feedPlan.containerBytes >= 4) {
        feedSlidingGridFloatRT(
            path, abl, feedPlan, frames, channels, measuredHz, lost, hostNs,
            cadenceGood, feedCadenceGood, huntingStepOff, skipOffVote);
        return false;
    }
    if (!feedPlan.isFloat) {
        if (path->gridFloatScratch != nullptr && frames <= kPathFrames) {
            return feedSlidingGridIntegerNeonRT(
                path, abl, feedPlan, frames, channels, measuredHz, lost, hostNs,
                cadenceGood, feedCadenceGood, huntingStepOff, skipOffVote);
        }
        feedSlidingGridIntegerScalarRT(
            path, abl, feedPlan, frames, channels, measuredHz, lost, hostNs,
            cadenceGood, feedCadenceGood, huntingStepOff, skipOffVote);
    }
    return false;
}
