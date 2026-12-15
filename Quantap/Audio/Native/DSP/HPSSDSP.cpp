#include "HPSSDSP.hpp"
#include "HPSSDSP.h"
#include "HPSSInverseOverlap.hpp"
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

int HPSSDSP::hopLength(int blockFrames) {
    return fftLength(blockFrames) / 2;
}

HPSSDSP::HPSSDSP(int blockFrames) {
    mMaxFrames = std::max(blockFrames, 1);
    mFFTN = fftLength(mMaxFrames);
    mHop = mFFTN / 2;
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
    if (mSetup != nullptr) {
        mSetupP = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
    }
    quantap_hpss_inverse_prepare();

    mWindow.assign(static_cast<size_t>(mFFTN), 0.0);
    for (int i = 0; i < mFFTN; ++i) {
        mWindow[static_cast<size_t>(i)] =
            quantap::dsp::hannWeight(static_cast<double>(i), static_cast<double>(mFFTN), M_PI);
    }
    mMagHist.assign(static_cast<size_t>(kHistory * mBins), 0.0);
    mHarmSorted.assign(static_cast<size_t>(kHistory * mBins), 0.0);
    mPercSorted.assign(static_cast<size_t>(kMedianBins), 0.0);
    mInHist.assign(static_cast<size_t>(mFFTN), 0.0);
    mInCarry.assign(static_cast<size_t>(mHop), 0.0);
    mInScratch.assign(static_cast<size_t>(mHop + mMaxFrames), 0.0);
    mOlaH.assign(static_cast<size_t>(mFFTN), 0.0);
    mOlaP.assign(static_cast<size_t>(mFFTN), 0.0);
    mOutH.assign(static_cast<size_t>(mFFTN + mMaxFrames), 0.0);
    mOutP.assign(static_cast<size_t>(mFFTN + mMaxFrames), 0.0);
    const int half = mFFTN / 2;
    mTime.assign(static_cast<size_t>(mFFTN), 0.0);
    mTimeH.assign(static_cast<size_t>(mFFTN), 0.0);
    mTimeP.assign(static_cast<size_t>(mFFTN), 0.0);
    mRe.assign(static_cast<size_t>(half), 0.0);
    mIm.assign(static_cast<size_t>(half), 0.0);
    mMag.assign(static_cast<size_t>(mBins), 0.0);
    mHarm.assign(static_cast<size_t>(mBins), 0.0);
    mPerc.assign(static_cast<size_t>(mBins), 0.0);
    mHr.assign(static_cast<size_t>(half), 0.0);
    mHi.assign(static_cast<size_t>(half), 0.0);
    mPr.assign(static_cast<size_t>(half), 0.0);
    mPi.assign(static_cast<size_t>(half), 0.0);
}

HPSSDSP::~HPSSDSP() {
    if (mSetup) {
        vDSP_destroy_fftsetupD(mSetup);
    }
    if (mSetupP) {
        vDSP_destroy_fftsetupD(mSetupP);
    }
}

void HPSSDSP::reset() {
    std::fill(mMagHist.begin(), mMagHist.end(), 0.0);
    std::fill(mHarmSorted.begin(), mHarmSorted.end(), 0.0);
    mHistWrite = 0;
    mHistFilled = 0;
    std::fill(mInHist.begin(), mInHist.end(), 0.0);
    std::fill(mInCarry.begin(), mInCarry.end(), 0.0);
    mCarryCount = 0;
    std::fill(mOlaH.begin(), mOlaH.end(), 0.0);
    std::fill(mOlaP.begin(), mOlaP.end(), 0.0);
    std::fill(mOutH.begin(), mOutH.end(), 0.0);
    std::fill(mOutP.begin(), mOutP.end(), 0.0);
    mOutCount = 0;
    mPrevHopMix = 0.0;
}

void HPSSDSP::split(
    const double* input,
    int frames,
    double* harmonic,
    double* percussive,
    double* mixOut) {
    run(input, frames, harmonic, percussive, mixOut);
}

void HPSSDSP::fillMix(const double* input, int frames, double* mixOut) {
    run(input, frames, nullptr, nullptr, mixOut);
}

void HPSSDSP::run(
    const double* input,
    int frames,
    double* harmonic,
    double* percussive,
    double* mixOut) {
    const int nFrames = std::min(std::max(frames, 0), mMaxFrames);
    if (nFrames <= 0 || mSetup == nullptr) {
        return;
    }
    const bool reconstruct = harmonic != nullptr && percussive != nullptr;
    const int total = mCarryCount + nFrames;
    if (mCarryCount > 0) {
        std::memcpy(mInScratch.data(), mInCarry.data(), static_cast<size_t>(mCarryCount) * sizeof(double));
    }
    std::memcpy(mInScratch.data() + mCarryCount, input, static_cast<size_t>(nFrames) * sizeof(double));
    int pos = 0;
    int mixIdx = 0;
    while (pos + mHop <= total) {
        const double hopMix = processHop(mInScratch.data() + pos, reconstruct);
        if (mixOut) {
            const int jStart = std::max(0, mCarryCount - pos);
            const double step = (hopMix - mPrevHopMix) / static_cast<double>(mHop);
            for (int j = jStart; j < mHop; ++j) {
                mixOut[mixIdx++] = mPrevHopMix + step * static_cast<double>(j + 1);
            }
        }
        mPrevHopMix = hopMix;
        pos += mHop;
    }
    mCarryCount = total - pos;
    if (mCarryCount > 0) {
        std::memcpy(mInCarry.data(), mInScratch.data() + pos, static_cast<size_t>(mCarryCount) * sizeof(double));
    }
    if (mixOut) {
        while (mixIdx < nFrames) {
            mixOut[mixIdx] = mPrevHopMix;
            mixIdx += 1;
        }
    }
    if (reconstruct) {
        emitTime(nFrames, harmonic, percussive);
    }
}

double HPSSDSP::processHop(const double* samples, bool reconstruct) {
    const int n = mFFTN;
    const int half = mFFTN / 2;
    const int h = mHop;
    if (n > h) {
        std::memmove(mInHist.data(), mInHist.data() + h, static_cast<size_t>(n - h) * sizeof(double));
    }
    std::memcpy(mInHist.data() + (n - h), samples, static_cast<size_t>(h) * sizeof(double));
    vDSP_vmulD(mInHist.data(), 1, mWindow.data(), 1, mTime.data(), 1, static_cast<vDSP_Length>(n));
    if (!mSetup) {
        return 0.0;
    }
    DSPDoubleSplitComplex spec{mRe.data(), mIm.data()};
    vDSP_ctozD(
        reinterpret_cast<const DSPDoubleComplex*>(mTime.data()),
        2,
        &spec,
        1,
        static_cast<vDSP_Length>(half));
    vDSP_fft_zripD(mSetup, &spec, 1, mLog2n, kFFTDirection_Forward);
    const double halfScale = 0.5;
    vDSP_vsmulD(mRe.data(), 1, &halfScale, mRe.data(), 1, static_cast<vDSP_Length>(half));
    vDSP_vsmulD(mIm.data(), 1, &halfScale, mIm.data(), 1, static_cast<vDSP_Length>(half));
    mMag[0] = std::fabs(mRe[0]);
    mMag[static_cast<size_t>(half)] = std::fabs(mIm[0]);
    if (half > 1) {
        DSPDoubleSplitComplex midSpec{mRe.data() + 1, mIm.data() + 1};
        vDSP_zvabsD(&midSpec, 1, mMag.data() + 1, 1, static_cast<vDSP_Length>(half - 1));
    }
    // Harmonic axis: swap one value per bin in sorted kHistory ring.
    const bool evict = mHistFilled == kHistory;
    for (int k = 0; k <= half; ++k) {
        double* ring = mMagHist.data() + static_cast<size_t>(k) * kHistory;
        double* sorted = mHarmSorted.data() + static_cast<size_t>(k) * kHistory;
        const double v = mMag[static_cast<size_t>(k)];
        int count = mHistFilled;
        if (evict) {
            sortedRemove(sorted, count, ring[mHistWrite]);
        }
        sortedInsert(sorted, count, v);
        ring[mHistWrite] = v;
        mHarm[static_cast<size_t>(k)] = medianSorted(sorted, count);
    }
    mHistWrite = (mHistWrite + 1) % kHistory;
    if (!evict) {
        mHistFilled += 1;
    }

    // Percussive axis: sliding sorted window [max(0, k-r), min(half, k+r)] across hop.
    {
        const int r = kMedianBins / 2;
        double* win = mPercSorted.data();
        int count = 0;
        const int seed = std::min(half, r);
        for (int k = 0; k <= seed; ++k) {
            sortedInsert(win, count, mMag[static_cast<size_t>(k)]);
        }
        for (int k = 0; k <= half; ++k) {
            mPerc[static_cast<size_t>(k)] = medianSorted(win, count);
            const int leave = k - r;
            if (leave >= 0) {
                sortedRemove(win, count, mMag[static_cast<size_t>(leave)]);
            }
            const int enter = k + r + 1;
            if (enter <= half) {
                sortedInsert(win, count, mMag[static_cast<size_t>(enter)]);
            }
        }
    }

    double eH = 0.0;
    double eP = 0.0;
    auto doEdgeBin = [&](int k) {
        const double h2 = mHarm[static_cast<size_t>(k)] * mHarm[static_cast<size_t>(k)];
        const double p2 = mPerc[static_cast<size_t>(k)] * mPerc[static_cast<size_t>(k)];
        const double den = h2 + p2 + 1e-18;
        const double mh = h2 / den;
        const double mp = p2 / den;
        const double e = mMag[static_cast<size_t>(k)] * mMag[static_cast<size_t>(k)];
        eH += e * mh;
        eP += e * mp;
        if (reconstruct) {
            if (k == 0) {
                mHr[0] = mRe[0] * mh;
                mPr[0] = mRe[0] * mp;
            } else {
                mHi[0] = mIm[0] * mh;
                mPi[0] = mIm[0] * mp;
            }
        }
    };
    doEdgeBin(0);
    const float64x2_t vEps = vdupq_n_f64(1e-18);
    const float64x2_t vTwo = vdupq_n_f64(2.0);
    float64x2_t vEH = vdupq_n_f64(0.0);
    float64x2_t vEP = vdupq_n_f64(0.0);
    const float64x2_t vOne = vdupq_n_f64(1.0);
    int k = 1;
    for (; k + 2 <= half; k += 2) {
        const float64x2_t vh = vld1q_f64(mHarm.data() + k);
        const float64x2_t vp = vld1q_f64(mPerc.data() + k);
        const float64x2_t vm = vld1q_f64(mMag.data() + k);
        const float64x2_t h2 = vmulq_f64(vh, vh);
        const float64x2_t p2 = vmulq_f64(vp, vp);
        const float64x2_t invDen = vdivq_f64(vOne, vaddq_f64(vaddq_f64(h2, p2), vEps));
        const float64x2_t mh = vmulq_f64(h2, invDen);
        const float64x2_t mp = vmulq_f64(p2, invDen);
        const float64x2_t e = vmulq_f64(vmulq_f64(vm, vm), vTwo);
        vEH = vaddq_f64(vEH, vmulq_f64(e, mh));
        vEP = vaddq_f64(vEP, vmulq_f64(e, mp));
        if (reconstruct) {
            const float64x2_t vre = vld1q_f64(mRe.data() + k);
            const float64x2_t vim = vld1q_f64(mIm.data() + k);
            const float64x2_t hr = vmulq_f64(vre, mh);
            const float64x2_t hi = vmulq_f64(vim, mh);
            const float64x2_t pr = vmulq_f64(vre, mp);
            const float64x2_t pi = vmulq_f64(vim, mp);
            vst1q_f64(mHr.data() + k, hr);
            vst1q_f64(mHi.data() + k, hi);
            vst1q_f64(mPr.data() + k, pr);
            vst1q_f64(mPi.data() + k, pi);
        }
    }
    eH += vgetq_lane_f64(vEH, 0) + vgetq_lane_f64(vEH, 1);
    eP += vgetq_lane_f64(vEP, 0) + vgetq_lane_f64(vEP, 1);
    for (; k < half; ++k) {
        const double h2 = mHarm[static_cast<size_t>(k)] * mHarm[static_cast<size_t>(k)];
        const double p2 = mPerc[static_cast<size_t>(k)] * mPerc[static_cast<size_t>(k)];
        const double den = h2 + p2 + 1e-18;
        const double mh = h2 / den;
        const double mp = p2 / den;
        const double e = mMag[static_cast<size_t>(k)] * mMag[static_cast<size_t>(k)] * 2.0;
        eH += e * mh;
        eP += e * mp;
        if (reconstruct) {
            mHr[static_cast<size_t>(k)] = mRe[static_cast<size_t>(k)] * mh;
            mHi[static_cast<size_t>(k)] = mIm[static_cast<size_t>(k)] * mh;
            mPr[static_cast<size_t>(k)] = mRe[static_cast<size_t>(k)] * mp;
            mPi[static_cast<size_t>(k)] = mIm[static_cast<size_t>(k)] * mp;
        }
    }
    if (half > 0) {
        doEdgeBin(half);
    }
    const double hopMix = eP / (eH + eP + 1e-18);
    if (reconstruct) {
        const double inv = 1.0 / static_cast<double>(n);
        quantap_hpss_inverse_pair(
            mSetup, mSetupP, mLog2n, mHr.data(), mHi.data(), mPr.data(), mPi.data(), half);
        DSPDoubleSplitComplex hSpec{mHr.data(), mHi.data()};
        DSPDoubleSplitComplex pSpec{mPr.data(), mPi.data()};
        vDSP_ztocD(&hSpec, 1, reinterpret_cast<DSPDoubleComplex*>(mTimeH.data()), 2, static_cast<vDSP_Length>(half));
        vDSP_ztocD(&pSpec, 1, reinterpret_cast<DSPDoubleComplex*>(mTimeP.data()), 2, static_cast<vDSP_Length>(half));
        // vDSP_vsmaD matches -O3 FMA overlap-add to the bit.
        const vDSP_Length nAll = static_cast<vDSP_Length>(n);
        vDSP_vsmaD(mTimeH.data(), 1, &inv, mOlaH.data(), 1, mOlaH.data(), 1, nAll);
        vDSP_vsmaD(mTimeP.data(), 1, &inv, mOlaP.data(), 1, mOlaP.data(), 1, nAll);
        const int cap = static_cast<int>(mOutH.size());
        if (mOutCount < 0 || mOutCount + h > cap) {
            mOutCount = 0;
        }
        const size_t hopBytes = static_cast<size_t>(h) * sizeof(double);
        const size_t keepBytes = static_cast<size_t>(n - h) * sizeof(double);
        std::memcpy(mOutH.data() + mOutCount, mOlaH.data(), hopBytes);
        std::memcpy(mOutP.data() + mOutCount, mOlaP.data(), hopBytes);
        mOutCount += h;
        std::memmove(mOlaH.data(), mOlaH.data() + h, keepBytes);
        std::memmove(mOlaP.data(), mOlaP.data() + h, keepBytes);
        std::memset(mOlaH.data() + (n - h), 0, hopBytes);
        std::memset(mOlaP.data() + (n - h), 0, hopBytes);
    }
    return hopMix;
}

void HPSSDSP::emitTime(int frames, double* harmonic, double* percussive) {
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
