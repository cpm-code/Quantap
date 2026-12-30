#include "InterpolatorDSP.hpp"
#include "InterpolatorDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace {

template <bool FirstPart>
inline void applyPartitionedPhase4Neon(
    const double* xRe,
    const double* xIm,
    const double* kernelRe,
    const double* kernelIm,
    double* accReBase,
    double* accImBase,
    size_t specStride,
    int tileLen) {
    const double* h0r = kernelRe;
    const double* h0i = kernelIm;
    const double* h1r = kernelRe + tileLen;
    const double* h1i = kernelIm + tileLen;
    const double* h2r = kernelRe + static_cast<size_t>(tileLen) * 2;
    const double* h2i = kernelIm + static_cast<size_t>(tileLen) * 2;
    const double* h3r = kernelRe + static_cast<size_t>(tileLen) * 3;
    const double* h3i = kernelIm + static_cast<size_t>(tileLen) * 3;

    double* a0r = accReBase;
    double* a0i = accImBase;
    double* a1r = accReBase + specStride;
    double* a1i = accImBase + specStride;
    double* a2r = accReBase + specStride * 2;
    double* a2i = accImBase + specStride * 2;
    double* a3r = accReBase + specStride * 3;
    double* a3i = accImBase + specStride * 3;

    int k = 0;
    for (; k + 2 <= tileLen; k += 2) {
        const float64x2_t xr = vld1q_f64(xRe + k);
        const float64x2_t xi = vld1q_f64(xIm + k);
        if constexpr (FirstPart) {
            const float64x2_t k0r = vld1q_f64(h0r + k);
            const float64x2_t k0i = vld1q_f64(h0i + k);
            vst1q_f64(a0r + k, vfmsq_f64(vmulq_f64(xr, k0r), xi, k0i));
            vst1q_f64(a0i + k, vfmaq_f64(vmulq_f64(xr, k0i), xi, k0r));

            const float64x2_t k1r = vld1q_f64(h1r + k);
            const float64x2_t k1i = vld1q_f64(h1i + k);
            vst1q_f64(a1r + k, vfmsq_f64(vmulq_f64(xr, k1r), xi, k1i));
            vst1q_f64(a1i + k, vfmaq_f64(vmulq_f64(xr, k1i), xi, k1r));

            const float64x2_t k2r = vld1q_f64(h2r + k);
            const float64x2_t k2i = vld1q_f64(h2i + k);
            vst1q_f64(a2r + k, vfmsq_f64(vmulq_f64(xr, k2r), xi, k2i));
            vst1q_f64(a2i + k, vfmaq_f64(vmulq_f64(xr, k2i), xi, k2r));

            const float64x2_t k3r = vld1q_f64(h3r + k);
            const float64x2_t k3i = vld1q_f64(h3i + k);
            vst1q_f64(a3r + k, vfmsq_f64(vmulq_f64(xr, k3r), xi, k3i));
            vst1q_f64(a3i + k, vfmaq_f64(vmulq_f64(xr, k3i), xi, k3r));
        } else {
            const float64x2_t k0r = vld1q_f64(h0r + k);
            const float64x2_t k0i = vld1q_f64(h0i + k);
            vst1q_f64(a0r + k, vfmsq_f64(vfmaq_f64(vld1q_f64(a0r + k), xr, k0r), xi, k0i));
            vst1q_f64(a0i + k, vfmaq_f64(vfmaq_f64(vld1q_f64(a0i + k), xr, k0i), xi, k0r));

            const float64x2_t k1r = vld1q_f64(h1r + k);
            const float64x2_t k1i = vld1q_f64(h1i + k);
            vst1q_f64(a1r + k, vfmsq_f64(vfmaq_f64(vld1q_f64(a1r + k), xr, k1r), xi, k1i));
            vst1q_f64(a1i + k, vfmaq_f64(vfmaq_f64(vld1q_f64(a1i + k), xr, k1i), xi, k1r));

            const float64x2_t k2r = vld1q_f64(h2r + k);
            const float64x2_t k2i = vld1q_f64(h2i + k);
            vst1q_f64(a2r + k, vfmsq_f64(vfmaq_f64(vld1q_f64(a2r + k), xr, k2r), xi, k2i));
            vst1q_f64(a2i + k, vfmaq_f64(vfmaq_f64(vld1q_f64(a2i + k), xr, k2i), xi, k2r));

            const float64x2_t k3r = vld1q_f64(h3r + k);
            const float64x2_t k3i = vld1q_f64(h3i + k);
            vst1q_f64(a3r + k, vfmsq_f64(vfmaq_f64(vld1q_f64(a3r + k), xr, k3r), xi, k3i));
            vst1q_f64(a3i + k, vfmaq_f64(vfmaq_f64(vld1q_f64(a3i + k), xr, k3i), xi, k3r));
        }
    }
    if (k < tileLen) {
        const double xr = xRe[k];
        const double xi = xIm[k];
        if constexpr (FirstPart) {
            a0r[k] = xr * h0r[k] - xi * h0i[k];
            a0i[k] = xr * h0i[k] + xi * h0r[k];
            a1r[k] = xr * h1r[k] - xi * h1i[k];
            a1i[k] = xr * h1i[k] + xi * h1r[k];
            a2r[k] = xr * h2r[k] - xi * h2i[k];
            a2i[k] = xr * h2i[k] + xi * h2r[k];
            a3r[k] = xr * h3r[k] - xi * h3i[k];
            a3i[k] = xr * h3i[k] + xi * h3r[k];
        } else {
            a0r[k] += xr * h0r[k] - xi * h0i[k];
            a0i[k] += xr * h0i[k] + xi * h0r[k];
            a1r[k] += xr * h1r[k] - xi * h1i[k];
            a1i[k] += xr * h1i[k] + xi * h1r[k];
            a2r[k] += xr * h2r[k] - xi * h2i[k];
            a2i[k] += xr * h2i[k] + xi * h2r[k];
            a3r[k] += xr * h3r[k] - xi * h3i[k];
            a3i[k] += xr * h3i[k] + xi * h3r[k];
        }
    }
}

template <bool FirstPart>
inline void applyPartitionedPhase1Neon(
    const double* xRe,
    const double* xIm,
    const double* hRe,
    const double* hIm,
    double* aRe,
    double* aIm,
    int tileLen) {
    int k = 0;
    for (; k + 2 <= tileLen; k += 2) {
        const float64x2_t xr = vld1q_f64(xRe + k);
        const float64x2_t xi = vld1q_f64(xIm + k);
        const float64x2_t kr = vld1q_f64(hRe + k);
        const float64x2_t ki = vld1q_f64(hIm + k);
        if constexpr (FirstPart) {
            vst1q_f64(aRe + k, vfmsq_f64(vmulq_f64(xr, kr), xi, ki));
            vst1q_f64(aIm + k, vfmaq_f64(vmulq_f64(xr, ki), xi, kr));
        } else {
            vst1q_f64(aRe + k, vfmsq_f64(vfmaq_f64(vld1q_f64(aRe + k), xr, kr), xi, ki));
            vst1q_f64(aIm + k, vfmaq_f64(vfmaq_f64(vld1q_f64(aIm + k), xr, ki), xi, kr));
        }
    }
    if (k < tileLen) {
        const double xr = xRe[k];
        const double xi = xIm[k];
        if constexpr (FirstPart) {
            aRe[k] = xr * hRe[k] - xi * hIm[k];
            aIm[k] = xr * hIm[k] + xi * hRe[k];
        } else {
            aRe[k] += xr * hRe[k] - xi * hIm[k];
            aIm[k] += xr * hIm[k] + xi * hRe[k];
        }
    }
}

} // namespace

void InterpolatorDSP::process(const double* inAudio, double* outAudio) {
    if (mPartitioned) {
        processPartitioned(inAudio, outAudio);
    } else {
        processUnpartitioned(inAudio, outAudio);
    }
}

void InterpolatorDSP::processDual(const double* inAudio, double* outA, double* outB) {
    if (mPartitioned) {
        fftInputPartitioned(inAudio);
        if (mKernelBank && outA != nullptr) {
            applyPartitioned(*mKernelBank, mOlaTail.data(), outA);
        } else if (outA != nullptr) {
            std::fill_n(outA, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
        }
        if (outB != nullptr) {
            if (mKernelBankB) {
                applyPartitioned(*mKernelBankB, mOlaTailB.data(), outB);
            } else {
                std::fill_n(outB, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
            }
        }
    } else {
        processUnpartitionedDual(inAudio, outA, outB);
    }
}

void InterpolatorDSP::applyUnpartitioned(const KernelBank& bank, double* outAudio) {
    const int half = mFFTSize / 2;
    const int overlap = mOverlap;
    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    DSPDoubleSplitComplex work{mWorkRe.data(), mWorkIm.data()};
    const double* kRe = bank.re.data();
    const double* kIm = bank.im.data();
    double* phaseBase = mL == 1 ? outAudio : mPhaseOut.data();
    for (int p = 0; p < mL; ++p) {
        DSPDoubleSplitComplex kernel{
            const_cast<double*>(kRe) + static_cast<size_t>(p * half),
            const_cast<double*>(kIm) + static_cast<size_t>(p * half)};
        packedSpectrumMul(&inputFFT, &kernel, &work, static_cast<vDSP_Length>(half));

        fft(work, FFT_INVERSE);
        vDSP_ztocD(&work, 1, reinterpret_cast<DSPDoubleComplex*>(mTime.data()), 2, static_cast<vDSP_Length>(half));
        double* dest = (mL == 1) ? outAudio : (phaseBase + static_cast<size_t>(p) * static_cast<size_t>(mInputBlock));
        vDSP_vsmulD(mTime.data() + overlap, 1, &mScaleFactor, dest, 1, static_cast<vDSP_Length>(mInputBlock));
    }
    if (mL > 1) {
        interleavePhasesNeon(phaseBase, mInputBlock, mL, outAudio);
    }
}

void InterpolatorDSP::processUnpartitioned(const double* inAudio, double* outAudio) {
    const int half = mFFTSize / 2;
    overlapSaveStage(mTime.data(), mHistory.data(), inAudio, mOverlap, mInputBlock, mFFTSize);
    if (!mKernelBank) {
        if (outAudio != nullptr) {
            std::fill_n(outAudio, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
        }
        return;
    }
    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &inputFFT, 1, static_cast<vDSP_Length>(half));
    fft(inputFFT, FFT_FORWARD);
    applyUnpartitioned(*mKernelBank, outAudio);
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
    fft(x, FFT_FORWARD);
}

void InterpolatorDSP::applyPartitioned(
    const KernelBank& bank,
    double* olaTail,
    double* outAudio) {
    const int half = mFFTSize / 2;
    const int B = mInputBlock;
    const int P = mParts;
    const int T = bank.tileSize > 0 ? bank.tileSize : half;

    const size_t specStride = static_cast<size_t>(half);
    const double* kernelRe = bank.re.data();
    const double* kernelIm = bank.im.data();
    double* accDC = mAccDC.data();
    double* accNyq = mAccNyq.data();

    for (int k0 = 0; k0 < half; k0 += T) {
        const int tileLen = std::min(T, half - k0);
        const size_t tileBase = static_cast<size_t>(k0) * static_cast<size_t>(P) * static_cast<size_t>(mL);
        for (int p = 0; p < P; ++p) {
            int src = mFdlHead - p;
            if (src < 0) {
                src += P;
            }
            const double* xRe = mFdlRe.data() + static_cast<size_t>(src) * specStride + k0;
            const double* xIm = mFdlIm.data() + static_cast<size_t>(src) * specStride + k0;
            const double xDC = xRe[0];
            const double xNyq = xIm[0];
            const size_t partBase =
                tileBase + static_cast<size_t>(p) * static_cast<size_t>(mL) * static_cast<size_t>(tileLen);
            int phase = 0;
            if (p == 0) {
                for (; phase + 4 <= mL; phase += 4) {
                    const size_t spec = partBase + static_cast<size_t>(phase) * static_cast<size_t>(tileLen);
                    const double* kRe = kernelRe + spec;
                    const double* kIm = kernelIm + spec;
                    applyPartitionedPhase4Neon<true>(
                        xRe, xIm, kRe, kIm,
                        mAccRe.data() + static_cast<size_t>(phase) * specStride + k0,
                        mAccIm.data() + static_cast<size_t>(phase) * specStride + k0,
                        specStride, tileLen);
                    if (k0 == 0) {
                        for (int j = 0; j < 4; ++j) {
                            const size_t jOff = static_cast<size_t>(j) * static_cast<size_t>(tileLen);
                            accDC[phase + j] = xDC * kRe[jOff];
                            accNyq[phase + j] = xNyq * kIm[jOff];
                        }
                    }
                }
                for (; phase < mL; ++phase) {
                    const size_t spec = partBase + static_cast<size_t>(phase) * static_cast<size_t>(tileLen);
                    const double* kRe = kernelRe + spec;
                    const double* kIm = kernelIm + spec;
                    applyPartitionedPhase1Neon<true>(
                        xRe, xIm, kRe, kIm,
                        mAccRe.data() + static_cast<size_t>(phase) * specStride + k0,
                        mAccIm.data() + static_cast<size_t>(phase) * specStride + k0,
                        tileLen);
                    if (k0 == 0) {
                        accDC[phase] = xDC * kRe[0];
                        accNyq[phase] = xNyq * kIm[0];
                    }
                }
            } else {
                for (; phase + 4 <= mL; phase += 4) {
                    const size_t spec = partBase + static_cast<size_t>(phase) * static_cast<size_t>(tileLen);
                    const double* kRe = kernelRe + spec;
                    const double* kIm = kernelIm + spec;
                    applyPartitionedPhase4Neon<false>(
                        xRe, xIm, kRe, kIm,
                        mAccRe.data() + static_cast<size_t>(phase) * specStride + k0,
                        mAccIm.data() + static_cast<size_t>(phase) * specStride + k0,
                        specStride, tileLen);
                    if (k0 == 0) {
                        for (int j = 0; j < 4; ++j) {
                            const size_t jOff = static_cast<size_t>(j) * static_cast<size_t>(tileLen);
                            accDC[phase + j] += xDC * kRe[jOff];
                            accNyq[phase + j] += xNyq * kIm[jOff];
                        }
                    }
                }
                for (; phase < mL; ++phase) {
                    const size_t spec = partBase + static_cast<size_t>(phase) * static_cast<size_t>(tileLen);
                    const double* kRe = kernelRe + spec;
                    const double* kIm = kernelIm + spec;
                    applyPartitionedPhase1Neon<false>(
                        xRe, xIm, kRe, kIm,
                        mAccRe.data() + static_cast<size_t>(phase) * specStride + k0,
                        mAccIm.data() + static_cast<size_t>(phase) * specStride + k0,
                        tileLen);
                    if (k0 == 0) {
                        accDC[phase] += xDC * kRe[0];
                        accNyq[phase] += xNyq * kIm[0];
                    }
                }
            }
        }
    }

    double* phaseBase = mL == 1 ? outAudio : mPhaseOut.data();
    for (int phase = 0; phase < mL; ++phase) {
        DSPDoubleSplitComplex acc{
            mAccRe.data() + static_cast<size_t>(phase) * specStride,
            mAccIm.data() + static_cast<size_t>(phase) * specStride};
        acc.realp[0] = accDC[phase];
        acc.imagp[0] = accNyq[phase];

        fft(acc, FFT_INVERSE);
        double* tail = olaTail + static_cast<size_t>(phase) * static_cast<size_t>(B);
        double* phaseRow = phaseBase + static_cast<size_t>(phase) * static_cast<size_t>(B);
        unpackScaleOLAPhaseNeon(acc, mScaleFactor, tail, phaseRow, B);
    }
    if (mL > 1) {
        interleavePhasesNeon(phaseBase, B, mL, outAudio);
    }
}

void InterpolatorDSP::processPartitioned(const double* inAudio, double* outAudio) {
    fftInputPartitioned(inAudio);
    if (mKernelBank) {
        applyPartitioned(*mKernelBank, mOlaTail.data(), outAudio);
    } else if (outAudio != nullptr) {
        std::fill_n(outAudio, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
    }
}

void InterpolatorDSP::processUnpartitionedDual(const double* inAudio, double* outA, double* outB) {
    const int half = mFFTSize / 2;
    const size_t outSamples = static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL);
    overlapSaveStage(mTime.data(), mHistory.data(), inAudio, mOverlap, mInputBlock, mFFTSize);
    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &inputFFT, 1, static_cast<vDSP_Length>(half));
    fft(inputFFT, FFT_FORWARD);
    if (mKernelBank && outA != nullptr) {
        applyUnpartitioned(*mKernelBank, outA);
    } else if (outA != nullptr) {
        std::fill_n(outA, outSamples, 0.0);
    }
    if (outB != nullptr) {
        if (mKernelBankB) {
            applyUnpartitioned(*mKernelBankB, outB);
        } else {
            std::fill_n(outB, outSamples, 0.0);
        }
    }
}
