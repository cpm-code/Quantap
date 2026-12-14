#include "AudioDeadline.h"
#include "TapPathInternal.hpp"
#include "TapSlidingGrid.h"
#include <cstdint>
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "KeepLeaveDoor.h"
#include "PolicyTables.h"
#include "TapSlidingGridInternal.hpp"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"
#include "QuantapPCMWord.hpp"

extern "C" QuantapSlidingGrid* tapPathSlidingGrid(const QuantapTapPath* path);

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
    out->on = quantap_tap_path_sliding_is_on(path);
    out->off = quantap_tap_path_sliding_is_off(path);
    out->building = quantap_tap_path_sliding_is_building(path);
    out->sawOffUnitDyadic = quantap_tap_path_ioproc_saw_off_unit_dyadic(path);
    out->confirmWindows = quantap_tap_path_sliding_confirm_windows(path);
    out->offIoprocRun = quantap_tap_path_off_ioproc_run(path);
    out->ioprocBudget = quantap_tap_path_ioproc_budget(path);
    out->budgetIoprocUsed = quantap_tap_path_budget_ioproc_used(path);
    out->offBurstHard = quantap_tap_path_off_burst_hard(path);
    out->offIoprocTotal = quantap_tap_path_off_ioproc_total(path);
}

int quantap_tap_path_sliding_confirm_bits(const QuantapTapPath* path) {
    return quantap_sliding_grid_confirm_bits(tapPathSlidingGrid(path));
}

} // extern "C"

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
    if (frames <= 0) return false;
    logTapClassifyDump(path, abl, plan, feedPlan, frames);
    quantap_sliding_grid_begin_ioproc(path->slidingGrid);
    quantap_sliding_grid_presented_ioproc(path->slidingGrid);
    const int channels = std::max(feedPlan.channels, 1);
    double want = 0;
    if (path->gridHunt != nullptr && quantap_grid_hunt_is_armed(path->gridHunt)) {
        want = quantap_grid_hunt_candidate_hz(path->gridHunt);
    }
    if (!(want >= kPCMMinRate)) {
        want = huntPackHz(feedPlan);
    }
    const double gridHz = (std::isfinite(feedPlan.tapRate) && feedPlan.tapRate >= kPCMMinRate) ? feedPlan.tapRate : want;
    quantap_sliding_grid_set_live_rate(path->slidingGrid, gridHz);
    quantap_sliding_grid_set_ioproc_budget(path->slidingGrid, ioprocBudgetForRate(want));
    int cadenceGood = cadenceAllows(measuredHz, want, lost);
    double packForKeep = huntPackHz(feedPlan);
    // Same-rate lock: a join twitch is not a reason to stop feeding.
    if (gaplessKeepMatches(packForKeep)) cadenceGood = 1;
    const int huntingStepOff =
        path->gridHunt != nullptr && quantap_grid_hunt_state(path->gridHunt) == quantapGridHuntStateHunting;
    // On cadence mismatch, keep feeding the grid without voting Off so `cadenceReady` is not reset between cadence windows.
    int skipOffVote = 0;
    int feedCadenceGood = cadenceGood;
    const int huntArmed = path->gridHunt != nullptr && quantap_grid_hunt_is_armed(path->gridHunt);
    if (quantap_tap_sliding_feed_skip_off_vote(huntArmed ? 1 : 0, cadenceGood ? 1 : 0) != 0) {
        quantap_sliding_grid_set_budget_ioproc_used(path->slidingGrid, 0);
        skipOffVote = 1;
        feedCadenceGood = 1;
    }
    const float* left = nullptr;
    const float* right = nullptr;
    int leftStride = 1;
    int rightStride = 1;
    if (feedPlan.isFloat && feedPlan.containerBytes >= 4) {
        if (feedPlan.planar) {
            if (abl->mBuffers[0].mData == nullptr) return false;
            left = (const float*)abl->mBuffers[0].mData;
            right = left;
            if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
                right = (const float*)abl->mBuffers[1].mData;
            }
            quantap_sliding_grid_feed_float(path->slidingGrid, left, 1, right, 1, frames, feedCadenceGood);
            if (huntingStepOff && !skipOffVote) {
                huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
                notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
            }
            return false;
        }
        if (abl->mBuffers[0].mData == nullptr) return false;
        left = (const float*)abl->mBuffers[0].mData;
        leftStride = channels;
        right = channels > 1 ? left + 1 : left;
        rightStride = leftStride;
        quantap_sliding_grid_feed_float(
            path->slidingGrid,
            left,
            leftStride,
            right,
            rightStride,
            frames,
            feedCadenceGood);
        if (huntingStepOff && !skipOffVote) {
            huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
            notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
        }
        return false;
    }
    if (!feedPlan.isFloat) {
        if (path->gridFloatScratch != nullptr && frames > 0 && frames <= kPathFrames) {
            float* dstL = path->gridFloatScratch.get();
            float* dstR = path->gridFloatScratch.get() + frames;
            if (!widenTapIntegerABLToPlanarFloatNeon(abl, feedPlan, frames, dstL, dstR)) {
                return false;
            }
            const bool sameMono = !feedPlan.planar && channels <= 1;
            float* feedR = sameMono ? dstL : dstR;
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
        if (feedPlan.planar) {
            if (abl->mBuffers[0].mData == nullptr) return false;
            const int container = std::max((int)feedPlan.containerBytes, 1);
            const auto* lBase = (const uint8_t*)abl->mBuffers[0].mData;
            const uint8_t* rBase = lBase;
            if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
                rBase = (const uint8_t*)abl->mBuffers[1].mData;
            }
            for (int i = 0; i < frames; i++) {
                int32_t wl = loadPCMWord(lBase + i * container, container, feedPlan.bits, feedPlan.alignedHigh);
                int32_t wr = loadPCMWord(rBase + i * container, container, feedPlan.bits, feedPlan.alignedHigh);
                float pair[2] = {
                    (float)wl / quantap::pcm::kInt32FullScaleF,
                    (float)wr / quantap::pcm::kInt32FullScaleF};
                quantap_sliding_grid_feed_integer(path->slidingGrid, pair, 1, pair + 1, 1, 1, feedCadenceGood);
                if (huntingStepOff && !skipOffVote && huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood)) {
                    return false;
                }
            }
            if (huntingStepOff && !skipOffVote) {
                notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
            }
            return false;
        }
        if (abl->mBuffers[0].mData == nullptr) return false;
        const int container = std::max((int)feedPlan.containerBytes, 1);
        const auto* base = (const uint8_t*)abl->mBuffers[0].mData;
        const int stride = container * channels;
        for (int i = 0; i < frames; i++) {
            const uint8_t* frame = base + i * stride;
            int32_t wl = loadPCMWord(frame, container, feedPlan.bits, feedPlan.alignedHigh);
            int32_t wr = channels > 1
                             ? loadPCMWord(frame + container, container, feedPlan.bits, feedPlan.alignedHigh)
                             : wl;
            float pair[2] = {
                (float)wl / quantap::pcm::kInt32FullScaleF,
                (float)wr / quantap::pcm::kInt32FullScaleF};
            quantap_sliding_grid_feed_integer(path->slidingGrid, pair, 1, pair + 1, 1, 1, feedCadenceGood);
            if (huntingStepOff && !skipOffVote && huntIOProcOffIfSettled(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood)) {
                return false;
            }
        }
        if (huntingStepOff && !skipOffVote) {
            notePreRollRecovery(path, feedPlan, measuredHz, lost, hostNs, frames, cadenceGood);
        }
    }
    return false;
}
