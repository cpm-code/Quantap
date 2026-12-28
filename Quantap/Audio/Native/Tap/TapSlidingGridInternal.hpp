#pragma once

#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "RTHandoff.hpp"

#include <arm_neon.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <time.h>

struct SlidingGridPublishedSnap {
    int state = quantapSlidingStateBuilding;
    int confirmWindows = 0;
    int confirmBits = 0;
    int ioprocBadCount = 0;
    uint64_t ioprocSawUntilNs = 0;
    int lockIoprocCount = 0;
    int ioprocVisit = 0;
    int lockIoprocBudget = 0;
    int visitBudget = 0;
    int lockBudgetIoprocUsed = 0;
    int budgetIoprocUsed = 0;
    int offBurstHard = 0;
    uint32_t offIoprocTotal = 0;
};

struct QuantapSlidingGrid {
    int state = quantapSlidingStateBuilding;
    int goodRun = 0;
    int depthPadZeros = 0;
    int depthConsidered = 0;
    int depthMaterialStrays = 0;
    int depthNonZero = 0;
    int depthFoldedCommitted = 0;
    int confirmWindows = 0;
    int confirmBits = 0;
    int windowHadOff = 0;
    int lastWindowInformative = 0;
    int offBurst = 0;
    int offBurstHard = 0;
    float offFirstErr = 0.f;
    float offWorstErr = 0.f;
    int ioprocBudget = 0;
    int ioprocBadCount = 0;
    int ioprocOffSame16 = 0;
    int ioprocOffMaterial = 0;
    /// Prevents duplicate `begin_ioproc` inside `feed_float` from clearing the dot.
    int ioprocFed = 0;
    int ioprocVisit = 0;
    int visitBudget = 0;
    int budgetIoprocUsed = 0;
    int lockIoprocCount = 0;
    int lockIoprocBudget = 0;
    int lockBudgetIoprocUsed = 0;
    int ioprocFirstOff = -1;
    int feedFrame = 0;
    uint64_t ioprocSawUntilNs = 0;
    /// Monotonic off-IOProc odometer (preserved across rate/depth resets).
    uint32_t offIoprocTotal = 0;
    int windowFrames = quantapDepthWindowFrames;
    int rateKey = 0;
    Seqlock<SlidingGridPublishedSnap> published;
};

inline void publishSlidingGridStatus(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    SlidingGridPublishedSnap snap{};
    snap.state = grid->state;
    snap.confirmWindows = grid->confirmWindows;
    snap.confirmBits = grid->confirmBits;
    snap.ioprocBadCount = grid->ioprocBadCount;
    snap.ioprocSawUntilNs = grid->ioprocSawUntilNs;
    snap.lockIoprocCount = grid->lockIoprocCount;
    snap.ioprocVisit = grid->ioprocVisit;
    snap.lockIoprocBudget = grid->lockIoprocBudget;
    snap.visitBudget = grid->visitBudget;
    snap.lockBudgetIoprocUsed = grid->lockBudgetIoprocUsed;
    snap.budgetIoprocUsed = grid->budgetIoprocUsed;
    snap.offBurstHard = grid->offBurstHard;
    snap.offIoprocTotal = grid->offIoprocTotal;
    grid->published.write(snap);
}

enum RateKind {
    kRateUnknown = 0,
    kRateGood = 1,
    kRateBadShape = 2,
    kRateBadHard = 3
};

struct IOProcLaneClass {
    RateKind kind = kRateUnknown;
    float sample = 0.f;
    float residual = 0.f;
    int32_t word = 0;
};

inline uint32x4_t residualRateGoodMask(float32x4_t residual, const QuantapGridThresholds& t) {
    return vorrq_u32(
        vcltq_f32(residual, vdupq_n_f32(t.maxMeanResidual)),
        vorrq_u32(
            vcltq_f32(residual, vdupq_n_f32(t.residualQuarterHi)),
            vorrq_u32(
                vcltq_f32(residual, vdupq_n_f32(t.residualUnitDyadic25Hi)),
                vcgeq_f32(residual, vdupq_n_f32(t.minHalfResidual)))));
}

float sampleResidualOnly(float sample);
void residualsFloat8(const float* src, float* residualOut);
RateKind classifyFloatRateWithResidual(float sample, float residual);
RateKind classifyFloatRate(float sample);
int rateKindToGridSample(RateKind kind);
int32_t gridWord(float sample);
int32_t gridWordFromThresholds(float sample, const QuantapGridThresholds& t);
void feedDepthFromWord(QuantapSlidingGrid* grid, float residual, int32_t word);
void feedDyGoodSample(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int32_t word);
void noteRateGoodFused(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int32_t word);
void noteRateGood(QuantapSlidingGrid* grid, float sample);
void feedDyBadSample(QuantapSlidingGrid* grid, RateKind kind, float residual);
void noteRateKind(QuantapSlidingGrid* grid, RateKind kind, float sample);
void noteRateKindFused(
    QuantapSlidingGrid* grid,
    RateKind kind,
    float sample,
    float residual,
    int32_t word);
RateKind classifyFeedKind(
    float sample,
    float residual,
    int cadenceGood);
void feedOneFloatFusedWithWord(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    RateKind kind,
    int32_t word);
void feedOneFloatFused(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int cadenceGood,
    const QuantapGridThresholds* thresholds);
void feedChannelFloatScalar(
    QuantapSlidingGrid* grid,
    const float* src,
    int stride,
    int frames,
    int cadenceGood);
void accumulateDepthVerdict(
    IOProcBlockVerdict* verdict,
    RateKind kind,
    float residual,
    int32_t word,
    const QuantapGridThresholds& t);
void accumulateRateVerdict(IOProcBlockVerdict* verdict, RateKind kind);
void classifyIOProcLaneScalar(
    float sample,
    float residual,
    int cadenceGood,
    const QuantapGridThresholds& t,
    IOProcLaneClass* laneOut);
void applyBlockVerdict(
    QuantapSlidingGrid* grid,
    const IOProcLaneClass* lanes,
    int count,
    int frameBase);
IOProcBlockVerdict classifyIOProcBlockScalar(
    const float* samples,
    int count,
    int cadenceGood,
    IOProcLaneClass* lanesOut);
void feedIOProcBlock(
    QuantapSlidingGrid* grid,
    const float* samples,
    int count,
    int cadenceGood,
    IOProcBlockVerdict* verdictOut,
    int useNeonClassify);
void feedChannelFloatContiguous(
    QuantapSlidingGrid* grid,
    const float* src,
    int frames,
    int cadenceGood);
void feedStereoFloatPlanarContiguous(
    QuantapSlidingGrid* grid,
    const float* left,
    const float* right,
    int frames,
    int cadenceGood);
void feedStereoFloatInterleavedContiguous(
    QuantapSlidingGrid* grid,
    const float* interleaved,
    int frames,
    int cadenceGood);
void feedChannel(
    QuantapSlidingGrid* grid,
    const float* src,
    int stride,
    int frames,
    int cadenceGood,
    int isInteger);
void classifyFloatKinds(
    const float* samples,
    int count,
    int* kindsOut);
