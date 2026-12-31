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

    mFFTSetup = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
    if (!mFFTSetup) {
        throw std::runtime_error("Failed to create interpolator FFT setup.");
    }

    if (!mPartitioned) {
        mInputRe.assign(static_cast<size_t>(half), 0.0);
        mInputIm.assign(static_cast<size_t>(half), 0.0);
        mHistory.assign(static_cast<size_t>(std::max(mOverlap, 0)), 0.0);
    }
    mTime.assign(static_cast<size_t>(mFFTSize), 0.0);
    mPhaseScratch.assign(static_cast<size_t>(mPhaseLen), 0.0);
    initWorkspace(mWsA, mFFTSetup);
    if (mPartitioned) {
        mFdlRe.assign(static_cast<size_t>(mParts) * static_cast<size_t>(half), 0.0);
        mFdlIm.assign(static_cast<size_t>(mParts) * static_cast<size_t>(half), 0.0);
        mOlaTail.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    mScaleFactor = 1.0 / (2.0 * static_cast<double>(mFFTSize));
    quantap_fir_ensure();
}

InterpolatorDSP::~InterpolatorDSP() {
    if (mFFTSetupB) {
        vDSP_destroy_fftsetupD(mFFTSetupB);
    }
    if (mFFTSetup) {
        vDSP_destroy_fftsetupD(mFFTSetup);
    }
}

void InterpolatorDSP::initWorkspace(ApplyWorkspace& ws, FFTSetupD setup) {
    const int half = mFFTSize / 2;
    ws.workRe.assign(static_cast<size_t>(half), 0.0);
    ws.workIm.assign(static_cast<size_t>(half), 0.0);
    ws.tempRe.assign(static_cast<size_t>(half), 0.0);
    ws.tempIm.assign(static_cast<size_t>(half), 0.0);
    ws.fftTemp.realp = ws.tempRe.data();
    ws.fftTemp.imagp = ws.tempIm.data();
    ws.fftSetup = setup;
    if (mPartitioned) {
        ws.accRe.assign(static_cast<size_t>(mL) * static_cast<size_t>(half), 0.0);
        ws.accIm.assign(static_cast<size_t>(mL) * static_cast<size_t>(half), 0.0);
        ws.accDC.assign(static_cast<size_t>(mL), 0.0);
        ws.accNyq.assign(static_cast<size_t>(mL), 0.0);
        ws.xStrip.assign(static_cast<size_t>(kStripPairs) * static_cast<size_t>(mParts) * 4u, 0.0);
        ws.phaseOut.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    } else if (mL > 1) {
        ws.phaseOut.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    ws.ready = true;
}

void InterpolatorDSP::ensureSecondaryWorkspace() {
    if (mPartitioned && mOlaTailB.empty()) {
        mOlaTailB.assign(static_cast<size_t>(mL) * static_cast<size_t>(mInputBlock), 0.0);
    }
    if (!mWsB.ready) {
        if (!mFFTSetupB) {
            mFFTSetupB = vDSP_create_fftsetupD(mLog2n, kFFTRadix2);
        }
        initWorkspace(mWsB, mFFTSetupB ? mFFTSetupB : mFFTSetup);
    }
}

void InterpolatorDSP::fftWith(ApplyWorkspace& ws, DSPDoubleSplitComplex c, FFTDirection dir) const {
    vDSP_fft_zriptD(ws.fftSetup, &c, 1, &ws.fftTemp, mLog2n, dir);
}

void InterpolatorDSP::fftKernel(DSPDoubleSplitComplex kernel, const double* phaseTaps, int phaseCount) {
    const int half = mFFTSize / 2;
    std::fill(mTime.begin(), mTime.end(), 0.0);
    const int n = std::min(phaseCount, mFFTSize);
    for (int i = 0; i < n; ++i) {
        mTime[static_cast<size_t>(i)] = phaseTaps[i];
    }
    vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(mTime.data()), 2, &kernel, 1, static_cast<vDSP_Length>(half));
    fftWith(mWsA, kernel, FFT_FORWARD);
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
           mFFTSize == other.mFFTSize && mParts == other.mParts && mPartitioned == other.mPartitioned;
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
    ensureSecondaryWorkspace();
    if (mPartitioned) std::fill(mOlaTailB.begin(), mOlaTailB.end(), 0.0);
    mKernelBankB = src.mKernelBankB;
    return true;
}

bool InterpolatorDSP::loadSecondKernel(const double* taps, int count) {
    if (taps == nullptr || count != mHighRateTaps) {
        return false;
    }
    ensureSecondaryWorkspace();
    if (mPartitioned) std::fill(mOlaTailB.begin(), mOlaTailB.end(), 0.0);
    mKernelBankB = buildKernelBank(taps, count);
    return true;
}

std::shared_ptr<InterpolatorDSP::KernelBank> InterpolatorDSP::buildKernelBank(const double* taps, int count) {
    const int half = mFFTSize / 2;
    auto bank = std::make_shared<KernelBank>();

    if (mPartitioned) {
        const int B = mInputBlock;
        const int P = mParts;
        const int groups4 = mL / 4;
        const int rem = mL % 4;
        const bool hasGroup2 = rem >= 2;
        const int nStrips = half / kStripBins;
        const size_t stripDoubles = static_cast<size_t>(mL) * static_cast<size_t>(P) * static_cast<size_t>(kStripBins) * 2u;
        const size_t group4Base = 0;
        const size_t group2Base = static_cast<size_t>(groups4) * static_cast<size_t>(kStripPairs) * static_cast<size_t>(P) * 16u;
        const size_t group1Base = group2Base + (hasGroup2 ? static_cast<size_t>(kStripPairs) * static_cast<size_t>(P) * 8u : 0u);

        bank->packed.assign(static_cast<size_t>(nStrips) * stripDoubles, 0.0);
        bank->dcNyq.assign(static_cast<size_t>(mL) * static_cast<size_t>(P) * 2u, 0.0);
        double* packed = bank->packed.data();
        double* dcNyq = bank->dcNyq.data();
        DSPDoubleSplitComplex specScratch{mWsA.workRe.data(), mWsA.workIm.data()};

        for (int phase = 0; phase < mL; ++phase) {
            std::fill(mPhaseScratch.begin(), mPhaseScratch.end(), 0.0);
            for (int k = 0;; ++k) {
                const int src = k * mL + phase;
                if (src >= count || k >= mPhaseLen) {
                    break;
                }
                mPhaseScratch[static_cast<size_t>(k)] = taps[src];
            }
            size_t phaseGroupOffset = 0;
            size_t pairStride = 0;
            size_t pStride = 0;
            size_t laneOffset = 0;
            if (phase < groups4 * 4) {
                const int g = phase / 4;
                const int lane = phase & 3;
                phaseGroupOffset = group4Base + static_cast<size_t>(g) * static_cast<size_t>(kStripPairs) * static_cast<size_t>(P) * 16u;
                pairStride = static_cast<size_t>(P) * 16u;
                pStride = 16u;
                laneOffset = static_cast<size_t>(lane) * 4u;
            } else if (hasGroup2 && phase < groups4 * 4 + 2) {
                const int lane = phase - groups4 * 4;
                phaseGroupOffset = group2Base;
                pairStride = static_cast<size_t>(P) * 8u;
                pStride = 8u;
                laneOffset = static_cast<size_t>(lane) * 4u;
            } else {
                phaseGroupOffset = group1Base;
                pairStride = static_cast<size_t>(P) * 4u;
                pStride = 4u;
                laneOffset = 0u;
            }

            for (int p = 0; p < P; ++p) {
                const int start = p * B;
                const int remain = mPhaseLen - start;
                const int filled = remain > 0 ? std::min(B, remain) : 0;
                fftKernel(specScratch, mPhaseScratch.data() + start, filled);
                const size_t dcIdx = (static_cast<size_t>(phase) * static_cast<size_t>(P) + static_cast<size_t>(p)) * 2u;
                dcNyq[dcIdx] = specScratch.realp[0];
                dcNyq[dcIdx + 1] = specScratch.imagp[0];
                const size_t pOff = phaseGroupOffset + static_cast<size_t>(p) * pStride + laneOffset;
                for (int s = 0; s < nStrips; ++s) {
                    const size_t sOff = static_cast<size_t>(s) * stripDoubles + pOff;
                    const int k0 = s * kStripBins;
                    for (int pair = 0; pair < kStripPairs; ++pair) {
                        const int k = k0 + pair * 2;
                        double* dst = packed + sOff + static_cast<size_t>(pair) * pairStride;
                        dst[0] = specScratch.realp[k];
                        dst[1] = specScratch.realp[k + 1];
                        dst[2] = specScratch.imagp[k];
                        dst[3] = specScratch.imagp[k + 1];
                    }
                }
            }
        }
        return bank;
    }

    const size_t kernelSpectra = static_cast<size_t>(mL);
    bank->re.assign(kernelSpectra * static_cast<size_t>(half), 0.0);
    bank->im.assign(kernelSpectra * static_cast<size_t>(half), 0.0);
    double* kernelRe = bank->re.data();
    double* kernelIm = bank->im.data();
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
    auto clearWs = [](ApplyWorkspace& ws) {
        std::fill(ws.workRe.begin(), ws.workRe.end(), 0.0);
        std::fill(ws.workIm.begin(), ws.workIm.end(), 0.0);
        std::fill(ws.accRe.begin(), ws.accRe.end(), 0.0);
        std::fill(ws.accIm.begin(), ws.accIm.end(), 0.0);
    };
    clearWs(mWsA);
    if (mWsB.ready) clearWs(mWsB);
    if (mPartitioned) {
        std::fill(mFdlRe.begin(), mFdlRe.end(), 0.0);
        std::fill(mFdlIm.begin(), mFdlIm.end(), 0.0);
        std::fill(mOlaTail.begin(), mOlaTail.end(), 0.0);
        std::fill(mOlaTailB.begin(), mOlaTailB.end(), 0.0);
        mFdlHead = mParts > 0 ? mParts - 1 : 0;
    }
}
