#include "HPSSDSP.hpp"
#include "HPSSDSP.h"
#include "QuantapHannWindow.hpp"

#include <arm_neon.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#if QUANTAP_TEST_HOOKS
namespace {

std::atomic<int> gFailPrimarySetup{0};

} // namespace

extern "C" void quantap_hpss_fail_primary_setup_for_test(int fail) {
    gFailPrimarySetup.store(fail != 0 ? 1 : 0, std::memory_order_relaxed);
}
#endif

int HPSSDSP::fftLength(int blockFrames) {
    int frames = std::max(blockFrames, 1);
    int n = 1;
    while (n < frames) {
        n <<= 1;
    }
    if (n > kMaxFFT) {
        n = kMaxFFT;
    }
    if (n < 8) {
        n = 8;
    }
    return n;
}

HPSSDSP::HPSSDSP(int blockFrames, double sampleRate) {
    mMaxFrames = std::max(blockFrames, 1);
    mFFTN = fftLength(mMaxFrames);
    mHop = mFFTN / 4; // 75% overlap for tighter transient resolution (COLA sum = 2.0 with Hann)
    mBins = mFFTN / 2 + 1;
    int log = 0;
    for (int t = mFFTN; t > 1; t >>= 1) {
        log += 1;
    }
    mLog2n = static_cast<vDSP_Length>(log);
#if QUANTAP_TEST_HOOKS
    if (gFailPrimarySetup.load(std::memory_order_relaxed) == 0) {
        mSetup = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
    }
#else
    mSetup = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
#endif

    mWindow.assign(static_cast<size_t>(mFFTN), 0.0);
    for (int i = 0; i < mFFTN; ++i) {
        mWindow[static_cast<size_t>(i)] =
            quantap::dsp::hannWeight(static_cast<double>(i), static_cast<double>(mFFTN), M_PI);
    }
    mPercLo.assign(static_cast<size_t>(mBins), 0);
    mPercHi.assign(static_cast<size_t>(mBins), 0);
    mBinWeight.assign(static_cast<size_t>(mBins), 1.0);
    mLongLowWeight.assign(static_cast<size_t>(mBins), 1.0);
    mLongPending.assign(static_cast<size_t>(mHop), 0.0);
    mMagHist.assign(static_cast<size_t>(kMaxHistory * mBins), 0.0);
    mHarmSorted.assign(static_cast<size_t>(kMaxHistory * mBins), 0.0);
    mPercSorted.assign(static_cast<size_t>(kMaxMedianBins), 0.0);
    mInHist.assign(static_cast<size_t>(mFFTN), 0.0);
    mInCarry.assign(static_cast<size_t>(mHop), 0.0);
    mInScratch.assign(static_cast<size_t>(mHop + mMaxFrames), 0.0);
    mOlaH.assign(static_cast<size_t>(mFFTN), 0.0);
    mOlaP.assign(static_cast<size_t>(mFFTN), 0.0);
    mOutH.assign(static_cast<size_t>(mFFTN + mMaxFrames), 0.0);
    mOutP.assign(static_cast<size_t>(mFFTN + mMaxFrames), 0.0);
    const int half = mFFTN / 2;
    mTime.assign(static_cast<size_t>(mFFTN), 0.0);
    mRe.assign(static_cast<size_t>(half), 0.0);
    mIm.assign(static_cast<size_t>(half), 0.0);
    mMag.assign(static_cast<size_t>(mBins), 0.0);
    mHarm.assign(static_cast<size_t>(mBins), 0.0);
    mPerc.assign(static_cast<size_t>(mBins), 0.0);
    mHr.assign(static_cast<size_t>(half), 0.0);
    mHi.assign(static_cast<size_t>(half), 0.0);

    if (mFFTN >= kShortMinPrimaryFFT && mSetup != nullptr) {
        mShortFFTN = mFFTN / 4;
        mShortHop = mShortFFTN / 4;
        mShortBins = mShortFFTN / 2 + 1;
        mShortLog2n = mLog2n - 2;
        mShortSetup = vDSP_create_fftsetupD(mShortLog2n, kFFTRadix2);
        if (mShortSetup != nullptr) {
            const int shortHalf = mShortFFTN / 2;
            mShortWindow.assign(static_cast<size_t>(mShortFFTN), 0.0);
            for (int i = 0; i < mShortFFTN; ++i) {
                mShortWindow[static_cast<size_t>(i)] =
                    quantap::dsp::hannWeight(static_cast<double>(i), static_cast<double>(mShortFFTN), M_PI);
            }
            mShortPercLo.assign(static_cast<size_t>(mShortBins), 0);
            mShortPercHi.assign(static_cast<size_t>(mShortBins), 0);
            mShortBinWeight.assign(static_cast<size_t>(mShortBins), 0.0);
            mShortMagHist.assign(static_cast<size_t>(kMaxShortHistory * mShortBins), 0.0);
            mShortHarmSorted.assign(static_cast<size_t>(kMaxShortHistory * mShortBins), 0.0);
            mShortPercSorted.assign(static_cast<size_t>(kMaxMedianBins), 0.0);
            mShortInHist.assign(static_cast<size_t>(mShortFFTN), 0.0);
            mShortRe.assign(static_cast<size_t>(shortHalf), 0.0);
            mShortIm.assign(static_cast<size_t>(shortHalf), 0.0);
            mShortMag.assign(static_cast<size_t>(mShortBins), 0.0);
            mShortHarm.assign(static_cast<size_t>(mShortBins), 0.0);
            mShortPerc.assign(static_cast<size_t>(mShortBins), 0.0);
        } else {
            mShortFFTN = 0;
            mShortHop = 0;
            mShortBins = 0;
        }
    }
    prepareForSampleRate(sampleRate, true);
}

HPSSDSP::~HPSSDSP() {
    if (mShortSetup) {
        vDSP_destroy_fftsetupD(mShortSetup);
    }
    if (mSetup) {
        vDSP_destroy_fftsetupD(mSetup);
    }
}

void HPSSDSP::setSampleRate(double sampleRate) QUANTAP_RT {
    const double sr = (std::isfinite(sampleRate) && sampleRate >= 1000.0) ? sampleRate : kDefaultSampleRate;
    if (std::fabs(sr - mSampleRate) <= 1e-6) {
        return;
    }
    prepareForSampleRate(sr, false);
}

void HPSSDSP::prepareForSampleRate(double sampleRate, bool force) QUANTAP_RT {
    const double sr = (std::isfinite(sampleRate) && sampleRate >= 1000.0) ? sampleRate : kDefaultSampleRate;
    mSampleRate = sr;
    const double rateScale = std::clamp(sr / kDefaultSampleRate, 1.0, 8.0);
    int hops = static_cast<int>(std::llround(static_cast<double>(kHistory) * rateScale));
    if ((hops & 1) == 0) {
        hops -= 1;
    }
    const int nextHistoryCap = std::clamp(hops, kHistory, kMaxHistory);
    mReleaseCoeff = std::pow(0.55, 1.0 / rateScale);

    auto hfBlend = [](double fHz) noexcept -> double {
        if (fHz <= kDualCrossLoHz) return 0.0;
        if (fHz >= kDualCrossHiHz) return 1.0;
        const double u = (fHz - kDualCrossLoHz) / (kDualCrossHiHz - kDualCrossLoHz);
        return 0.5 * (1.0 - std::cos(M_PI * u));
    };
    auto baseWeight = [](int k, double fHz) noexcept -> double {
        if (k == 0 || fHz < 20.0) return 0.1;
        if (fHz >= 36000.0) return 0.0;
        if (fHz > 24000.0) return 1.0 - (fHz - 24000.0) / 12000.0;
        return 1.0;
    };
    auto fillBarkBounds = [sr](int fftN, int minRadius, int16_t* percLo, int16_t* percHi) noexcept {
        const int half = fftN / 2;
        const int rMax = std::min(kMaxPercRadius, std::max(1, half / 2));
        const int rMin = std::min(minRadius, rMax);
        const double binHz = sr / static_cast<double>(fftN);
        int prevR = rMin;
        int prevLo = 0;
        int prevHi = 0;
        for (int k = 0; k <= half; ++k) {
            const double fKhz = static_cast<double>(k) * binHz * 0.001;
            const double cbwHz = 25.0 + 75.0 * std::pow(1.0 + 1.4 * fKhz * fKhz, 0.69);
            int r = std::clamp(static_cast<int>(std::llround(std::max(400.0, 1.5 * cbwHz) / binHz)), rMin, rMax);
            if (k > 0) r = std::clamp(r, prevR, prevR + 1); // Lipschitz-1 keeps percLo/percHi monotonic.
            prevR = r;
            int lo = k - r;
            int hi = k + r;
            if (lo < 0) {
                lo = 0;
                hi = std::min(half, 2 * r);
            } else if (hi > half) {
                hi = half;
                lo = std::max(0, half - 2 * r);
            }
            if (k > 0) {
                lo = std::max(lo, prevLo);
                hi = std::max(hi, prevHi);
            }
            prevLo = lo;
            prevHi = hi;
            percLo[static_cast<size_t>(k)] = static_cast<int16_t>(lo);
            percHi[static_cast<size_t>(k)] = static_cast<int16_t>(hi);
        }
    };

    const int half = mFFTN / 2;
    const double binHz = sr / static_cast<double>(mFFTN);
    fillBarkBounds(mFFTN, kMinPercRadius, mPercLo.data(), mPercHi.data());
    int mixHalf = 0;
    int lowMixHalf = 0;
    for (int k = 0; k <= half; ++k) {
        const double fHz = static_cast<double>(k) * binHz;
        const double w = baseWeight(k, fHz);
        if (w > 0.0) mixHalf = k;
        const double fullW = w * ((k == 0 || k == half) ? 1.0 : 2.0);
        mBinWeight[static_cast<size_t>(k)] = fullW;
        const double lowW = fullW * (1.0 - hfBlend(fHz));
        mLongLowWeight[static_cast<size_t>(k)] = lowW;
        if (lowW > 0.0) lowMixHalf = k;
    }
    mMixHalf = std::max(mixHalf, std::min(half, 1));
    mLongLowMixHalf = std::max(lowMixHalf, std::min(half, 1));

    mDualWindowActive =
        mShortSetup != nullptr && mShortFFTN > 0 && (sr / static_cast<double>(mShortFFTN)) <= kDualMaxShortBinHz;
    if (mDualWindowActive) {
        mShortReleaseCoeff = std::pow(mReleaseCoeff, 0.25);
        int shortHops = static_cast<int>(std::llround(static_cast<double>(kShortHistory) * rateScale));
        if ((shortHops & 1) == 0) shortHops -= 1;
        mShortHistoryCap = std::clamp(shortHops, kShortHistory, kMaxShortHistory);
        const int shortHalf = mShortFFTN / 2;
        const double shortBinHz = sr / static_cast<double>(mShortFFTN);
        const double ratio = static_cast<double>(mFFTN) / static_cast<double>(mShortFFTN);
        const double energyScale = ratio * ratio; // Parseval normalization to match long-window energy scale.
        fillBarkBounds(mShortFFTN, kShortMinPercRadius, mShortPercLo.data(), mShortPercHi.data());
        int shortMixHalf = 0;
        for (int k = 0; k <= shortHalf; ++k) {
            const double fHz = static_cast<double>(k) * shortBinHz;
            const double sym = (k == 0 || k == shortHalf) ? 1.0 : 2.0;
            const double sw = baseWeight(k, fHz) * hfBlend(fHz) * sym * energyScale;
            mShortBinWeight[static_cast<size_t>(k)] = sw;
            if (sw > 0.0) shortMixHalf = k;
        }
        mShortMixHalf = std::max(shortMixHalf, std::min(shortHalf, 1));
    }

    mHistoryCap = nextHistoryCap;
    if (!force) {
        reset();
    }
}

void HPSSDSP::reset() QUANTAP_RT {
    std::fill(mMagHist.begin(), mMagHist.end(), 0.0);
    std::fill(mHarmSorted.begin(), mHarmSorted.end(), 0.0);
    mHistWrite = 0;
    mHistFilled = 0;
    std::fill(mInHist.begin(), mInHist.end(), 0.0);
    std::fill(mInCarry.begin(), mInCarry.end(), 0.0);
    std::fill(mLongPending.begin(), mLongPending.end(), 0.0);
    mLongPendingCount = 0;
    mCarryCount = 0;
    std::fill(mOlaH.begin(), mOlaH.end(), 0.0);
    std::fill(mOlaP.begin(), mOlaP.end(), 0.0);
    std::fill(mOutH.begin(), mOutH.end(), 0.0);
    std::fill(mOutP.begin(), mOutP.end(), 0.0);
    mOutCount = 0;
    mPrevHopMix = 0.0;
    mLongLowEH = 0.0;
    mLongLowEP = 0.0;
    mShortEH = 0.0;
    mShortEP = 0.0;
    mFullBinsDirty = false;
    if (mShortFFTN > 0) {
        std::fill(mShortMagHist.begin(), mShortMagHist.end(), 0.0);
        std::fill(mShortHarmSorted.begin(), mShortHarmSorted.end(), 0.0);
        std::fill(mShortInHist.begin(), mShortInHist.end(), 0.0);
        mShortHistWrite = 0;
        mShortHistFilled = 0;
    }
}

void HPSSDSP::split(
    const double* input,
    int frames,
    double* harmonic,
    double* percussive,
    double* mixOut) QUANTAP_RT {
    run(input, frames, harmonic, percussive, mixOut);
}

void HPSSDSP::fillMix(const double* input, int frames, double* mixOut) QUANTAP_RT {
    run(input, frames, nullptr, nullptr, mixOut);
}

void HPSSDSP::run(
    const double* input,
    int frames,
    double* harmonic,
    double* percussive,
    double* mixOut) QUANTAP_RT {
    const int nFrames = std::min(std::max(frames, 0), mMaxFrames);
    if (nFrames <= 0 || input == nullptr) {
        return;
    }
    if (mSetup == nullptr) {
        if (mixOut != nullptr) {
            std::memset(mixOut, 0, static_cast<size_t>(nFrames) * sizeof(double));
        }
        if (harmonic != nullptr) {
            std::memset(harmonic, 0, static_cast<size_t>(nFrames) * sizeof(double));
        }
        if (percussive != nullptr) {
            std::memset(percussive, 0, static_cast<size_t>(nFrames) * sizeof(double));
        }
        return;
    }
    const bool reconstruct = harmonic != nullptr && percussive != nullptr;
    const int total = mCarryCount + nFrames;
    if (mCarryCount > 0) {
        std::memcpy(mInScratch.data(), mInCarry.data(), static_cast<size_t>(mCarryCount) * sizeof(double));
    }
    std::memcpy(mInScratch.data() + mCarryCount, input, static_cast<size_t>(nFrames) * sizeof(double));
    const bool dual = dualWindowActive() && (mixOut != nullptr || mLongPendingCount > 0);
    const int stepHop = dual ? mShortHop : mHop;
    const double releaseCoeff = dual ? mShortReleaseCoeff : mReleaseCoeff;
    int pos = 0;
    int mixIdx = 0;
    while (pos + stepHop <= total) {
        double rawMix = 0.0;
        if (dual) {
            const double* chunk = mInScratch.data() + pos;
            std::memcpy(
                mLongPending.data() + mLongPendingCount, chunk, static_cast<size_t>(stepHop) * sizeof(double));
            mLongPendingCount += stepHop;
            processShortHop(chunk);
            if (mLongPendingCount >= mHop) {
                (void)processHop(mLongPending.data(), reconstruct);
                mLongPendingCount = 0;
            }
            if (mHistFilled > 0) {
                const double eH = mLongLowEH + mShortEH;
                const double eP = mLongLowEP + mShortEP;
                rawMix = eP / (eH + eP + 1e-18);
            }
        } else {
            rawMix = processHop(mInScratch.data() + pos, reconstruct);
        }
        const double safeRaw = std::isfinite(rawMix) ? std::clamp(rawMix, 0.0, 1.0) : 0.0;
        const double safePrev = std::isfinite(mPrevHopMix) ? std::clamp(mPrevHopMix, 0.0, 1.0) : 0.0;
        // Asymmetric smoothing: instant attack for transients, rate-constant release (~9.7 ms).
        const double hopMix =
            (safeRaw >= safePrev) ? safeRaw : (releaseCoeff * safePrev + (1.0 - releaseCoeff) * safeRaw);
        if (mixOut) {
            const int jStart = std::max(0, mCarryCount - pos);
            const double step = (hopMix - safePrev) / static_cast<double>(stepHop);
            const double base = safePrev;
            const float64x2_t vBase = vdupq_n_f64(base);
            const float64x2_t vStep = vdupq_n_f64(step);
            const float64x2_t vStep2 = vdupq_n_f64(step * 2.0);
            float64x2_t vIdx{static_cast<double>(jStart + 1), static_cast<double>(jStart + 2)};
            float64x2_t vCur = vfmaq_f64(vBase, vStep, vIdx);
            int j = jStart;
            for (; j + 2 <= stepHop; j += 2) {
                vst1q_f64(mixOut + mixIdx, vCur);
                mixIdx += 2;
                vCur = vaddq_f64(vCur, vStep2);
            }
            for (; j < stepHop; ++j) {
                mixOut[mixIdx++] = base + step * static_cast<double>(j + 1);
            }
        }
        mPrevHopMix = hopMix;
        pos += stepHop;
    }
    mCarryCount = total - pos;
    if (mCarryCount > 0) {
        std::memcpy(mInCarry.data(), mInScratch.data() + pos, static_cast<size_t>(mCarryCount) * sizeof(double));
    }
    if (mixOut) {
        const double tailMix = std::isfinite(mPrevHopMix) ? std::clamp(mPrevHopMix, 0.0, 1.0) : 0.0;
        while (mixIdx < nFrames) {
            mixOut[mixIdx] = tailMix;
            mixIdx += 1;
        }
    }
    if (reconstruct) {
        emitTime(nFrames, harmonic, percussive);
    }
}

namespace {

void updateHarmonicMedians(
    const double* mag,
    double* magHist,
    double* harmSorted,
    double* harm,
    int half,
    int histWrite,
    int histFilled,
    int historyCap) noexcept {
    const bool evict = histFilled == historyCap;
    for (int k = 0; k <= half; ++k) {
        double* ring = magHist + static_cast<size_t>(k) * historyCap;
        double* sorted = harmSorted + static_cast<size_t>(k) * historyCap;
        const double v = mag[static_cast<size_t>(k)];
        int count = histFilled;
        if (evict) {
            HPSSDSP::sortedReplace(sorted, count, ring[histWrite], v);
        } else {
            HPSSDSP::sortedInsert(sorted, count, v);
        }
        ring[histWrite] = v;
        harm[static_cast<size_t>(k)] = HPSSDSP::medianSorted(sorted, count);
    }
}

void updatePercussiveMedians(
    const double* mag,
    const int16_t* percLo,
    const int16_t* percHi,
    double* percSorted,
    double* perc,
    int half) noexcept {
    int curLo = percLo[0];
    int curHi = percHi[0];
    int count = 0;
    for (int j = curLo; j <= curHi; ++j) {
        HPSSDSP::sortedInsert(percSorted, count, mag[static_cast<size_t>(j)]);
    }
    perc[0] = HPSSDSP::medianSorted(percSorted, count);
    for (int k = 1; k <= half; ++k) {
        const int nextLo = percLo[k];
        const int nextHi = percHi[k];
        if (nextLo == curLo + 1 && nextHi == curHi + 1) {
            HPSSDSP::sortedReplace(
                percSorted, count, mag[static_cast<size_t>(curLo)], mag[static_cast<size_t>(nextHi)]);
            curLo = nextLo;
            curHi = nextHi;
        } else {
            // Remove before inserting so count never exceeds kMaxMedianBins transiently.
            while (curLo < nextLo) {
                HPSSDSP::sortedRemove(percSorted, count, mag[static_cast<size_t>(curLo)]);
                curLo += 1;
            }
            while (curHi < nextHi) {
                curHi += 1;
                HPSSDSP::sortedInsert(percSorted, count, mag[static_cast<size_t>(curHi)]);
            }
        }
        perc[static_cast<size_t>(k)] = HPSSDSP::medianSorted(percSorted, count);
    }
}

struct EnergyPair {
    double eH = 0.0;
    double eP = 0.0;
};

template <bool Reconstruct>
EnergyPair computeSoftMaskAndEnergyImpl(
    const double* harm,
    const double* perc,
    const double* mag,
    const double* binWeight,
    const double* re,
    const double* im,
    double* hr,
    double* hi,
    int half,
    int activeHalf) noexcept {
    double eH = 0.0;
    double eP = 0.0;
    auto doEdgeBin = [&](int k) {
        const double h2 = harm[static_cast<size_t>(k)] * harm[static_cast<size_t>(k)];
        const double p2 = perc[static_cast<size_t>(k)] * perc[static_cast<size_t>(k)];
        if constexpr (Reconstruct) {
            const double den = h2 + p2 + 1e-18;
            const double mh = h2 / den;
            if (k == 0) {
                hr[0] = re[0] * mh;
            } else {
                hi[0] = im[0] * mh;
            }
        }
        const double h4 = h2 * h2;
        const double p4 = p2 * p2 * 1.44; // beta=1.2 transient margin
        const double den4 = h4 + p4 + 1e-18;
        const double e = mag[static_cast<size_t>(k)] * mag[static_cast<size_t>(k)] * binWeight[static_cast<size_t>(k)];
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    };
    doEdgeBin(0);
    const float64x2_t vEps = vdupq_n_f64(1e-18);
    const float64x2_t vMargin4 = vdupq_n_f64(1.44);
    const float64x2_t vOne = vdupq_n_f64(1.0);
    float64x2_t vEH = vdupq_n_f64(0.0);
    float64x2_t vEP = vdupq_n_f64(0.0);
    const int loopEnd = activeHalf;
    int k = 1;
    for (; k + 2 <= loopEnd; k += 2) {
        const float64x2_t vh = vld1q_f64(harm + k);
        const float64x2_t vp = vld1q_f64(perc + k);
        const float64x2_t vm = vld1q_f64(mag + k);
        const float64x2_t vw = vld1q_f64(binWeight + k);
        const float64x2_t h2 = vmulq_f64(vh, vh);
        const float64x2_t p2 = vmulq_f64(vp, vp);
        if constexpr (Reconstruct) {
            const float64x2_t invDen = vdivq_f64(vOne, vaddq_f64(vaddq_f64(h2, p2), vEps));
            const float64x2_t mh = vmulq_f64(h2, invDen);
            const float64x2_t vre = vld1q_f64(re + k);
            const float64x2_t vim = vld1q_f64(im + k);
            vst1q_f64(hr + k, vmulq_f64(vre, mh));
            vst1q_f64(hi + k, vmulq_f64(vim, mh));
        }
        const float64x2_t h4 = vmulq_f64(h2, h2);
        const float64x2_t p4 = vmulq_f64(vmulq_f64(p2, p2), vMargin4);
        const float64x2_t invDen4 = vdivq_f64(vOne, vaddq_f64(vaddq_f64(h4, p4), vEps));
        const float64x2_t e = vmulq_f64(vmulq_f64(vm, vm), vw);
        vEH = vaddq_f64(vEH, vmulq_f64(e, vmulq_f64(h4, invDen4)));
        vEP = vaddq_f64(vEP, vmulq_f64(e, vmulq_f64(p4, invDen4)));
    }
    eH += vgetq_lane_f64(vEH, 0) + vgetq_lane_f64(vEH, 1);
    eP += vgetq_lane_f64(vEP, 0) + vgetq_lane_f64(vEP, 1);
    for (; k < loopEnd; ++k) {
        const double h2 = harm[static_cast<size_t>(k)] * harm[static_cast<size_t>(k)];
        const double p2 = perc[static_cast<size_t>(k)] * perc[static_cast<size_t>(k)];
        if constexpr (Reconstruct) {
            const double mh = h2 / (h2 + p2 + 1e-18);
            hr[static_cast<size_t>(k)] = re[static_cast<size_t>(k)] * mh;
            hi[static_cast<size_t>(k)] = im[static_cast<size_t>(k)] * mh;
        }
        const double h4 = h2 * h2;
        const double p4 = p2 * p2 * 1.44;
        const double den4 = h4 + p4 + 1e-18;
        const double e = mag[static_cast<size_t>(k)] * mag[static_cast<size_t>(k)] * binWeight[static_cast<size_t>(k)];
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    }
    if (activeHalf > 0 && activeHalf == half) {
        doEdgeBin(half);
    } else if (activeHalf > 0 && activeHalf < half) {
        const double h2 = harm[static_cast<size_t>(activeHalf)] * harm[static_cast<size_t>(activeHalf)];
        const double p2 = perc[static_cast<size_t>(activeHalf)] * perc[static_cast<size_t>(activeHalf)];
        const double h4 = h2 * h2;
        const double p4 = p2 * p2 * 1.44;
        const double den4 = h4 + p4 + 1e-18;
        const double e =
            mag[static_cast<size_t>(activeHalf)] * mag[static_cast<size_t>(activeHalf)] *
            binWeight[static_cast<size_t>(activeHalf)];
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    }
    return {std::isfinite(eH) ? eH : 0.0, std::isfinite(eP) ? eP : 0.0};
}

EnergyPair computeSoftMaskAndEnergy(
    const double* harm,
    const double* perc,
    const double* mag,
    const double* binWeight,
    const double* re,
    const double* im,
    double* hr,
    double* hi,
    int half,
    int activeHalf,
    bool reconstruct) noexcept {
    return reconstruct
               ? computeSoftMaskAndEnergyImpl<true>(harm, perc, mag, binWeight, re, im, hr, hi, half, half)
               : computeSoftMaskAndEnergyImpl<false>(harm, perc, mag, binWeight, re, im, hr, hi, half, activeHalf);
}

void analyzeHopNEON(
    FFTSetupD setup,
    vDSP_Length log2n,
    int n,
    int h,
    int magEnd,
    const double* samples,
    double* inHist,
    const double* window,
    double* timeOut,
    double* reOut,
    double* imOut,
    double* magOut) noexcept {
    const int half = n / 2;
    if (n > h) {
        std::memmove(inHist, inHist + h, static_cast<size_t>(n - h) * sizeof(double));
    }
    double* dstHist = inHist + (n - h);
    const float64x2_t vLo = vdupq_n_f64(-1e6);
    const float64x2_t vHi = vdupq_n_f64(1e6);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const uint64x2_t vExpMask = vdupq_n_u64(0x7FF0000000000000ULL);
    int i = 0;
    for (; i + 2 <= h; i += 2) {
        const float64x2_t v = vld1q_f64(samples + i);
        const uint64x2_t bad = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(v), vExpMask), vExpMask);
        const float64x2_t clamped = vminq_f64(vHi, vmaxq_f64(vLo, v));
        vst1q_f64(dstHist + i, vbslq_f64(bad, vZero, clamped));
    }
    for (; i < h; ++i) {
        const double s = samples[i];
        dstHist[i] = std::isfinite(s) ? std::clamp(s, -1e6, 1e6) : 0.0;
    }
    // Keep fused NEON window+ctozD in registers instead of vDSP_vmulD followed by vDSP_ctozD.
    int j = 0;
    for (; j + 4 <= n; j += 4) {
        const float64x2_t w0 = vmulq_f64(vld1q_f64(inHist + j), vld1q_f64(window + j));
        const float64x2_t w1 = vmulq_f64(vld1q_f64(inHist + j + 2), vld1q_f64(window + j + 2));
        if (timeOut != nullptr) {
            vst1q_f64(timeOut + j, w0);
            vst1q_f64(timeOut + j + 2, w1);
        }
        const int k = j >> 1;
        vst1q_f64(reOut + k, vuzp1q_f64(w0, w1));
        vst1q_f64(imOut + k, vuzp2q_f64(w0, w1));
    }
    for (; j < n; ++j) {
        const double w = inHist[j] * window[j];
        if (timeOut != nullptr) timeOut[j] = w;
        if ((j & 1) == 0) {
            reOut[j >> 1] = w;
        } else {
            imOut[j >> 1] = w;
        }
    }
    DSPDoubleSplitComplex spec{reOut, imOut};
    vDSP_fft_zripD(setup, &spec, 1, log2n, kFFTDirection_Forward);
    const float64x2_t vHalf = vdupq_n_f64(0.5);
    reOut[0] *= 0.5;
    imOut[0] *= 0.5;
    magOut[0] = std::fabs(reOut[0]);
    magOut[static_cast<size_t>(half)] = std::fabs(imOut[0]);
    int k = 1;
    for (; k + 2 <= magEnd; k += 2) {
        const float64x2_t r = vmulq_f64(vld1q_f64(reOut + k), vHalf);
        const float64x2_t im = vmulq_f64(vld1q_f64(imOut + k), vHalf);
        vst1q_f64(reOut + k, r);
        vst1q_f64(imOut + k, im);
        vst1q_f64(magOut + k, vsqrtq_f64(vfmaq_f64(vmulq_f64(r, r), im, im)));
    }
    for (; k < magEnd; ++k) {
        const double r = reOut[k] * 0.5;
        const double im = imOut[k] * 0.5;
        reOut[k] = r;
        imOut[k] = im;
        magOut[k] = std::sqrt(r * r + im * im);
    }
}

void reconstructOLA(
    FFTSetupD setup,
    vDSP_Length log2n,
    int n,
    int h,
    double* hr,
    double* hi,
    const double* time,
    double* olaH,
    double* olaP,
    double* outH,
    double* outP,
    int outCap,
    int& outCount) noexcept {
    const double inv = 0.5 / static_cast<double>(n);
    DSPDoubleSplitComplex hSpec{hr, hi};
    vDSP_fft_zripD(setup, &hSpec, 1, log2n, kFFTDirection_Inverse);
    // Keep fused NEON unpack+OLA directly from split-complex instead of vDSP_ztocD into dead mTimeH.
    const float64x2_t vInv = vdupq_n_f64(inv);
    const float64x2_t vHalf = vdupq_n_f64(0.5);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const int k = i >> 1;
        const float64x2_t re = vld1q_f64(hr + k);
        const float64x2_t im = vld1q_f64(hi + k);
        const float64x2_t th0 = vmulq_f64(vzip1q_f64(re, im), vInv);
        const float64x2_t th1 = vmulq_f64(vzip2q_f64(re, im), vInv);
        const float64x2_t orig0 = vmulq_f64(vld1q_f64(time + i), vHalf);
        const float64x2_t orig1 = vmulq_f64(vld1q_f64(time + i + 2), vHalf);
        const float64x2_t nextH0 = vaddq_f64(vld1q_f64(olaH + i), th0);
        const float64x2_t nextH1 = vaddq_f64(vld1q_f64(olaH + i + 2), th1);
        const float64x2_t nextP0 = vaddq_f64(vld1q_f64(olaP + i), vsubq_f64(orig0, th0));
        const float64x2_t nextP1 = vaddq_f64(vld1q_f64(olaP + i + 2), vsubq_f64(orig1, th1));
        const uint64x2_t finH0 = vceqq_f64(vsubq_f64(nextH0, nextH0), vZero);
        const uint64x2_t finH1 = vceqq_f64(vsubq_f64(nextH1, nextH1), vZero);
        const uint64x2_t finP0 = vceqq_f64(vsubq_f64(nextP0, nextP0), vZero);
        const uint64x2_t finP1 = vceqq_f64(vsubq_f64(nextP1, nextP1), vZero);
        vst1q_f64(olaH + i, vbslq_f64(finH0, nextH0, vZero));
        vst1q_f64(olaH + i + 2, vbslq_f64(finH1, nextH1, vZero));
        vst1q_f64(olaP + i, vbslq_f64(finP0, nextP0, vZero));
        vst1q_f64(olaP + i + 2, vbslq_f64(finP1, nextP1, vZero));
    }
    for (; i < n; ++i) {
        const double rawH = (i & 1) == 0 ? hr[i >> 1] : hi[i >> 1];
        const double hVal = rawH * inv;
        const double nextH = olaH[static_cast<size_t>(i)] + hVal;
        const double nextP = olaP[static_cast<size_t>(i)] + time[static_cast<size_t>(i)] * 0.5 - hVal;
        olaH[static_cast<size_t>(i)] = std::isfinite(nextH) ? nextH : 0.0;
        olaP[static_cast<size_t>(i)] = std::isfinite(nextP) ? nextP : 0.0;
    }
    if (outCount < 0 || outCount + h > outCap) {
        outCount = 0;
    }
    const size_t hopBytes = static_cast<size_t>(h) * sizeof(double);
    const size_t keepBytes = static_cast<size_t>(n - h) * sizeof(double);
    std::memcpy(outH + outCount, olaH, hopBytes);
    std::memcpy(outP + outCount, olaP, hopBytes);
    outCount += h;
    std::memmove(olaH, olaH + h, keepBytes);
    std::memmove(olaP, olaP + h, keepBytes);
    std::memset(olaH + (n - h), 0, hopBytes);
    std::memset(olaP + (n - h), 0, hopBytes);
}

} // namespace

double HPSSDSP::processHop(const double* samples, bool reconstruct) QUANTAP_RT {
    const int n = mFFTN;
    const int half = mFFTN / 2;
    const int h = mHop;
    if (!mSetup) {
        return 0.0;
    }
    const bool dual = dualWindowActive();
    const int nonReconHalf = dual ? mLongLowMixHalf : mMixHalf;
    if (reconstruct && nonReconHalf < half) {
        mFullBinsDirty = true;
    }
    const int activeHalf = (reconstruct || mFullBinsDirty) ? half : nonReconHalf;
    const int magEnd = (activeHalf < half)
                           ? std::min(half, static_cast<int>(mPercHi[static_cast<size_t>(activeHalf)]) + 1)
                           : half;
    analyzeHopNEON(
        mSetup, mLog2n, n, h, magEnd, samples, mInHist.data(), mWindow.data(),
        reconstruct ? mTime.data() : nullptr, mRe.data(), mIm.data(), mMag.data());
    updateHarmonicMedians(
        mMag.data(), mMagHist.data(), mHarmSorted.data(), mHarm.data(), activeHalf, mHistWrite, mHistFilled, mHistoryCap);
    mHistWrite = (mHistWrite + 1) % mHistoryCap;
    if (mHistFilled < mHistoryCap) {
        mHistFilled += 1;
    }
    updatePercussiveMedians(mMag.data(), mPercLo.data(), mPercHi.data(), mPercSorted.data(), mPerc.data(), activeHalf);
    const double* weights = dual ? mLongLowWeight.data() : mBinWeight.data();
    const EnergyPair ep = computeSoftMaskAndEnergy(
        mHarm.data(), mPerc.data(), mMag.data(), weights,
        mRe.data(), mIm.data(), mHr.data(), mHi.data(), half, activeHalf, reconstruct);
    mLongLowEH = ep.eH;
    mLongLowEP = ep.eP;
    if (reconstruct) {
        reconstructOLA(
            mSetup, mLog2n, n, h,
            mHr.data(), mHi.data(), mTime.data(),
            mOlaH.data(), mOlaP.data(), mOutH.data(), mOutP.data(),
            static_cast<int>(mOutH.size()), mOutCount);
    }
    const double ratio = ep.eP / (ep.eH + ep.eP + 1e-18);
    return std::isfinite(ratio) ? std::clamp(ratio, 0.0, 1.0) : 0.0;
}

void HPSSDSP::processShortHop(const double* samples) QUANTAP_RT {
    const int n = mShortFFTN;
    const int half = n / 2;
    const int activeHalf = mShortMixHalf;
    const int magEnd = (activeHalf < half)
                           ? std::min(half, static_cast<int>(mShortPercHi[static_cast<size_t>(activeHalf)]) + 1)
                           : half;
    analyzeHopNEON(
        mShortSetup, mShortLog2n, n, mShortHop, magEnd, samples, mShortInHist.data(), mShortWindow.data(),
        nullptr, mShortRe.data(), mShortIm.data(), mShortMag.data());
    updateHarmonicMedians(
        mShortMag.data(), mShortMagHist.data(), mShortHarmSorted.data(), mShortHarm.data(),
        activeHalf, mShortHistWrite, mShortHistFilled, mShortHistoryCap);
    mShortHistWrite = (mShortHistWrite + 1) % mShortHistoryCap;
    if (mShortHistFilled < mShortHistoryCap) {
        mShortHistFilled += 1;
    }
    updatePercussiveMedians(
        mShortMag.data(), mShortPercLo.data(), mShortPercHi.data(), mShortPercSorted.data(),
        mShortPerc.data(), activeHalf);
    const EnergyPair ep = computeSoftMaskAndEnergyImpl<false>(
        mShortHarm.data(), mShortPerc.data(), mShortMag.data(), mShortBinWeight.data(),
        nullptr, nullptr, nullptr, nullptr, half, activeHalf);
    mShortEH = ep.eH;
    mShortEP = ep.eP;
}

void HPSSDSP::emitTime(int frames, double* harmonic, double* percussive) QUANTAP_RT {
    const int n = std::min(frames, mOutCount);
    if (n > 0) {
        std::memcpy(harmonic, mOutH.data(), static_cast<size_t>(n) * sizeof(double));
        std::memcpy(percussive, mOutP.data(), static_cast<size_t>(n) * sizeof(double));
        const int keep = mOutCount - n;
        if (keep > 0) {
            std::memmove(mOutH.data(), mOutH.data() + n, static_cast<size_t>(keep) * sizeof(double));
            std::memmove(mOutP.data(), mOutP.data() + n, static_cast<size_t>(keep) * sizeof(double));
        }
        mOutCount = keep;
    }
    if (n < frames) {
        std::memset(harmonic + n, 0, static_cast<size_t>(frames - n) * sizeof(double));
        std::memset(percussive + n, 0, static_cast<size_t>(frames - n) * sizeof(double));
    }
}
