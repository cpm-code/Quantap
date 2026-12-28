#include "QuantapNow.h"
#include "TapSlidingGridInternal.hpp"
#include "AudioDeadlineShared.h"
#include "QuantapPCMWord.hpp"

#include <memory>

extern "C" {

int quantap_grid_sample_rate_kind_float(float sample) {
    return rateKindToGridSample(classifyFloatRate(sample));
}

void quantap_grid_sample_rate_kinds_float(
    const float* samples,
    int count,
    int* kindsOut) {
    classifyFloatKinds(samples, count, kindsOut);
}

int quantap_grid_sample_rate_kind_integer(float sample) {
    if (sample == 0.f) {
        return quantapGridSampleUnknown;
    }
    if (!std::isfinite(sample) || std::fabs(sample) > 1.f) {
        return quantapGridSampleBad;
    }
    const double x = (double)sample;
    const double s16 = x * quantap::pcm::kInt16FullScale;
    if (s16 == std::trunc(s16)) return quantapGridSampleGood;
    const double s24 = x * quantap::pcm::kInt24FullScale;
    if (s24 == std::trunc(s24)) return quantapGridSampleGood;
    return quantapGridSampleBad;
}

QuantapSlidingGrid* quantap_sliding_grid_create(void) {
    return std::unique_ptr<QuantapSlidingGrid>(new (std::nothrow) QuantapSlidingGrid()).release();
}

void quantap_sliding_grid_destroy(QuantapSlidingGrid* grid) {
    auto owned = std::unique_ptr<QuantapSlidingGrid>(grid);
}

static void resetConfirmFields(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    grid->confirmWindows = 0;
    grid->confirmBits = 0;
    grid->windowHadOff = 0;
    grid->lastWindowInformative = 0;
}

static void resetDepthFields(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    grid->depthPadZeros = 0;
    grid->depthConsidered = 0;
    grid->depthMaterialStrays = 0;
    grid->depthNonZero = 0;
    grid->depthFoldedCommitted = 0;
    resetConfirmFields(grid);
}

static void resetRateFields(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    // A new rate candidate: clean windows at the old rate prove nothing here.
    resetConfirmFields(grid);
    grid->goodRun = 0;
    grid->state = quantapSlidingStateBuilding;
    grid->offBurst = 0;
    grid->offBurstHard = 0;
    grid->offFirstErr = 0.f;
    grid->offWorstErr = 0.f;
    grid->ioprocBudget = 0;
    grid->ioprocBadCount = 0;
    grid->ioprocOffSame16 = 0;
    grid->ioprocOffMaterial = 0;
    grid->ioprocFed = 0;
    grid->ioprocVisit = 0;
    grid->visitBudget = 0;
    grid->budgetIoprocUsed = 0;
    grid->ioprocFirstOff = -1;
    grid->feedFrame = 0;
    grid->ioprocSawUntilNs = 0;
}

void quantap_sliding_grid_reset(QuantapSlidingGrid* grid) {
    resetRateFields(grid);
    resetDepthFields(grid);
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_reset_rate(QuantapSlidingGrid* grid) {
    resetRateFields(grid);
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_reset_depth(QuantapSlidingGrid* grid) {
    resetDepthFields(grid);
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_reset_confirm(QuantapSlidingGrid* grid) {
    resetConfirmFields(grid);
    publishSlidingGridStatus(grid);
}

int quantap_sliding_grid_confirm_windows(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->confirmWindows;
}

int quantap_sliding_grid_confirm_bits(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->confirmBits;
}

int quantap_sliding_grid_last_window_informative(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->lastWindowInformative;
}

void quantap_sliding_grid_set_live_rate(QuantapSlidingGrid* grid, double liveHz) {
    if (grid == nullptr) return;
    int key = grid->rateKey;
    const int hopped = quantap_grid_note_rate_hop(&key, liveHz);
    if (key == grid->rateKey) return;
    if (hopped) quantap_sliding_grid_reset(grid);
    grid->rateKey = key;
    grid->windowFrames = quantap_grid_depth_window_frames(liveHz);
}

int quantap_sliding_grid_window_frames(void) {
    return quantap_grid_depth_window_frames(kPCMRate192000);
}

int quantap_sliding_grid_live_window_frames(const QuantapSlidingGrid* grid) {
    if (grid == nullptr || grid->windowFrames < 1) return quantapDepthWindowFrames;
    return grid->windowFrames;
}

int quantap_sliding_grid_state(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? quantapSlidingStateBuilding : grid->state;
}

int quantap_sliding_grid_good_run(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->goodRun;
}

int quantap_sliding_grid_is_on(const QuantapSlidingGrid* grid) {
    return grid != nullptr && grid->state == quantapSlidingStateOn ? 1 : 0;
}

int quantap_sliding_grid_is_off(const QuantapSlidingGrid* grid) {
    return grid != nullptr && grid->state == quantapSlidingStateOff ? 1 : 0;
}

int quantap_sliding_grid_is_building(const QuantapSlidingGrid* grid) {
    return grid != nullptr && grid->state == quantapSlidingStateBuilding ? 1 : 0;
}

int quantap_sliding_grid_off_burst(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->offBurst;
}

int quantap_sliding_grid_off_burst_hard(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->offBurstHard;
}

float quantap_sliding_grid_off_burst_first_err(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0.f : grid->offFirstErr;
}

float quantap_sliding_grid_off_burst_worst_err(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0.f : grid->offWorstErr;
}

/// Long enough that a 2 Hz chrome paint shows the dot for at least 0.25 s.
constexpr uint64_t kIoprocSawHoldNs = 500000000ULL;

void quantap_sliding_grid_begin_ioproc(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    if (grid->ioprocBudget > 0 && grid->ioprocFed && grid->ioprocBadCount > 0) {
        grid->ioprocSawUntilNs = quantap_now_ns() + kIoprocSawHoldNs;
        if (grid->offIoprocTotal < UINT32_MAX) grid->offIoprocTotal += 1;
    }
    grid->ioprocBudget = 1;
    grid->ioprocBadCount = 0;
    grid->ioprocOffSame16 = 0;
    grid->ioprocOffMaterial = 0;
    grid->ioprocFed = 0;
    grid->ioprocFirstOff = -1;
    grid->feedFrame = 0;
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_presented_ioproc(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    if (grid->ioprocVisit < 1000000000) {
        grid->ioprocVisit += 1;
    }
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_set_ioproc_budget(QuantapSlidingGrid* grid, int budget) {
    if (grid == nullptr) return;
    if (budget < 0) budget = 0;
    if (budget > 1000000000) budget = 1000000000;
    grid->visitBudget = budget;
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_set_budget_ioproc_used(QuantapSlidingGrid* grid, int used) {
    if (grid == nullptr) return;
    if (used < 0) used = 0;
    if (used > 1000000000) used = 1000000000;
    grid->budgetIoprocUsed = used;
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_note_lock(QuantapSlidingGrid* grid) {
    if (grid == nullptr || grid->ioprocVisit <= 0) return;
    grid->lockIoprocCount = grid->ioprocVisit;
    grid->lockIoprocBudget = grid->visitBudget;
    grid->lockBudgetIoprocUsed = grid->budgetIoprocUsed;
    publishSlidingGridStatus(grid);
}

int quantap_sliding_grid_off_ioproc_run(const QuantapSlidingGrid* grid) {
    if (grid == nullptr) return 0;
    if (grid->lockIoprocCount > 0) return grid->lockIoprocCount;
    return grid->ioprocVisit;
}

int quantap_sliding_grid_ioproc_budget(const QuantapSlidingGrid* grid) {
    if (grid == nullptr) return 0;
    if (grid->lockIoprocCount > 0) return grid->lockIoprocBudget;
    return grid->visitBudget;
}

int quantap_sliding_grid_budget_ioproc_used(const QuantapSlidingGrid* grid) {
    if (grid == nullptr) return 0;
    if (grid->lockIoprocCount > 0) return grid->lockBudgetIoprocUsed;
    return grid->budgetIoprocUsed;
}

static void markIoprocFed(QuantapSlidingGrid* grid, int frames) {
    if (grid == nullptr || frames <= 0) return;
    grid->ioprocFed = 1;
}

uint32_t quantap_sliding_grid_off_ioproc_total(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0u : grid->offIoprocTotal;
}

int quantap_sliding_grid_ioproc_saw_off_unit_dyadic(const QuantapSlidingGrid* grid) {
    if (grid == nullptr) return 0;
    if (grid->ioprocBadCount > 0) return 1;
    if (grid->ioprocSawUntilNs == 0) return 0;
    return quantap_now_ns() < grid->ioprocSawUntilNs ? 1 : 0;
}

int quantap_sliding_grid_ioproc_votes_step(const QuantapSlidingGrid* grid) {
    if (grid == nullptr || grid->ioprocBudget <= 0) return 0;
    return grid->ioprocBadCount > 0 ? 1 : 0;
}

int quantap_sliding_grid_ioproc_first_off(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? -1 : grid->ioprocFirstOff;
}

int quantap_sliding_grid_depth_pad_zeros(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->depthPadZeros;
}

int quantap_sliding_grid_depth_pad_considered(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->depthConsidered;
}

int quantap_sliding_grid_depth_material_strays(const QuantapSlidingGrid* grid) {
    return grid == nullptr ? 0 : grid->depthMaterialStrays;
}

void quantap_sliding_grid_feed_float(
    QuantapSlidingGrid* grid,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int cadenceGood) {
    if (grid == nullptr) return;
    quantap_sliding_grid_begin_ioproc(grid);
    markIoprocFed(grid, frames);
    if (right != nullptr && right != left && leftStride == 1 && rightStride == 1 && left != nullptr) {
        feedStereoFloatPlanarContiguous(grid, left, right, frames, cadenceGood);
        publishSlidingGridStatus(grid);
        return;
    }
    // HAL interleaved float: L at base, R at base+1, stride 2. Same L-then-R
    // NEON classify as planar; scalar golden keeps stride-2 feedChannel.
    if (left != nullptr && right == left + 1 && leftStride == 2 && rightStride == 2) {
        feedStereoFloatInterleavedContiguous(grid, left, frames, cadenceGood);
        publishSlidingGridStatus(grid);
        return;
    }
    feedChannel(grid, left, leftStride, frames, cadenceGood, 0);
    if (right != nullptr && (right != left || rightStride != leftStride)) {
        feedChannel(grid, right, rightStride, frames, cadenceGood, 0);
    }
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_feed_float_scalar(
    QuantapSlidingGrid* grid,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int cadenceGood) {
    if (grid == nullptr) return;
    quantap_sliding_grid_begin_ioproc(grid);
    markIoprocFed(grid, frames);
    feedChannelFloatScalar(grid, left, leftStride, frames, cadenceGood);
    if (right != nullptr && (right != left || rightStride != leftStride)) {
        feedChannelFloatScalar(grid, right, rightStride, frames, cadenceGood);
    }
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_feed_ioproc_block(
    QuantapSlidingGrid* grid,
    const float* samples,
    int count,
    int cadenceGood,
    QuantapIOProcBlockVerdict* verdictOut) {
    feedIOProcBlock(grid, samples, count, cadenceGood, reinterpret_cast<IOProcBlockVerdict*>(verdictOut), 1);
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_feed_ioproc_block_scalar(
    QuantapSlidingGrid* grid,
    const float* samples,
    int count,
    int cadenceGood,
    QuantapIOProcBlockVerdict* verdictOut) {
    feedIOProcBlock(grid, samples, count, cadenceGood, reinterpret_cast<IOProcBlockVerdict*>(verdictOut), 0);
    publishSlidingGridStatus(grid);
}

void quantap_sliding_grid_feed_integer(
    QuantapSlidingGrid* grid,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int cadenceGood) {
    if (grid == nullptr) return;
    markIoprocFed(grid, frames);
    feedChannel(grid, left, leftStride, frames, cadenceGood, 1);
    if (right != nullptr && (right != left || rightStride != leftStride)) {
        feedChannel(grid, right, rightStride, frames, cadenceGood, 1);
    }
    publishSlidingGridStatus(grid);
}

} // extern "C"
