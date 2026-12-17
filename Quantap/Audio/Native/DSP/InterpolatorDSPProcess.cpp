#include "InterpolatorDSP.hpp"
#include "InterpolatorDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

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
        if (mKernelBank) {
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

void InterpolatorDSP::processUnpartitioned(const double* inAudio, double* outAudio) {
    const int half = mFFTSize / 2;
    const int overlap = mOverlap;

    overlapSaveStage(mTime.data(), mHistory.data(), inAudio, overlap, mInputBlock, mFFTSize);
    if (!mKernelBank) {
        if (outAudio != nullptr) {
            std::fill_n(outAudio, static_cast<size_t>(mInputBlock) * static_cast<size_t>(mL), 0.0);
        }
        return;
    }

    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &inputFFT, 1, static_cast<vDSP_Length>(half));
    fft(inputFFT, FFT_FORWARD);

    DSPDoubleSplitComplex work{mWorkRe.data(), mWorkIm.data()};
    const double* kRe = mKernelBank->re.data();
    const double* kIm = mKernelBank->im.data();
    for (int p = 0; p < mL; ++p) {
        DSPDoubleSplitComplex kernel{
            const_cast<double*>(kRe) + static_cast<size_t>(p * half),
            const_cast<double*>(kIm) + static_cast<size_t>(p * half)};
        packedSpectrumMul(&inputFFT, &kernel, &work, static_cast<vDSP_Length>(half));

        fft(work, FFT_INVERSE);
        vDSP_ztocD(&work, 1, reinterpret_cast<DSPDoubleComplex*>(mTime.data()), 2, static_cast<vDSP_Length>(half));
        // L==1: scale straight into the output. L>1 still scatters from mTime.
        double* dest = (mL == 1) ? outAudio : (mTime.data() + overlap);
        vDSP_vsmulD(mTime.data() + overlap, 1, &mScaleFactor, dest, 1, static_cast<vDSP_Length>(mInputBlock));
        if (mL > 1) {
            vDSP_mmovD(
                dest,
                outAudio + p,
                1,
                static_cast<vDSP_Length>(mInputBlock),
                1,
                static_cast<vDSP_Length>(mL));
        }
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
        const vDSP_Length vLen = static_cast<vDSP_Length>(tileLen);
        const size_t tileBase = static_cast<size_t>(k0) * static_cast<size_t>(P) * static_cast<size_t>(mL);
        for (int p = 0; p < P; ++p) {
            int src = mFdlHead - p;
            if (src < 0) {
                src += P;
            }
            DSPDoubleSplitComplex xp{
                mFdlRe.data() + static_cast<size_t>(src) * specStride + k0,
                mFdlIm.data() + static_cast<size_t>(src) * specStride + k0};
            const double xDC = xp.realp[0];
            const double xNyq = xp.imagp[0];
            const size_t partBase =
                tileBase + static_cast<size_t>(p) * static_cast<size_t>(mL) * static_cast<size_t>(tileLen);
            for (int phase = 0; phase < mL; ++phase) {
                const size_t spec = partBase + static_cast<size_t>(phase) * static_cast<size_t>(tileLen);
                DSPDoubleSplitComplex hp{
                    const_cast<double*>(kernelRe) + spec,
                    const_cast<double*>(kernelIm) + spec};
                DSPDoubleSplitComplex acc{
                    mAccRe.data() + static_cast<size_t>(phase) * specStride + k0,
                    mAccIm.data() + static_cast<size_t>(phase) * specStride + k0};
                if (p == 0) {
                    vDSP_zvmulD(&xp, 1, &hp, 1, &acc, 1, vLen, 1);
                    if (k0 == 0) {
                        accDC[phase] = xDC * hp.realp[0];
                        accNyq[phase] = xNyq * hp.imagp[0];
                    }
                } else {
                    vDSP_zvmaD(&xp, 1, &hp, 1, &acc, 1, &acc, 1, vLen);
                    if (k0 == 0) {
                        accDC[phase] += xDC * hp.realp[0];
                        accNyq[phase] += xNyq * hp.imagp[0];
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
    processUnpartitioned(inAudio, outA);
    if (outB == nullptr || mKernelBankB == nullptr) {
        return;
    }
    const int half = mFFTSize / 2;
    const int overlap = mOverlap;
    DSPDoubleSplitComplex inputFFT{mInputRe.data(), mInputIm.data()};
    DSPDoubleSplitComplex work{mWorkRe.data(), mWorkIm.data()};
    const double* kBRe = mKernelBankB->re.data();
    const double* kBIm = mKernelBankB->im.data();
    for (int p = 0; p < mL; ++p) {
        DSPDoubleSplitComplex kernel{
            const_cast<double*>(kBRe) + static_cast<size_t>(p * half),
            const_cast<double*>(kBIm) + static_cast<size_t>(p * half)};
        packedSpectrumMul(&inputFFT, &kernel, &work, static_cast<vDSP_Length>(half));

        fft(work, FFT_INVERSE);
        vDSP_ztocD(&work, 1, reinterpret_cast<DSPDoubleComplex*>(mTime.data()), 2, static_cast<vDSP_Length>(half));
        // L==1: scale straight into the output. L>1 still scatters from mTime.
        double* dest = (mL == 1) ? outB : (mTime.data() + overlap);
        vDSP_vsmulD(mTime.data() + overlap, 1, &mScaleFactor, dest, 1, static_cast<vDSP_Length>(mInputBlock));
        if (mL > 1) {
            vDSP_mmovD(dest, outB + p, 1, static_cast<vDSP_Length>(mInputBlock), 1, static_cast<vDSP_Length>(mL));
        }
    }
}
