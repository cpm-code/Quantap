#include "TruePeakLimiter.hpp"
#include "TruePeakLimiterInternal.hpp"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "UpsamplerDSP.h"

TruePeakLimiter::TruePeakLimiter() {
    struct SharedHalfbandTables {
        std::vector<double> kernel[kMaxStages];
        std::vector<double> poly[kMaxStages];
    };
    static const SharedHalfbandTables tables = [] {
        SharedHalfbandTables t;
        for (int k = 0; k < kMaxStages; ++k) {
            const int taps = kStageTaps[k];
            t.kernel[k].assign(static_cast<size_t>(taps), 0.0);
            makeHalfband(t.kernel[k].data(), taps);
            const int g = polyTaps(taps);
            t.poly[k].assign(static_cast<size_t>(g), 0.0);
            for (int j = 0; j < g; ++j) {
                t.poly[k][static_cast<size_t>(j)] = t.kernel[k][static_cast<size_t>(2 * j)];
            }
        }
        return t;
    }();
    for (int k = 0; k < kMaxStages; ++k) {
        mKernel[k] = tables.kernel[k];
        mPoly[k] = tables.poly[k];
        mStageOvershoot[k] = stageOvershoot(k + 1);
    }
    mOvershoot = mStageOvershoot[kMaxStages - 1];
    setCeilingDb(kDefaultCeilingDb);
}

int TruePeakLimiter::polyTaps(int taps) {
    return (taps + 1) / 2;
}

int TruePeakLimiter::polyDelay(int taps) {
    // Centre tap is odd for 4m-1 half-band; pass-through delay is (c+1)/2 = m low-rate samples.
    return (taps + 1) / 4;
}

double TruePeakLimiter::stageOvershoot(int stages) {
    static const struct StageOvershoots {
        double values[kMaxStages];
    } table = [] {
        std::vector<double> kernels[kMaxStages];
        for (int k = 0; k < kMaxStages; ++k) {
            kernels[k].assign(static_cast<size_t>(kStageTaps[k]), 0.0);
            makeHalfband(kernels[k].data(), kStageTaps[k]);
        }
        StageOvershoots out{};
        for (int s = 1; s <= kMaxStages; ++s) {
            out.values[s - 1] = cascadePassbandPeak(kernels, s);
        }
        return out;
    }();
    const int idx = std::clamp(stages, 1, kMaxStages) - 1;
    return table.values[idx];
}

int TruePeakLimiter::oversamplingFor(double outputRate) {
    if (!(outputRate > 0.0) || !std::isfinite(outputRate)) {
        return kOSMax;
    }
    int os = kOSMin;
    while (os < kOSMax && outputRate * static_cast<double>(os) < kMinDetectRate) {
        os *= 2;
    }
    return os;
}

int TruePeakLimiter::stageTaps(int stage) {
    if (stage < 0 || stage >= kMaxStages) {
        return 0;
    }
    return kStageTaps[stage];
}

int TruePeakLimiter::cascadeDelaySamples(int os) {
    if (os < kOSMin || os > kOSMax) {
        return 0;
    }
    const int stages = stagesFor(os);
    if (stages < 1 || stages > kMaxStages || (1 << stages) != os) {
        return 0;
    }
    // Up+down delay per stage sums to a multiple of 1/2^(stages-1); decimation phases cancel the fraction.
    double total = 0.0;
    for (int k = 0; k < stages; ++k) {
        total += static_cast<double>(kStageTaps[k] - 1) / static_cast<double>(1 << (k + 1));
    }
    return static_cast<int>(std::floor(total + 1e-9));
}

void TruePeakLimiter::makeHalfband(double* h, int taps) {
    quantap_dsp_make_kaiser_sinc(h, taps, 2, 0.5);
    const int c = (taps - 1) / 2;
    double odd = 0.0;
    for (int k = 0; k < taps; ++k) {
        if (k == c) {
            continue;
        }
        if (((k - c) & 1) == 0) {
            h[k] = 0.0;
        } else {
            odd += h[k];
        }
    }
    // Exact half-band: centre=1 and odd taps sum to 1 so zero-stuffed DC is flat.
    h[c] = 1.0;
    const double scale = odd > 0.0 ? 1.0 / odd : 1.0;
    for (int k = 0; k < taps; ++k) {
        if (k != c) {
            h[k] *= scale;
        }
    }
}

double TruePeakLimiter::cascadePassbandPeak(const std::vector<double>* kernels, int stages) {
    // Up+down gain at f: prod_k (|H_k(f/2^(k+1))|/2)^2.
    double peak = 1.0;
    for (int i = 0; i <= kPassbandGrid; ++i) {
        const double f = kPassbandEdge * static_cast<double>(i) / static_cast<double>(kPassbandGrid);
        double gain = 1.0;
        for (int k = 0; k < stages; ++k) {
            const std::vector<double>& h = kernels[k];
            const double w = 2.0 * kPi * f / static_cast<double>(1 << (k + 1));
            double re = 0.0;
            double im = 0.0;
            for (size_t n = 0; n < h.size(); ++n) {
                const double ph = w * static_cast<double>(n);
                re += h[n] * std::cos(ph);
                im -= h[n] * std::sin(ph);
            }
            const double mag = 0.5 * std::sqrt(re * re + im * im);
            gain *= mag * mag;
        }
        peak = std::max(peak, gain);
    }
    return peak;
}

void TruePeakLimiter::branchConv(
    const double* work,
    int n,
    const double* poly,
    int polyN,
    double* out,
    int outStride) {
    // Stride -1 on last tap turns vDSP correlation into convolution.
    vDSP_convD(
        work,
        1,
        poly + (polyN - 1),
        -1,
        out,
        static_cast<vDSP_Stride>(outStride),
        static_cast<vDSP_Length>(n),
        static_cast<vDSP_Length>(polyN));
}

void TruePeakLimiter::prepare(double outputRate, int maxBlock, int multiplier) {
    if (!(outputRate > 0.0) || !std::isfinite(outputRate) || maxBlock <= 0) {
        return;
    }
    ensureCascadeWorker();
    if (mDelayL.empty()) {
        const size_t os = static_cast<size_t>(kChunk) * static_cast<size_t>(kOSMax);
        mDelayL.assign(static_cast<size_t>(kNmax), 0.0);
        mDelayR.assign(static_cast<size_t>(kNmax), 0.0);
        mDequeTime.assign(static_cast<size_t>(kNmax + 1), 0);
        mDequeValue.assign(static_cast<size_t>(kNmax + 1), 1.0);
        for (int j = 0; j < kBoxes; ++j) {
            mBoxRing[j].assign(static_cast<size_t>((kNmax + 1) / kBoxes + 1), 1.0);
        }
        mOSL.assign(os, 0.0);
        mOSR.assign(os, 0.0);
        mPeakOS.assign(os, 0.0);
        mDelayedL.assign(os, 0.0);
        mDelayedR.assign(os, 0.0);
        for (int ch = 0; ch < 2; ++ch) {
            mStage[ch][0].assign(os, 0.0);
            mStage[ch][1].assign(os, 0.0);
            mConvWork[ch][0].assign(os / 2 + static_cast<size_t>(kHalfbandTaps), 0.0);
            mConvWork[ch][1].assign(os / 2 + static_cast<size_t>(kHalfbandTaps), 0.0);
            for (int k = 0; k < kMaxStages; ++k) {
                // polyTaps - 1 low-rate history per phase (down keeps both input phases).
                const size_t h = static_cast<size_t>(polyTaps(kStageTaps[k]) - 1);
                mHistUp[ch][k].assign(h, 0.0);
                mHistDown[ch][k].assign(2 * h, 0.0);
            }
        }
    }
    mPrepared = true;
    setRate(outputRate, multiplier);
    reset();
}

void TruePeakLimiter::setRate(double outputRate, int multiplier) {
    if (!(outputRate > 0.0) || !std::isfinite(outputRate)) {
        return;
    }
    const double prevOutputRate = mOutputRate;
    mOutputRate = outputRate;
    mL = std::max(1, multiplier);
    const int os = oversamplingFor(outputRate);
    if (os != mOS || mStages != stagesFor(os) || std::fabs(outputRate - prevOutputRate) > 1e-6) {
        mOS = os;
        mStages = stagesFor(os);
        mOvershoot = mStageOvershoot[std::clamp(mStages, 1, kMaxStages) - 1];
        mBrick = mCeiling / std::max(1.0, mOvershoot);
        mBrickCurrent = mBrick;
        mBrickStep = 0.0;
        clearCascadeHistory();
    }
    configureCascade();
    const double rOS = detectionRate();
    mFastDecay = std::exp(-1.0 / (kFastRelease * rOS));
    mSlowDecay = std::exp(-1.0 / (kSlowRelease * rOS));
    mReleaseMix = -1.0;
    recomputeWindow();
}

void TruePeakLimiter::configureCascade() {
    // Cancel fractional cascade delay via odd decimation phase at matching 1/2^(k+1) bits.
    double total = 0.0;
    for (int k = 0; k < mStages; ++k) {
        total += static_cast<double>(kStageTaps[k] - 1) / static_cast<double>(1 << (k + 1));
    }
    double frac = total - std::floor(total + 1e-9);
    for (int k = 0; k < kMaxStages; ++k) {
        mDecimPhase[k] = 0;
    }
    for (int k = 0; k < mStages; ++k) {
        const double bit = 1.0 / static_cast<double>(1 << (k + 1));
        if (frac + 1e-9 >= bit) {
            mDecimPhase[k] = 1;
            frac -= bit;
        }
    }
    mCascadeDelay = cascadeDelaySamples(mOS);
}

void TruePeakLimiter::recomputeWindow() {
    // Walk look-ahead >= kLookAheadSeconds up so (look-ahead + cascade) % L == 0.
    int laIn = static_cast<int>(std::ceil(kLookAheadSeconds * mOutputRate - 1e-9));
    laIn = std::max(laIn, 2);
    while ((laIn + mCascadeDelay) % mL != 0) {
        ++laIn;
    }
    int n = laIn * mOS;
    while (n > kNmax && laIn > mL) {
        laIn -= mL;
        n = laIn * mOS;
    }
    n = std::min(n, kNmax);
    // Box support 3(B-1) <= n keeps sliding-min g[s] <= req[s] exact.
    const int box = std::max(1, (n + 1) / kBoxes);
    const bool changed = n != mN || box != mBox;
    // Reset `mWrite` before publishing a smaller `mN` so concurrent `limitOS` never observes `mWrite >= mN`.
    if (changed && mPrepared) {
        mWrite = 0;
    }
    mN = n;
    mBox = box;
    if (mEnabled) {
        mOutputDelay = laIn + mCascadeDelay;
        mTapDelay.store(mOutputDelay / mL, std::memory_order_release);
    }
    if (changed && mPrepared) {
        resetEnvelope();
    }
}

void TruePeakLimiter::resetEnvelope() {
    mWrite = 0;
    mT = 0;
    mUnitySamples = 0;
    mG = 1.0;
    mBrickCurrent = mBrick;
    mBrickStep = 0.0;
    mFastPeak = 0.0;
    mSlowPeak = 0.0;
    mDequeHead = 0;
    mDequeCount = 0;
    const size_t delayClear = std::min(static_cast<size_t>(std::max(mN, 0)), mDelayL.size());
    if (delayClear > 0) {
        std::fill_n(mDelayL.data(), delayClear, 0.0);
        std::fill_n(mDelayR.data(), std::min(delayClear, mDelayR.size()), 0.0);
    }
    // Cap to preallocated capacity when prepared so RT rate changes never allocate.
    const int cap = static_cast<int>(mBoxRing[0].size());
    const int box = (mPrepared && cap > 0) ? std::min(std::max(mBox, 1), cap) : std::max(mBox, 1);
    const size_t need = static_cast<size_t>(box);
    for (int j = 0; j < kBoxes; ++j) {
        if (mBoxRing[j].size() < need) {
            mBoxRing[j].assign(need, 1.0);
        } else {
            std::fill(mBoxRing[j].begin(), mBoxRing[j].end(), 1.0);
        }
        mBoxSum[j] = static_cast<double>(box);
        mBoxIndex[j] = 0;
    }
}

void TruePeakLimiter::clearCascadeHistory() {
    for (int ch = 0; ch < 2; ++ch) {
        for (int k = 0; k < kMaxStages; ++k) {
            std::fill(mHistUp[ch][k].begin(), mHistUp[ch][k].end(), 0.0);
            std::fill(mHistDown[ch][k].begin(), mHistDown[ch][k].end(), 0.0);
        }
    }
}

void TruePeakLimiter::setCeilingDb(double db) {
    if (!std::isfinite(db)) {
        return;
    }
    const double prevBrick = mBrickCurrent;
    mCeilingDb = std::min(0.0, std::max(-24.0, db));
    mCeiling = dbToLin(mCeilingDb);
    mBrick = mCeiling / std::max(1.0, mOvershoot);
    if (mPrepared && mN > 0 && mBrick < prevBrick) {
        mBrickStep = (prevBrick - mBrick) / static_cast<double>(mN);
    } else {
        mBrickCurrent = mBrick;
        mBrickStep = 0.0;
    }
}

void TruePeakLimiter::setEnabled(bool on) {
    const bool wasEnabled = mEnabled;
    mEnabled = on;
    if (!on) {
        mOutputDelay = 0;
        mTapDelay.store(0, std::memory_order_release);
        mG = 1.0;
        mLastGain = 1.0f;
        mTruePeakIn = 0.0f;
    } else if (mPrepared) {
        recomputeWindow();
        if (!wasEnabled) {
            clearCascadeHistory();
            resetEnvelope();
        }
    }
}

void TruePeakLimiter::reset() {
    if (!mPrepared) {
        return;
    }
    std::fill(mDelayL.begin(), mDelayL.end(), 0.0);
    std::fill(mDelayR.begin(), mDelayR.end(), 0.0);
    clearCascadeHistory();
    resetEnvelope();
    mFastPeak = 0.0;
    mSlowPeak = 0.0;
    mLastGain = 1.0f;
    mTruePeakIn = 0.0f;
}
