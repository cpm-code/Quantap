#include "TapSlidingGridInternal.hpp"

extern "C" {

const char* quantap_sliding_grid_probe_token(const QuantapSlidingGrid* grid) {
    if (grid == nullptr) return "build";
    switch (grid->state) {
    case quantapSlidingStateOn:
        return "on";
    case quantapSlidingStateOff:
        return "off";
    default:
        return "build";
    }
}

int quantap_sliding_grid_depth_grid_bits(
    int padZeros,
    int padConsidered,
    int materialStrays,
    int depthConsidered,
    int windowFrames) {
    if (materialStrays >= 1) {
        if (padConsidered <= 0) return 0;
        const QuantapGridThresholds t = quantap_grid_thresholds();
        const float padRate = (float)padZeros / (float)padConsidered;
        if (padRate >= t.minPadRateForScaled16) return 0;
        return 24;
    }
    if (padConsidered <= 16) return 0;
    const int window = windowFrames > 0 ? windowFrames : (int)quantapDepthWindowFrames;
    if (depthConsidered < window) return 0;
    return 16;
}

static int windowFoldIsModified(const QuantapSlidingGrid* grid) {
    if (grid->depthMaterialStrays < 1 || grid->depthConsidered <= 0) return 0;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float padRate =
        (float)grid->depthPadZeros / (float)grid->depthConsidered;
    return padRate >= t.minPadRateForScaled16 ? 1 : 0;
}

/// Dense windows only (>= `confirmMinConsidered`), so mostly-silent windows cannot false-lock Play.
static void noteConfirmWindow(QuantapSlidingGrid* grid, int folded) {
    QuantapGridThresholds t = quantap_grid_thresholds();
    if (grid->windowFrames > 1) t.confirmMinConsidered = grid->windowFrames / 2;
    const int dense = grid->depthConsidered >= t.confirmMinConsidered;
    if (grid->windowHadOff) {
        grid->lastWindowInformative = 1;
        return;
    }
    if (!dense) {
        grid->lastWindowInformative = 0;
        return;
    }
    if (folded == 16 || folded == 24) {
        grid->lastWindowInformative = 1;
        int cap = t.confirmWindows;
        if (cap < 1) cap = 1;
        if (grid->confirmBits == folded) {
            if (grid->confirmWindows < cap) grid->confirmWindows += 1;
        } else {
            grid->confirmBits = folded;
            grid->confirmWindows = 1;
        }
        return;
    }
    if (windowFoldIsModified(grid)) {
        grid->lastWindowInformative = 1;
        grid->confirmWindows = 0;
        grid->confirmBits = 0;
        return;
    }
    grid->lastWindowInformative = 0;
}

void quantap_sliding_grid_commit_depth_window(QuantapSlidingGrid* grid) {
    if (grid == nullptr) return;
    const int folded = grid->depthNonZero > 0
                           ? quantap_sliding_grid_depth_grid_bits(
                                 grid->depthPadZeros,
                                 grid->depthConsidered,
                                 grid->depthMaterialStrays,
                                 grid->depthConsidered,
                                 grid->windowFrames)
                           : 0;
    if (grid->depthFoldedCommitted != 24 && folded != 0) {
        grid->depthFoldedCommitted = folded;
    }
    noteConfirmWindow(grid, folded);
    grid->windowHadOff = 0;
    grid->depthPadZeros = 0;
    grid->depthConsidered = 0;
    grid->depthMaterialStrays = 0;
    grid->depthNonZero = 0;
}

int quantap_sliding_grid_depth_bits_folded(const QuantapSlidingGrid* grid) {
    if (grid == nullptr || grid->state != quantapSlidingStateOn) return 0;
    return grid->depthFoldedCommitted;
}

void quantap_sliding_grid_snapshot_hunt(
    const QuantapSlidingGrid* grid,
    QuantapSlidingGridHuntSnapshot* out) {
    if (out == nullptr) return;
    *out = QuantapSlidingGridHuntSnapshot{};
    out->ioprocFirstOff = -1; // Matches quantap_sliding_grid_ioproc_first_off(null).
    if (grid == nullptr) return;
    const int state = grid->state;
    out->slidingOn = state == quantapSlidingStateOn ? 1 : 0;
    out->slidingOff = state == quantapSlidingStateOff ? 1 : 0;
    out->slidingBuilding = state == quantapSlidingStateBuilding ? 1 : 0;
    out->slidingGoodRun = grid->goodRun;
    out->depthPadZeros = grid->depthPadZeros;
    out->depthConsidered = grid->depthConsidered;
    out->depthMaterialStrays = grid->depthMaterialStrays;
    out->depthFoldedBits = state == quantapSlidingStateOn
                               ? grid->depthFoldedCommitted
                               : 0;
    out->offBurst = grid->offBurst;
    out->ioprocBudget = grid->ioprocBudget;
    out->ioprocBadCount = grid->ioprocBadCount;
    out->ioprocOffSame16 = grid->ioprocOffSame16;
    out->ioprocOffMaterial = grid->ioprocOffMaterial;
    out->ioprocFirstOff = grid->ioprocFirstOff;
    out->offBurstHard = grid->offBurstHard;
    out->offBurstFirstErr = grid->offFirstErr;
    out->offBurstWorstErr = grid->offWorstErr;
    out->confirmWindows = grid->confirmWindows;
    out->confirmBits = grid->confirmBits;
    out->lastWindowInformative = grid->lastWindowInformative;
    out->ioprocSeq = grid->ioprocVisit > 0 ? (uint64_t)grid->ioprocVisit : 0;
}
} // extern "C"

void feedOneFloatFused(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int cadenceGood,
    const QuantapGridThresholds* thresholds) {
    const RateKind kind = classifyFeedKind(sample, residual, cadenceGood);
    int32_t word = 0;
    if ((kind == kRateGood || kind == kRateUnknown) && std::isfinite(sample)) {
        word = thresholds != nullptr
                   ? gridWordFromThresholds(sample, *thresholds)
                   : gridWord(sample);
    }
    feedOneFloatFusedWithWord(grid, sample, residual, kind, word);
}

void feedChannelFloatScalar(
    QuantapSlidingGrid* grid,
    const float* src,
    int stride,
    int frames,
    int cadenceGood) {
    if (grid == nullptr || src == nullptr || frames <= 0 || stride <= 0) return;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    for (int i = 0; i < frames; i++) {
        grid->feedFrame = i;
        const float sample = src[(ptrdiff_t)i * (ptrdiff_t)stride];
        const float residual = sampleResidualOnly(sample);
        feedOneFloatFused(grid, sample, residual, cadenceGood, &t);
    }
}

float sampleResidual(float sample, float* scaledOut) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float scaled = sample * t.scale24;
    if (scaledOut != nullptr) *scaledOut = scaled;
    const float rounded = std::nearbyintf(scaled);
    return std::fabs(scaled - rounded);
}

float sampleResidualOnly(float sample) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float scaled = sample * t.scale24;
    const float rounded = std::nearbyintf(scaled);
    return std::fabs(scaled - rounded);
}

void residualsFloat8(const float* src, float* residualOut) {
    const float scale = quantap_grid_thresholds().scale24;
    for (int base = 0; base < 8; base += 4) {
        const float32x4_t v = vld1q_f32(src + base);
        const float32x4_t scaled = vmulq_n_f32(v, scale);
        const float32x4_t residual = vabdq_f32(scaled, vrndnq_f32(scaled));
        vst1q_f32(residualOut + base, residual);
    }
}

RateKind classifyFloatRateWithResidual(float sample, float residual) {
    if (sample == 0.f) {
        return kRateUnknown;
    }
    if (!std::isfinite(sample) || std::fabs(sample) > 1.f) {
        return kRateBadHard;
    }
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const float absSample = std::fabs(sample);
    if (absSample <= 1.f / t.scale16) {
        return kRateUnknown;
    }
    if (residual < t.maxMeanResidual) return kRateGood;
    if (residual < t.residualQuarterHi) return kRateGood;
    if (residual < t.residualUnitDyadic25Hi) return kRateGood;
    if (residual >= t.minHalfResidual) return kRateGood;
    return kRateBadShape;
}

RateKind classifyFloatRate(float sample) {
    return classifyFloatRateWithResidual(sample, sampleResidualOnly(sample));
}

int rateKindToGridSample(RateKind kind) {
    switch (kind) {
    case kRateGood:
        return quantapGridSampleGood;
    case kRateBadShape:
    case kRateBadHard:
        return quantapGridSampleBad;
    default:
        return quantapGridSampleUnknown;
    }
}

int32_t gridWord(float sample) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    float scaled = sample * t.scale24;
    const float lo = -t.scale24;
    const float hi = t.maxInt24;
    if (scaled < lo) scaled = lo;
    if (scaled > hi) scaled = hi;
    return (int32_t)std::lrint(scaled);
}

int32_t gridWordFromThresholds(float sample, const QuantapGridThresholds& t) {
    float scaled = sample * t.scale24;
    const float lo = -t.scale24;
    const float hi = t.maxInt24;
    if (scaled < lo) scaled = lo;
    if (scaled > hi) scaled = hi;
    return (int32_t)std::lrint(scaled);
}

static void maybeFoldEarly24(QuantapSlidingGrid* grid) {
    if (grid == nullptr || grid->depthFoldedCommitted == 24) return;
    if (grid->depthMaterialStrays < 1) return;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    if (grid->depthConsidered <= 0) return;
    const float padRate =
        (float)grid->depthPadZeros / (float)grid->depthConsidered;
    if (padRate >= t.minPadRateForScaled16) return;
    grid->depthFoldedCommitted = 24;
}

void feedDepthFromWord(QuantapSlidingGrid* grid, float residual, int32_t word) {
    if (grid == nullptr) return;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    const int c = quantap_lsb_class(word, residual, t.maxMeanResidual);
    grid->depthConsidered += 1;
    if (word != 0) grid->depthNonZero += 1;
    if (c == quantapLSBZero) {
        grid->depthPadZeros += 1;
        return;
    }
    if (c == quantapLSBMaterial) {
        grid->depthMaterialStrays += 1;
        maybeFoldEarly24(grid);
    }
}

void feedDyGoodSample(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int32_t word) {
    if (grid == nullptr) return;
    if (std::isfinite(sample)) {
        feedDepthFromWord(grid, residual, word);
    }
    if (grid->ioprocFirstOff >= 0) return;
    grid->state = quantapSlidingStateOn;
    if (grid->goodRun < grid->windowFrames) {
        grid->goodRun += 1;
    }
    grid->offBurst = 0;
    grid->offBurstHard = 0;
    grid->offFirstErr = 0.f;
    grid->offWorstErr = 0.f;
}

void noteRateGoodFused(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    int32_t word) {
    feedDyGoodSample(grid, sample, residual, word);
}

void noteRateGood(QuantapSlidingGrid* grid, float sample) {
    noteRateGoodFused(grid, sample, sampleResidualOnly(sample), gridWord(sample));
}

static void noteOffBurst(QuantapSlidingGrid* grid, RateKind kind, float residual) {
    if (grid->offBurst == 0) {
        grid->offFirstErr = residual;
        grid->offWorstErr = residual;
    } else if (residual > grid->offWorstErr) {
        grid->offWorstErr = residual;
    }
    if (grid->offBurst < 1000000000) {
        grid->offBurst += 1;
    }
    if (grid->ioprocBadCount < 1000000000) {
        grid->ioprocBadCount += 1;
    }
    if (grid->ioprocFirstOff < 0) {
        grid->ioprocFirstOff = grid->feedFrame;
    }
    if (kind == kRateBadHard && grid->offBurstHard < 1000000000) {
        grid->offBurstHard += 1;
    }
}

/// One off-unit-dyadic sample paints Off for the rest of the IOProc and resets clean-window confirm.
void feedDyBadSample(QuantapSlidingGrid* grid, RateKind kind, float residual) {
    if (grid == nullptr) return;
    noteOffBurst(grid, kind, residual);
    grid->goodRun = 0;
    grid->state = quantapSlidingStateOff;
    grid->windowHadOff = 1;
    grid->confirmWindows = 0;
    grid->confirmBits = 0;
    grid->depthFoldedCommitted = 0;
}

static void noteShapeLowByte(QuantapSlidingGrid* grid, float sample) {
    if (grid == nullptr) return;
    const int32_t word = quantap_tap_recovered_int24(sample);
    const int c = quantap_lsb_class(word, 0.f, quantap_grid_thresholds().maxMeanResidual);
    if (c == quantapLSBZero) {
        if (grid->ioprocOffSame16 < 1000000000) grid->ioprocOffSame16 += 1;
    } else if (grid->ioprocOffMaterial < 1000000000) {
        grid->ioprocOffMaterial += 1;
    }
}

void noteRateKind(QuantapSlidingGrid* grid, RateKind kind, float sample) {
    switch (kind) {
    case kRateUnknown:
        // Zero / near-silent: no rate vote, but depth still tests it.
        feedDepthFromWord(grid, sampleResidualOnly(sample), gridWord(sample));
        return;
    case kRateGood:
        noteRateGood(grid, sample);
        return;
    case kRateBadShape:
        feedDyBadSample(grid, kind, sampleResidualOnly(sample));
        noteShapeLowByte(grid, sample);
        return;
    case kRateBadHard:
        feedDyBadSample(grid, kind, sampleResidualOnly(sample));
        return;
    }
}

void noteRateKindFused(
    QuantapSlidingGrid* grid,
    RateKind kind,
    float sample,
    float residual,
    int32_t word) {
    switch (kind) {
    case kRateUnknown:
        // Zero / near-silent: no rate vote, but depth still tests it.
        feedDepthFromWord(grid, residual, word);
        return;
    case kRateGood:
        noteRateGoodFused(grid, sample, residual, word);
        return;
    case kRateBadShape:
        feedDyBadSample(grid, kind, residual);
        noteShapeLowByte(grid, sample);
        return;
    case kRateBadHard:
        feedDyBadSample(grid, kind, residual);
        return;
    }
}

RateKind classifyFeedKind(
    float sample,
    float residual,
    int cadenceGood) {
    if (!cadenceGood && sample != 0.f) {
        return kRateBadHard;
    }
    return classifyFloatRateWithResidual(sample, residual);
}

void feedOneFloatFusedWithWord(
    QuantapSlidingGrid* grid,
    float sample,
    float residual,
    RateKind kind,
    int32_t word) {
    noteRateKindFused(grid, kind, sample, residual, word);
}

void accumulateDepthVerdict(
    IOProcBlockVerdict* verdict,
    RateKind kind,
    float residual,
    int32_t word,
    const QuantapGridThresholds& t) {
    if (verdict == nullptr || (kind != kRateGood && kind != kRateUnknown)) return;
    const int c = quantap_lsb_class(word, residual, t.maxMeanResidual);
    verdict->depthConsidered += 1;
    if (c == quantapLSBZero) {
        verdict->padZeros += 1;
    } else if (c == quantapLSBMaterial) {
        verdict->materialStrays += 1;
    }
}

void accumulateRateVerdict(
    IOProcBlockVerdict* verdict,
    RateKind kind) {
    if (verdict == nullptr) return;
    switch (kind) {
    case kRateGood:
        verdict->dyGood += 1;
        break;
    case kRateBadShape:
    case kRateBadHard:
        verdict->dyOff += 1;
        break;
    default:
        break;
    }
}

void classifyIOProcLaneScalar(
    float sample,
    float residual,
    int cadenceGood,
    const QuantapGridThresholds& t,
    IOProcLaneClass* laneOut) {
    const RateKind kind = classifyFeedKind(sample, residual, cadenceGood);
    int32_t word = 0;
    if ((kind == kRateGood || kind == kRateUnknown) && std::isfinite(sample)) {
        word = gridWordFromThresholds(sample, t);
    }
    laneOut->kind = kind;
    laneOut->sample = sample;
    laneOut->residual = residual;
    laneOut->word = word;
}

void applyBlockVerdict(
    QuantapSlidingGrid* grid,
    const IOProcLaneClass* lanes,
    int count,
    int frameBase) {
    if (grid == nullptr || lanes == nullptr || count <= 0) return;
    for (int i = 0; i < count; i++) {
        grid->feedFrame = frameBase + i;
        noteRateKindFused(grid, lanes[i].kind, lanes[i].sample, lanes[i].residual, lanes[i].word);
    }
}
