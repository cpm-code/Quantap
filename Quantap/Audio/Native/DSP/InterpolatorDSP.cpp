#include "InterpolatorDSP.hpp"
#include "InterpolatorDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

InterpolatorDSP::InterpolatorDSP(int highRateTaps, int inputBlockSize, int multiplier)
    : mHighRateTaps(std::max(highRateTaps, 1)), mL(std::max(1, multiplier)), mPhaseLen(std::max(1, (std::max(highRateTaps, 1) + mL - 1) / mL)), mInputBlock(std::max(1, inputBlockSize)), mFFTSetup(nullptr) {
    // Partition when the single OLS FFT would be larger than 2B. Live 4096-frame
    // 1M-tap is ~262k; partitioned is 8k. Tiny golden blocks stay on OLS.
    mPartitioned = isPow2AtLeast(mInputBlock, 64) && mPhaseLen > mInputBlock;
    if (mPartitioned) {
        mFFTSize = mInputBlock * 2;
        mOverlap = mInputBlock;
        mParts = (mPhaseLen + mInputBlock - 1) / mInputBlock;
        mFdlHead = mParts - 1;
    } else {
        mOverlap = mPhaseLen - 1;
        mFFTSize = nextPow2AtLeast(mPhaseLen + mInputBlock - 1);
        mParts = 0;
        mFdlHead = 0;
    }
    mLog2n = log2Pow2(mFFTSize);
    const int half = mFFTSize / 2;
    mTileSize = mPartitioned ? std::min(half, std::max(64, 4096 / mL)) : half;

    mFFTSetup = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
    if (!mFFTSetup) {
        throw std::runtime_error("Failed to create interpolator FFT setup.");
    }

    if (!mPartitioned) {
        mInputRe.assign(static_cast<size_t>(half), 0.0);
        mInputIm.assign(static_cast<size_t>(half), 0.0);
        mHistory.assign(static_cast<size_t>(std::max(mOverlap, 0)), 0.0);
    }
    mWorkRe.assign(static_cast<size_t>(half), 0.0);
    mWorkIm.assign(static_cast<size_t>(half), 0.0);
    mTime.assign(static_cast<size_t>(mFFTSize), 0.0);
    mPhaseScratch.assign(static_cast<size_t>(mPhaseLen), 0.0);
    mTempRe.assign(static_cast<size_t>(half), 0.0);
    mTempIm.assign(static_cast<size_t>(half), 0.0);
    mFFTTemp.realp = mTempRe.data();
    mFFTTemp.imagp = mTempIm.data();
    if (mPartitioned) {
        // One accumulator spectrum per phase: the FDL is walked once per block
        // and every phase collects its own sum (L × 64 KB at B = 4096).
        mAccRe.assign(static_cast<size_t>(mL) * static_cast<size_t>(half), 0.0);
        mAccIm.assign(static_cast<size_t>(mL) * static_cast<size_t>(half), 0.0);
        mAccDC.assign(static_cast<size_t>(mL), 0.0);
        mAccNyq.assign(static_cast<size_t>(mL), 0.0);
        mFdlRe.assign(static_cast<size_t>(mParts) * static_cast<size_t>(half), 0.0);
        mFdlIm.assign(static_cast<size_t>(mParts) * static_cast<size_t>(half), 0.0);
        mOlaTail.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
        mPhaseOut.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    } else if (mL > 1) {
        mPhaseOut.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    mScaleFactor = 1.0 / (2.0 * static_cast<double>(mFFTSize));
    quantap_fir_ensure();
}

InterpolatorDSP::~InterpolatorDSP() {
    if (mFFTSetup) {
        vDSP_destroy_fftsetupD(mFFTSetup);
    }
}

void InterpolatorDSP::fft(DSPDoubleSplitComplex c, FFTDirection dir) {
    vDSP_fft_zriptD(mFFTSetup, &c, 1, &mFFTTemp, mLog2n, dir);
}

void InterpolatorDSP::fftKernel(DSPDoubleSplitComplex kernel, const double* phaseTaps, int phaseCount) {
    const int half = mFFTSize / 2;
    std::fill(mTime.begin(), mTime.end(), 0.0);
    const int n = std::min(phaseCount, mFFTSize);
    for (int i = 0; i < n; ++i) {
        mTime[static_cast<size_t>(i)] = phaseTaps[i];
    }
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &kernel, 1, static_cast<vDSP_Length>(half));
    fft(kernel, FFT_FORWARD);
    const double kernelScale = 0.5;
    vDSP_vsmulD(kernel.realp, 1, &kernelScale, kernel.realp, 1, static_cast<vDSP_Length>(half));
    vDSP_vsmulD(kernel.imagp, 1, &kernelScale, kernel.imagp, 1, static_cast<vDSP_Length>(half));
    mScaleFactor = 1.0 / (2.0 * static_cast<double>(mFFTSize));
}

void InterpolatorDSP::clearPartitionState() {
    if (!mPartitioned) return;
    std::fill(mFdlRe.begin(), mFdlRe.end(), 0.0);
    std::fill(mFdlIm.begin(), mFdlIm.end(), 0.0);
    std::fill(mOlaTail.begin(), mOlaTail.end(), 0.0);
    std::fill(mOlaTailB.begin(), mOlaTailB.end(), 0.0);
    mFdlHead = mParts - 1;
}

bool InterpolatorDSP::kernelGeometryMatches(const InterpolatorDSP& other) const {
    return mHighRateTaps == other.mHighRateTaps && mL == other.mL && mPhaseLen == other.mPhaseLen &&
           mInputBlock == other.mInputBlock &&
           mFFTSize == other.mFFTSize && mParts == other.mParts && mPartitioned == other.mPartitioned &&
           mTileSize == other.mTileSize;
}

bool InterpolatorDSP::loadKernel(const double* taps, int count) {
    if (taps == nullptr || count != mHighRateTaps) {
        return false;
    }
    mKernelBank = buildKernelBank(taps, count);
    clearPartitionState();
    return true;
}

bool InterpolatorDSP::adoptPrimaryKernel(const InterpolatorDSP& src) {
    if (this == &src || !kernelGeometryMatches(src) || !src.mKernelBank) return false;
    mKernelBank = src.mKernelBank;
    clearPartitionState();
    return true;
}

bool InterpolatorDSP::adoptSecondKernel(const InterpolatorDSP& src) {
    if (this == &src || !kernelGeometryMatches(src) || !src.mKernelBankB) return false;
    if (mPartitioned && mOlaTailB.empty()) {
        mOlaTailB.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    mKernelBankB = src.mKernelBankB;
    return true;
}

bool InterpolatorDSP::loadSecondKernel(const double* taps, int count) {
    if (taps == nullptr || count != mHighRateTaps) {
        return false;
    }
    if (mPartitioned && mOlaTailB.empty()) {
        mOlaTailB.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    mKernelBankB = buildKernelBank(taps, count);
    return true;
}

std::shared_ptr<InterpolatorDSP::KernelBank> InterpolatorDSP::buildKernelBank(const double* taps, int count) {
    const int half = mFFTSize / 2;
    auto bank = std::make_shared<KernelBank>();
    bank->tileSize = mTileSize;
    const size_t kernelSpectra = mPartitioned
                                     ? static_cast<size_t>(mL) * static_cast<size_t>(mParts)
                                     : static_cast<size_t>(mL);
    bank->re.assign(kernelSpectra * static_cast<size_t>(half), 0.0);
    bank->im.assign(kernelSpectra * static_cast<size_t>(half), 0.0);
    double* kernelRe = bank->re.data();
    double* kernelIm = bank->im.data();

    if (mPartitioned) {
        const int B = mInputBlock;
        const int T = mTileSize;
        DSPDoubleSplitComplex specScratch{mWorkRe.data(), mWorkIm.data()};
        for (int phase = 0; phase < mL; ++phase) {
            std::fill(mPhaseScratch.begin(), mPhaseScratch.end(), 0.0);
            for (int k = 0;; ++k) {
                const int src = k * mL + phase;
                if (src >= count || k >= mPhaseLen) {
                    break;
                }
                mPhaseScratch[static_cast<size_t>(k)] = taps[src];
            }
            for (int p = 0; p < mParts; ++p) {
                const int start = p * B;
                const int remain = mPhaseLen - start;
                const int filled = remain > 0 ? std::min(B, remain) : 0;
                fftKernel(specScratch, mPhaseScratch.data() + start, filled);
                for (int k0 = 0; k0 < half; k0 += T) {
                    const int tileLen = std::min(T, half - k0);
                    const size_t dst =
                        static_cast<size_t>(k0) * static_cast<size_t>(mParts) * static_cast<size_t>(mL) +
                        (static_cast<size_t>(p) * static_cast<size_t>(mL) + static_cast<size_t>(phase)) *
                            static_cast<size_t>(tileLen);
                    std::memcpy(kernelRe + dst, specScratch.realp + k0, static_cast<size_t>(tileLen) * sizeof(double));
                    std::memcpy(kernelIm + dst, specScratch.imagp + k0, static_cast<size_t>(tileLen) * sizeof(double));
                }
            }
        }
        return bank;
    }
    for (int p = 0; p < mL; ++p) {
        std::fill(mPhaseScratch.begin(), mPhaseScratch.end(), 0.0);
        int filled = 0;
        for (int k = 0;; ++k) {
            const int src = k * mL + p;
            if (src >= count || k >= mPhaseLen) {
                break;
            }
            mPhaseScratch[static_cast<size_t>(k)] = taps[src];
            filled = k + 1;
        }
        DSPDoubleSplitComplex kernel{
            kernelRe + static_cast<size_t>(p * half),
            kernelIm + static_cast<size_t>(p * half)};
        fftKernel(kernel, mPhaseScratch.data(), filled);
    }
    return bank;
}

void InterpolatorDSP::resetRuntime() {
    std::fill(mHistory.begin(), mHistory.end(), 0.0);
    std::fill(mTime.begin(), mTime.end(), 0.0);
    std::fill(mInputRe.begin(), mInputRe.end(), 0.0);
    std::fill(mInputIm.begin(), mInputIm.end(), 0.0);
    std::fill(mWorkRe.begin(), mWorkRe.end(), 0.0);
    std::fill(mWorkIm.begin(), mWorkIm.end(), 0.0);
    if (mPartitioned) {
        std::fill(mFdlRe.begin(), mFdlRe.end(), 0.0);
        std::fill(mFdlIm.begin(), mFdlIm.end(), 0.0);
        std::fill(mOlaTail.begin(), mOlaTail.end(), 0.0);
        std::fill(mOlaTailB.begin(), mOlaTailB.end(), 0.0);
        std::fill(mAccRe.begin(), mAccRe.end(), 0.0);
        std::fill(mAccIm.begin(), mAccIm.end(), 0.0);
        mFdlHead = mParts > 0 ? mParts - 1 : 0;
    }
}
