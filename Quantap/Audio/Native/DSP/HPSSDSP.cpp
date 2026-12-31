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

HPSSDSP::HPSSDSP(int blockFrames) {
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
    mRe.assign(static_cast<size_t>(half), 0.0);
    mIm.assign(static_cast<size_t>(half), 0.0);
    mMag.assign(static_cast<size_t>(mBins), 0.0);
    mHarm.assign(static_cast<size_t>(mBins), 0.0);
    mPerc.assign(static_cast<size_t>(mBins), 0.0);
    mHr.assign(static_cast<size_t>(half), 0.0);
    mHi.assign(static_cast<size_t>(half), 0.0);
}

HPSSDSP::~HPSSDSP() {
    if (mSetup) {
        vDSP_destroy_fftsetupD(mSetup);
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
    int pos = 0;
    int mixIdx = 0;
    while (pos + mHop <= total) {
        const double rawMix = processHop(mInScratch.data() + pos, reconstruct);
        const double safeRaw = std::isfinite(rawMix) ? std::clamp(rawMix, 0.0, 1.0) : 0.0;
        const double safePrev = std::isfinite(mPrevHopMix) ? std::clamp(mPrevHopMix, 0.0, 1.0) : 0.0;
        // Asymmetric smoothing: instant attack for transients, smooth release to avoid chatter.
        const double hopMix = (safeRaw >= safePrev) ? safeRaw : (0.55 * safePrev + 0.45 * safeRaw);
        if (mixOut) {
            const int jStart = std::max(0, mCarryCount - pos);
            const double step = (hopMix - safePrev) / static_cast<double>(mHop);
            const double base = safePrev;
            const float64x2_t vBase = vdupq_n_f64(base);
            const float64x2_t vStep = vdupq_n_f64(step);
            const float64x2_t vStep2 = vdupq_n_f64(step * 2.0);
            float64x2_t vIdx{static_cast<double>(jStart + 1), static_cast<double>(jStart + 2)};
            float64x2_t vCur = vfmaq_f64(vBase, vStep, vIdx);
            int j = jStart;
            for (; j + 2 <= mHop; j += 2) {
                vst1q_f64(mixOut + mixIdx, vCur);
                mixIdx += 2;
                vCur = vaddq_f64(vCur, vStep2);
            }
            for (; j < mHop; ++j) {
                mixOut[mixIdx++] = base + step * static_cast<double>(j + 1);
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
    double* percSorted,
    double* perc,
    int half,
    int medianBins) noexcept {
    const int r = medianBins / 2;
    int count = 0;
    const int seed = std::min(half, r);
    for (int k = 0; k <= seed; ++k) {
        HPSSDSP::sortedInsert(percSorted, count, mag[static_cast<size_t>(k)]);
    }
    for (int k = 0; k <= half; ++k) {
        perc[static_cast<size_t>(k)] = HPSSDSP::medianSorted(percSorted, count);
        const int leave = k - r;
        const int enter = k + r + 1;
        if (leave >= 0 && enter <= half) {
            HPSSDSP::sortedReplace(percSorted, count, mag[static_cast<size_t>(leave)], mag[static_cast<size_t>(enter)]);
        } else {
            if (leave >= 0) {
                HPSSDSP::sortedRemove(percSorted, count, mag[static_cast<size_t>(leave)]);
            }
            if (enter <= half) {
                HPSSDSP::sortedInsert(percSorted, count, mag[static_cast<size_t>(enter)]);
            }
        }
    }
}

template <bool Reconstruct>
double computeSoftMaskAndEnergyImpl(
    const double* harm,
    const double* perc,
    const double* mag,
    const double* re,
    const double* im,
    double* hr,
    double* hi,
    int half) noexcept {
    double eH = 0.0;
    double eP = 0.0;
    // De-weight DC and lowest 2 bins where linear-phase pre-ringing is inaudible.
    auto binWeight = [](int k) noexcept -> double {
        if (k <= 1) return 0.1;
        if (k == 2) return 0.4;
        return 1.0;
    };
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
        const double w = binWeight(k);
        const double h4 = h2 * h2;
        const double p4 = p2 * p2 * 1.44; // beta=1.2 transient margin
        const double den4 = h4 + p4 + 1e-18;
        const double e = mag[static_cast<size_t>(k)] * mag[static_cast<size_t>(k)] * w;
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    };
    doEdgeBin(0);
    const float64x2_t vEps = vdupq_n_f64(1e-18);
    const float64x2_t vMargin4 = vdupq_n_f64(1.44);
    const float64x2_t vTwo = vdupq_n_f64(2.0);
    const float64x2_t vOne = vdupq_n_f64(1.0);
    float64x2_t vEH = vdupq_n_f64(0.0);
    float64x2_t vEP = vdupq_n_f64(0.0);
    int k = 1;
    // Scalar for bins 1..2 so perceptual weighting applies cleanly.
    for (; k < half && k <= 2; ++k) {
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
        const double e = mag[static_cast<size_t>(k)] * mag[static_cast<size_t>(k)] * 2.0 * binWeight(k);
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    }
    for (; k + 2 <= half; k += 2) {
        const float64x2_t vh = vld1q_f64(harm + k);
        const float64x2_t vp = vld1q_f64(perc + k);
        const float64x2_t vm = vld1q_f64(mag + k);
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
        const float64x2_t e = vmulq_f64(vmulq_f64(vm, vm), vTwo);
        vEH = vaddq_f64(vEH, vmulq_f64(e, vmulq_f64(h4, invDen4)));
        vEP = vaddq_f64(vEP, vmulq_f64(e, vmulq_f64(p4, invDen4)));
    }
    eH += vgetq_lane_f64(vEH, 0) + vgetq_lane_f64(vEH, 1);
    eP += vgetq_lane_f64(vEP, 0) + vgetq_lane_f64(vEP, 1);
    for (; k < half; ++k) {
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
        const double e = mag[static_cast<size_t>(k)] * mag[static_cast<size_t>(k)] * 2.0;
        eH += e * (h4 / den4);
        eP += e * (p4 / den4);
    }
    if (half > 0) {
        doEdgeBin(half);
    }
    const double ratio = eP / (eH + eP + 1e-18);
    return std::isfinite(ratio) ? std::clamp(ratio, 0.0, 1.0) : 0.0;
}

double computeSoftMaskAndEnergy(
    const double* harm,
    const double* perc,
    const double* mag,
    const double* re,
    const double* im,
    double* hr,
    double* hi,
    int half,
    bool reconstruct) noexcept {
    return reconstruct
               ? computeSoftMaskAndEnergyImpl<true>(harm, perc, mag, re, im, hr, hi, half)
               : computeSoftMaskAndEnergyImpl<false>(harm, perc, mag, re, im, hr, hi, half);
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

double HPSSDSP::processHop(const double* samples, bool reconstruct) {
    const int n = mFFTN;
    const int half = mFFTN / 2;
    const int h = mHop;
    if (n > h) {
        std::memmove(mInHist.data(), mInHist.data() + h, static_cast<size_t>(n - h) * sizeof(double));
    }
    double* dstHist = mInHist.data() + (n - h);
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
    if (!mSetup) {
        vDSP_vmulD(mInHist.data(), 1, mWindow.data(), 1, mTime.data(), 1, static_cast<vDSP_Length>(n));
        return 0.0;
    }
    // Keep fused NEON window+ctozD in registers instead of vDSP_vmulD followed by vDSP_ctozD.
    double* histPtr = mInHist.data();
    double* winPtr = mWindow.data();
    double* timePtr = mTime.data();
    double* reOut = mRe.data();
    double* imOut = mIm.data();
    int j = 0;
    for (; j + 4 <= n; j += 4) {
        const float64x2_t w0 = vmulq_f64(vld1q_f64(histPtr + j), vld1q_f64(winPtr + j));
        const float64x2_t w1 = vmulq_f64(vld1q_f64(histPtr + j + 2), vld1q_f64(winPtr + j + 2));
        vst1q_f64(timePtr + j, w0);
        vst1q_f64(timePtr + j + 2, w1);
        const int k = j >> 1;
        vst1q_f64(reOut + k, vuzp1q_f64(w0, w1));
        vst1q_f64(imOut + k, vuzp2q_f64(w0, w1));
    }
    for (; j < n; ++j) {
        const double w = histPtr[j] * winPtr[j];
        timePtr[j] = w;
        if ((j & 1) == 0) {
            reOut[j >> 1] = w;
        } else {
            imOut[j >> 1] = w;
        }
    }
    DSPDoubleSplitComplex spec{reOut, imOut};
    vDSP_fft_zripD(mSetup, &spec, 1, mLog2n, kFFTDirection_Forward);
    const float64x2_t vHalf = vdupq_n_f64(0.5);
    mRe[0] *= 0.5;
    mIm[0] *= 0.5;
    mMag[0] = std::fabs(mRe[0]);
    mMag[static_cast<size_t>(half)] = std::fabs(mIm[0]);
    double* rePtr = mRe.data();
    double* imPtr = mIm.data();
    double* magPtr = mMag.data();
    int k = 1;
    for (; k + 2 <= half; k += 2) {
        const float64x2_t r = vmulq_f64(vld1q_f64(rePtr + k), vHalf);
        const float64x2_t im = vmulq_f64(vld1q_f64(imPtr + k), vHalf);
        vst1q_f64(rePtr + k, r);
        vst1q_f64(imPtr + k, im);
        vst1q_f64(magPtr + k, vsqrtq_f64(vfmaq_f64(vmulq_f64(r, r), im, im)));
    }
    for (; k < half; ++k) {
        const double r = rePtr[k] * 0.5;
        const double im = imPtr[k] * 0.5;
        rePtr[k] = r;
        imPtr[k] = im;
        magPtr[k] = std::sqrt(r * r + im * im);
    }
    updateHarmonicMedians(
        mMag.data(), mMagHist.data(), mHarmSorted.data(), mHarm.data(), half, mHistWrite, mHistFilled, kHistory);
    mHistWrite = (mHistWrite + 1) % kHistory;
    if (mHistFilled < kHistory) {
        mHistFilled += 1;
    }
    updatePercussiveMedians(mMag.data(), mPercSorted.data(), mPerc.data(), half, kMedianBins);
    const double hopMix = computeSoftMaskAndEnergy(
        mHarm.data(), mPerc.data(), mMag.data(), mRe.data(), mIm.data(), mHr.data(), mHi.data(), half, reconstruct);
    if (reconstruct) {
        reconstructOLA(
            mSetup, mLog2n, n, h,
            mHr.data(), mHi.data(), mTime.data(),
            mOlaH.data(), mOlaP.data(), mOutH.data(), mOutP.data(),
            static_cast<int>(mOutH.size()), mOutCount);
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
