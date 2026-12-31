#include "InterpolatorDSP.hpp"
#include "InterpolatorDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace {

inline void accumulatePairPhase4Neon(
    const double* __restrict xp,
    const double* __restrict hp,
    int P,
    double* __restrict a0r,
    double* __restrict a0i,
    double* __restrict a1r,
    double* __restrict a1i,
    double* __restrict a2r,
    double* __restrict a2i,
    double* __restrict a3r,
    double* __restrict a3i) {
    const float64x2_t xr0 = vld1q_f64(xp);
    const float64x2_t xi0 = vld1q_f64(xp + 2);
    float64x2_t s0r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 0)), xi0, vld1q_f64(hp + 2));
    float64x2_t s0i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 2)), xi0, vld1q_f64(hp + 0));
    float64x2_t s1r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 4)), xi0, vld1q_f64(hp + 6));
    float64x2_t s1i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 6)), xi0, vld1q_f64(hp + 4));
    float64x2_t s2r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 8)), xi0, vld1q_f64(hp + 10));
    float64x2_t s2i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 10)), xi0, vld1q_f64(hp + 8));
    float64x2_t s3r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 12)), xi0, vld1q_f64(hp + 14));
    float64x2_t s3i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 14)), xi0, vld1q_f64(hp + 12));
    xp += 4;
    hp += 16;
    for (int p = 1; p < P; ++p, xp += 4, hp += 16) {
        const float64x2_t xr = vld1q_f64(xp);
        const float64x2_t xi = vld1q_f64(xp + 2);
        const float64x2_t k0r = vld1q_f64(hp + 0);
        const float64x2_t k0i = vld1q_f64(hp + 2);
        s0r = vfmsq_f64(vfmaq_f64(s0r, xr, k0r), xi, k0i);
        s0i = vfmaq_f64(vfmaq_f64(s0i, xr, k0i), xi, k0r);

        const float64x2_t k1r = vld1q_f64(hp + 4);
        const float64x2_t k1i = vld1q_f64(hp + 6);
        s1r = vfmsq_f64(vfmaq_f64(s1r, xr, k1r), xi, k1i);
        s1i = vfmaq_f64(vfmaq_f64(s1i, xr, k1i), xi, k1r);

        const float64x2_t k2r = vld1q_f64(hp + 8);
        const float64x2_t k2i = vld1q_f64(hp + 10);
        s2r = vfmsq_f64(vfmaq_f64(s2r, xr, k2r), xi, k2i);
        s2i = vfmaq_f64(vfmaq_f64(s2i, xr, k2i), xi, k2r);

        const float64x2_t k3r = vld1q_f64(hp + 12);
        const float64x2_t k3i = vld1q_f64(hp + 14);
        s3r = vfmsq_f64(vfmaq_f64(s3r, xr, k3r), xi, k3i);
        s3i = vfmaq_f64(vfmaq_f64(s3i, xr, k3i), xi, k3r);
    }
    vst1q_f64(a0r, s0r);
    vst1q_f64(a0i, s0i);
    vst1q_f64(a1r, s1r);
    vst1q_f64(a1i, s1i);
    vst1q_f64(a2r, s2r);
    vst1q_f64(a2i, s2i);
    vst1q_f64(a3r, s3r);
    vst1q_f64(a3i, s3i);
}

inline void accumulatePairPhase2Neon(
    const double* __restrict xp,
    const double* __restrict hp,
    int P,
    double* __restrict a0r,
    double* __restrict a0i,
    double* __restrict a1r,
    double* __restrict a1i) {
    const float64x2_t xr0 = vld1q_f64(xp);
    const float64x2_t xi0 = vld1q_f64(xp + 2);
    float64x2_t s0r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 0)), xi0, vld1q_f64(hp + 2));
    float64x2_t s0i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 2)), xi0, vld1q_f64(hp + 0));
    float64x2_t s1r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 4)), xi0, vld1q_f64(hp + 6));
    float64x2_t s1i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 6)), xi0, vld1q_f64(hp + 4));
    xp += 4;
    hp += 8;
    for (int p = 1; p < P; ++p, xp += 4, hp += 8) {
        const float64x2_t xr = vld1q_f64(xp);
        const float64x2_t xi = vld1q_f64(xp + 2);
        const float64x2_t k0r = vld1q_f64(hp + 0);
        const float64x2_t k0i = vld1q_f64(hp + 2);
        s0r = vfmsq_f64(vfmaq_f64(s0r, xr, k0r), xi, k0i);
        s0i = vfmaq_f64(vfmaq_f64(s0i, xr, k0i), xi, k0r);

        const float64x2_t k1r = vld1q_f64(hp + 4);
        const float64x2_t k1i = vld1q_f64(hp + 6);
        s1r = vfmsq_f64(vfmaq_f64(s1r, xr, k1r), xi, k1i);
        s1i = vfmaq_f64(vfmaq_f64(s1i, xr, k1i), xi, k1r);
    }
    vst1q_f64(a0r, s0r);
    vst1q_f64(a0i, s0i);
    vst1q_f64(a1r, s1r);
    vst1q_f64(a1i, s1i);
}

inline void accumulatePairPhase1Neon(
    const double* __restrict xp,
    const double* __restrict hp,
    int P,
    double* __restrict a0r,
    double* __restrict a0i) {
    const float64x2_t xr0 = vld1q_f64(xp);
    const float64x2_t xi0 = vld1q_f64(xp + 2);
    float64x2_t s0r = vfmsq_f64(vmulq_f64(xr0, vld1q_f64(hp + 0)), xi0, vld1q_f64(hp + 2));
    float64x2_t s0i = vfmaq_f64(vmulq_f64(xr0, vld1q_f64(hp + 2)), xi0, vld1q_f64(hp + 0));
    xp += 4;
    hp += 4;
    for (int p = 1; p < P; ++p, xp += 4, hp += 4) {
        const float64x2_t xr = vld1q_f64(xp);
        const float64x2_t xi = vld1q_f64(xp + 2);
        const float64x2_t k0r = vld1q_f64(hp + 0);
        const float64x2_t k0i = vld1q_f64(hp + 2);
        s0r = vfmsq_f64(vfmaq_f64(s0r, xr, k0r), xi, k0i);
        s0i = vfmaq_f64(vfmaq_f64(s0i, xr, k0i), xi, k0r);
    }
    vst1q_f64(a0r, s0r);
    vst1q_f64(a0i, s0i);
}

} // namespace

void InterpolatorDSP::prepareInput(const double* inAudio) {
    if (mPartitioned) {
        fftInputPartitioned(inAudio);
    } else {
        fftInputUnpartitioned(inAudio);
    }
}

void InterpolatorDSP::applyPrimary(double* outAudio) {
    if (outAudio == nullptr) return;
    if (!mKernelBank) {
        std::fill_n(outAudio, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
        return;
    }
    if (mPartitioned) {
        applyPartitioned(*mKernelBank, mWsA, mOlaTail.data(), outAudio);
    } else {
        applyUnpartitioned(*mKernelBank, mWsA, outAudio);
    }
}

void InterpolatorDSP::applySecondary(double* outAudio) {
    if (outAudio == nullptr) return;
    if (!mKernelBankB) {
        std::fill_n(outAudio, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
        return;
    }
    ApplyWorkspace& ws = mWsB.ready ? mWsB : mWsA;
    if (mPartitioned) {
        applyPartitioned(*mKernelBankB, ws, mOlaTailB.data(), outAudio);
    } else {
        applyUnpartitioned(*mKernelBankB, ws, outAudio);
    }
}

void InterpolatorDSP::process(const double* inAudio, double* outAudio) {
    prepareInput(inAudio);
    applyPrimary(outAudio);
}

void InterpolatorDSP::processDual(const double* inAudio, double* outA, double* outB) {
    prepareInput(inAudio);
    if (outA != nullptr) {
        applyPrimary(outA);
    }
    if (outB != nullptr) {
        applySecondary(outB);
    }
}

void InterpolatorDSP::fftInputUnpartitioned(const double* inAudio) {
    const int half = mFFTSize / 2;
    overlapSaveStage(mTime.data(), mHistory.data(), inAudio, mOverlap, mInputBlock, mFFTSize);
    if (!mKernelBank && !mKernelBankB) {
        return;
    }
    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &inputFFT, 1, static_cast<vDSP_Length>(half));
    fftWith(mWsA, inputFFT, FFT_FORWARD);
}

void InterpolatorDSP::applyUnpartitioned(const KernelBank& bank, ApplyWorkspace& ws, double* outAudio) const {
    const int half = mFFTSize / 2;
    const int overlap = mOverlap;
    DSPDoubleSplitComplex inputFFT{const_cast<double*>(mInputRe.data()), const_cast<double*>(mInputIm.data())};
    DSPDoubleSplitComplex work{ws.workRe.data(), ws.workIm.data()};
    const double* kRe = bank.re.data();
    const double* kIm = bank.im.data();
    double* phaseBase = mL == 1 ? outAudio : ws.phaseOut.data();
    for (int p = 0; p < mL; ++p) {
        DSPDoubleSplitComplex kernel{
            const_cast<double*>(kRe) + static_cast<size_t>(p * half),
            const_cast<double*>(kIm) + static_cast<size_t>(p * half)};
        packedSpectrumMul(&inputFFT, &kernel, &work, static_cast<vDSP_Length>(half));

        fftWith(ws, work, FFT_INVERSE);
        // Keep fused NEON unpack+scale directly into dest instead of vDSP_ztocD + vDSP_vsmulD.
        double* dest = (mL == 1) ? outAudio : (phaseBase + static_cast<size_t>(p) * static_cast<size_t>(mInputBlock));
        const float64x2_t vScale = vdupq_n_f64(mScaleFactor);
        int j = 0;
        int idx = overlap;
        if ((idx & 1) != 0 && j < mInputBlock) {
            dest[j++] = work.imagp[idx >> 1] * mScaleFactor;
            ++idx;
        }
        for (; j + 4 <= mInputBlock; j += 4, idx += 4) {
            const int k = idx >> 1;
            const float64x2x2_t out = {{vmulq_f64(vld1q_f64(work.realp + k), vScale),
                                        vmulq_f64(vld1q_f64(work.imagp + k), vScale)}};
            vst2q_f64(dest + j, out);
        }
        for (; j < mInputBlock; ++j, ++idx) {
            dest[j] = ((idx & 1) == 0 ? work.realp[idx >> 1] : work.imagp[idx >> 1]) * mScaleFactor;
        }
    }
    if (mL > 1) {
        interleavePhasesNeon(phaseBase, mInputBlock, mL, outAudio);
    }
}

void InterpolatorDSP::fftInputPartitioned(const double* inAudio) {
    const int half = mFFTSize / 2;
    const int B = mInputBlock;
    const int P = mParts;
    const size_t dbl = sizeof(double);

    mFdlHead = (mFdlHead + 1) % P;
    DSPDoubleSplitComplex x{
        mFdlRe.data() + static_cast<size_t>(mFdlHead) * static_cast<size_t>(half),
        mFdlIm.data() + static_cast<size_t>(mFdlHead) * static_cast<size_t>(half)};
    const int halfB = B / 2;
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(inAudio), 2, &x, 1, static_cast<vDSP_Length>(halfB));
    std::memset(x.realp + halfB, 0, static_cast<size_t>(halfB) * dbl);
    std::memset(x.imagp + halfB, 0, static_cast<size_t>(halfB) * dbl);
    fftWith(mWsA, x, FFT_FORWARD);
}

void InterpolatorDSP::applyPartitioned(
    const KernelBank& bank,
    ApplyWorkspace& ws,
    double* olaTail,
    double* outAudio) const {
    const int half = mFFTSize / 2;
    const int B = mInputBlock;
    const int P = mParts;
    const size_t specStride = static_cast<size_t>(half);
    const int nStrips = half / kStripBins;
    const int groups4 = mL / 4;
    const int rem = mL % 4;
    const bool hasGroup2 = rem >= 2;
    const bool hasRem1 = (rem & 1) != 0;

    const double* fdlRe = mFdlRe.data();
    const double* fdlIm = mFdlIm.data();
    const double* hp = bank.packed.data();
    double* accRe = ws.accRe.data();
    double* accIm = ws.accIm.data();
    double* xStrip = ws.xStrip.data();
    const size_t pairXStride = static_cast<size_t>(P) * 4u;

    for (int s = 0; s < nStrips; ++s) {
        const int k0 = s * kStripBins;
        // Stage 16 bins (1 cache line of re + 1 of im) across all P partitions in logical order so inner loops are linear and wrap-free.
        int src = mFdlHead;
        for (int p = 0; p < P; ++p) {
            const double* xr = fdlRe + static_cast<size_t>(src) * specStride + k0;
            const double* xi = fdlIm + static_cast<size_t>(src) * specStride + k0;
            double* dst = xStrip + static_cast<size_t>(p) * 4u;
            for (int pair = 0; pair < kStripPairs; ++pair, dst += pairXStride) {
                vst1q_f64(dst, vld1q_f64(xr + pair * 2));
                vst1q_f64(dst + 2, vld1q_f64(xi + pair * 2));
            }
            if (--src < 0) src = P - 1;
        }
        if (s == 0) {
            const double* dcNyq = bank.dcNyq.data();
            double* accDC = ws.accDC.data();
            double* accNyq = ws.accNyq.data();
            for (int phase = 0; phase < mL; ++phase) {
                const double* dn = dcNyq + static_cast<size_t>(phase) * static_cast<size_t>(P) * 2u;
                double dc = 0.0;
                double nyq = 0.0;
                for (int p = 0; p < P; ++p) {
                    const double* xp = xStrip + static_cast<size_t>(p) * 4u;
                    dc += xp[0] * dn[static_cast<size_t>(p) * 2u];
                    nyq += xp[2] * dn[static_cast<size_t>(p) * 2u + 1u];
                }
                accDC[phase] = dc;
                accNyq[phase] = nyq;
            }
        }
        for (int g = 0; g < groups4; ++g) {
            const size_t basePhase = static_cast<size_t>(g * 4) * specStride + static_cast<size_t>(k0);
            double* a0r = accRe + basePhase;
            double* a0i = accIm + basePhase;
            double* a1r = a0r + specStride;
            double* a1i = a0i + specStride;
            double* a2r = a0r + specStride * 2u;
            double* a2i = a0i + specStride * 2u;
            double* a3r = a0r + specStride * 3u;
            double* a3i = a0i + specStride * 3u;
            for (int pair = 0; pair < kStripPairs; ++pair) {
                const int off = pair * 2;
                accumulatePairPhase4Neon(
                    xStrip + static_cast<size_t>(pair) * pairXStride,
                    hp,
                    P,
                    a0r + off, a0i + off,
                    a1r + off, a1i + off,
                    a2r + off, a2i + off,
                    a3r + off, a3i + off);
                hp += static_cast<size_t>(P) * 16u;
            }
        }
        if (hasGroup2) {
            const size_t basePhase = static_cast<size_t>(groups4 * 4) * specStride + static_cast<size_t>(k0);
            double* a0r = accRe + basePhase;
            double* a0i = accIm + basePhase;
            double* a1r = a0r + specStride;
            double* a1i = a0i + specStride;
            for (int pair = 0; pair < kStripPairs; ++pair) {
                const int off = pair * 2;
                accumulatePairPhase2Neon(
                    xStrip + static_cast<size_t>(pair) * pairXStride,
                    hp,
                    P,
                    a0r + off, a0i + off,
                    a1r + off, a1i + off);
                hp += static_cast<size_t>(P) * 8u;
            }
        }
        if (hasRem1) {
            const size_t basePhase = static_cast<size_t>(mL - 1) * specStride + static_cast<size_t>(k0);
            double* a0r = accRe + basePhase;
            double* a0i = accIm + basePhase;
            for (int pair = 0; pair < kStripPairs; ++pair) {
                const int off = pair * 2;
                accumulatePairPhase1Neon(
                    xStrip + static_cast<size_t>(pair) * pairXStride,
                    hp,
                    P,
                    a0r + off, a0i + off);
                hp += static_cast<size_t>(P) * 4u;
            }
        }
    }

    double* phaseBase = mL == 1 ? outAudio : ws.phaseOut.data();
    const double* accDC = ws.accDC.data();
    const double* accNyq = ws.accNyq.data();
    for (int phase = 0; phase < mL; ++phase) {
        DSPDoubleSplitComplex acc{
            accRe + static_cast<size_t>(phase) * specStride,
            accIm + static_cast<size_t>(phase) * specStride};
        acc.realp[0] = accDC[phase];
        acc.imagp[0] = accNyq[phase];

        fftWith(ws, acc, FFT_INVERSE);
        double* tail = olaTail + static_cast<size_t>(phase) * static_cast<size_t>(B);
        double* phaseRow = phaseBase + static_cast<size_t>(phase) * static_cast<size_t>(B);
        unpackScaleOLAPhaseNeon(acc, mScaleFactor, tail, phaseRow, B);
    }
    if (mL > 1) {
        interleavePhasesNeon(phaseBase, B, mL, outAudio);
    }
}
