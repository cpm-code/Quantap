#pragma once

#include "SpectrumFFT.h"
#include "AudioDeadlineShared.h"

struct QuantapSpectrumMeterKernel {
    double rmsMeanSq = 0;
    double truePeakAbs = 0;
    double crestPeakRMS = 0;
    int32_t clipCount = 0;
    int32_t truePeakClipCount = 0;
    TruePeakState tpL{};
    TruePeakState tpR{};
    Biquad kShelfL{};
    Biquad kShelfR{};
    Biquad kHPL{};
    Biquad kHPR{};
    double kFs = 0;
    /// Mean of the last 4 / 30 completed 100 ms sub-blocks.
    double lufsMomentaryMs = 0;
    double lufsShortMs = 0;
    /// Gating blocks: momentary value at every completed sub-block once 4 exist, in a fixed ring.
    double lufsBlocks[kLUFSGatingBlocks] = {};
    int lufsBlockHead = 0;
    int lufsBlockCount = 0;
    mutable bool cachedLUFSDirty = true;
    mutable int32_t cachedLUFSGate = 0;
    mutable double cachedLUFSGatedMs = 0;
    /// Completed 100 ms sub-block mean squares, newest at `lufsSubHead`.
    double lufsSub[kLUFSShortBlocks] = {};
    int lufsSubHead = -1;
    int lufsSubCount = 0;
    /// Sub-block in progress.
    double lufsBlockAcc = 0;
    int lufsBlockFrames = 0;
    int lufsBlockSize = 0;
    /// Grown on demand; meter runs on the spectrum queue, not HAL.
    std::vector<double> planarL;
    std::vector<double> planarR;
    std::vector<double> truePeakL;
    std::vector<double> truePeakR;
    std::vector<double> truePeakWork;
    std::vector<double> truePeakAcc;

    void ensureScratch(int frames) {
        const size_t n = static_cast<size_t>(std::max(frames, 0));
        if (planarL.size() < n) {
            planarL.resize(n);
            planarR.resize(n);
            truePeakL.resize(n);
            truePeakR.resize(n);
            truePeakWork.resize(n + static_cast<size_t>(TruePeakState::kTail));
        }
        if (truePeakAcc.size() < static_cast<size_t>(kTruePeakTile)) {
            truePeakAcc.resize(static_cast<size_t>(kTruePeakTile));
        }
    }

    void reset() {
        truePeakAbs = 0;
        rmsMeanSq = 0;
        crestPeakRMS = 0;
        clipCount = 0;
        truePeakClipCount = 0;
        tpL.reset();
        tpR.reset();
        lufsMomentaryMs = 0;
        lufsShortMs = 0;
        lufsBlockHead = 0;
        lufsBlockCount = 0;
        cachedLUFSDirty = true;
        cachedLUFSGate = 0;
        cachedLUFSGatedMs = 0;
        std::fill(std::begin(lufsSub), std::end(lufsSub), 0.0);
        lufsSubHead = -1;
        lufsSubCount = 0;
        lufsBlockAcc = 0;
        lufsBlockFrames = 0;
        kShelfL.reset();
        kShelfR.reset();
        kHPL.reset();
        kHPR.reset();
    }

    void adoptRate(double fs) {
        const double rate = std::isfinite(fs) && fs >= kPCMMinRate ? fs : kPCMMinRate;
        kShelfL = preFilter(rate);
        kShelfR = preFilter(rate);
        kHPL = rlbHighpass(rate);
        kHPR = rlbHighpass(rate);
        kFs = rate;
        lufsBlockSize = std::max(static_cast<int>(std::round(kLUFSSubBlock * rate)), 1);
        lufsBlockFrames = 0;
        lufsBlockAcc = 0;
    }

    double meanOfLastSubBlocks(int n) const {
        const int count = std::min(n, lufsSubCount);
        if (count <= 0) {
            return 0;
        }
        double sum = 0;
        for (int k = 0; k < count; ++k) {
            const int i = (lufsSubHead - k + kLUFSShortBlocks) % kLUFSShortBlocks;
            sum += lufsSub[i];
        }
        return sum / static_cast<double>(count);
    }

    /// Gating blocks oldest → newest, so the gated sums in `quantap_spectrum_meter_kernel_copy` accumulate the same bits.
    template <typename F>
    void forEachGatingBlock(F&& f) const {
        int i = lufsBlockHead - lufsBlockCount;
        if (i < 0) {
            i += kLUFSGatingBlocks;
        }
        for (int k = 0; k < lufsBlockCount; ++k) {
            f(lufsBlocks[i]);
            i += 1;
            if (i == kLUFSGatingBlocks) {
                i = 0;
            }
        }
    }

    /// Called when a 100 ms sub-block completes with mean square `ms`.
    void completeSubBlock(double ms) {
        lufsSubHead = (lufsSubHead + 1) % kLUFSShortBlocks;
        lufsSub[lufsSubHead] = ms;
        if (lufsSubCount < kLUFSShortBlocks) {
            lufsSubCount += 1;
        }
        lufsMomentaryMs = meanOfLastSubBlocks(kLUFSMomentaryBlocks);
        lufsShortMs = meanOfLastSubBlocks(kLUFSShortBlocks);
        if (lufsSubCount >= kLUFSMomentaryBlocks) {
            lufsBlocks[lufsBlockHead] = lufsMomentaryMs;
            lufsBlockHead += 1;
            if (lufsBlockHead == kLUFSGatingBlocks) {
                lufsBlockHead = 0;
            }
            if (lufsBlockCount < kLUFSGatingBlocks) {
                lufsBlockCount += 1;
            }
            cachedLUFSDirty = true;
        }
    }
};
