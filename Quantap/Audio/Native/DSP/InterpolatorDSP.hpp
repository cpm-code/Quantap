#pragma once

#include <Accelerate/Accelerate.h>
#include <arm_neon.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

inline void unpackScaleOLAPhaseNeon(
    const DSPDoubleSplitComplex& acc,
    double scale,
    double* tail,
    double* phaseOut,
    int B) {
    const float64x2_t vScale = vdupq_n_f64(scale);
    const int halfB = B / 2;
    int k = 0;
    for (; k + 2 <= halfB; k += 2) {
        const float64x2_t re = vld1q_f64(acc.realp + k);
        const float64x2_t im = vld1q_f64(acc.imagp + k);
        const float64x2_t s0 = vmulq_f64(vzip1q_f64(re, im), vScale);
        const float64x2_t s1 = vmulq_f64(vzip2q_f64(re, im), vScale);
        const int ti = 2 * k;
        vst1q_f64(phaseOut + ti, vaddq_f64(s0, vld1q_f64(tail + ti)));
        vst1q_f64(phaseOut + ti + 2, vaddq_f64(s1, vld1q_f64(tail + ti + 2)));
    }
    for (; k < halfB; ++k) {
        const int ti = 2 * k;
        phaseOut[ti] = (acc.realp[k] * scale) + tail[ti];
        phaseOut[ti + 1] = (acc.imagp[k] * scale) + tail[ti + 1];
    }
    for (; k + 2 <= B; k += 2) {
        const float64x2_t re = vld1q_f64(acc.realp + k);
        const float64x2_t im = vld1q_f64(acc.imagp + k);
        const int tk = 2 * k - B;
        vst1q_f64(tail + tk, vmulq_f64(vzip1q_f64(re, im), vScale));
        vst1q_f64(tail + tk + 2, vmulq_f64(vzip2q_f64(re, im), vScale));
    }
    for (; k < B; ++k) {
        const int tk = 2 * k - B;
        tail[tk] = acc.realp[k] * scale;
        tail[tk + 1] = acc.imagp[k] * scale;
    }
}

inline void interleavePhasesNeon(
    const double* phaseOut,
    int B,
    int L,
    double* outAudio) {
    if (L <= 1) {
        std::memcpy(outAudio, phaseOut, static_cast<size_t>(B) * sizeof(double));
        return;
    }
    if (L == 2) {
        const double* p0 = phaseOut;
        const double* p1 = phaseOut + B;
        int i = 0;
        for (; i + 2 <= B; i += 2) {
            const float64x2x2_t v{{vld1q_f64(p0 + i), vld1q_f64(p1 + i)}};
            vst2q_f64(outAudio + i * 2, v);
        }
        for (; i < B; ++i) {
            outAudio[i * 2] = p0[i];
            outAudio[i * 2 + 1] = p1[i];
        }
        return;
    }
    if (L == 4) {
        const double* p0 = phaseOut;
        const double* p1 = phaseOut + B;
        const double* p2 = phaseOut + 2 * B;
        const double* p3 = phaseOut + 3 * B;
        int i = 0;
        for (; i + 2 <= B; i += 2) {
            const float64x2x4_t v{
                {vld1q_f64(p0 + i), vld1q_f64(p1 + i), vld1q_f64(p2 + i), vld1q_f64(p3 + i)}};
            vst4q_f64(outAudio + i * 4, v);
        }
        for (; i < B; ++i) {
            outAudio[i * 4] = p0[i];
            outAudio[i * 4 + 1] = p1[i];
            outAudio[i * 4 + 2] = p2[i];
            outAudio[i * 4 + 3] = p3[i];
        }
        return;
    }
    if ((L & 1) == 0) {
        constexpr int kTile = 32;
        for (int base = 0; base < B; base += kTile) {
            const int end = std::min(base + kTile, B);
            int i = base;
            for (; i + 2 <= end; i += 2) {
                double* dst0 = outAudio + static_cast<size_t>(i) * static_cast<size_t>(L);
                double* dst1 = dst0 + L;
                for (int p = 0; p < L; p += 2) {
                    const float64x2_t r0 =
                        vld1q_f64(phaseOut + static_cast<size_t>(p) * static_cast<size_t>(B) + i);
                    const float64x2_t r1 =
                        vld1q_f64(phaseOut + static_cast<size_t>(p + 1) * static_cast<size_t>(B) + i);
                    vst1q_f64(dst0 + p, vzip1q_f64(r0, r1));
                    vst1q_f64(dst1 + p, vzip2q_f64(r0, r1));
                }
            }
            for (; i < end; ++i) {
                double* dst = outAudio + static_cast<size_t>(i) * static_cast<size_t>(L);
                for (int p = 0; p < L; ++p) {
                    dst[p] = phaseOut[static_cast<size_t>(p) * static_cast<size_t>(B) + i];
                }
            }
        }
        return;
    }
    for (int p = 0; p < L; ++p) {
        vDSP_mmovD(
            phaseOut + static_cast<size_t>(p) * static_cast<size_t>(B),
            outAudio + p,
            1,
            static_cast<vDSP_Length>(B),
            1,
            static_cast<vDSP_Length>(L));
    }
}

inline void overlapSaveStage(
    double* time,
    double* history,
    const double* inAudio,
    int overlap,
    int block,
    int fftSize) {
    const size_t dbl = sizeof(double);
    if (overlap > 0) {
        std::memcpy(time, history, static_cast<size_t>(overlap) * dbl);
    }
    std::memcpy(time + overlap, inAudio, static_cast<size_t>(block) * dbl);
    if (overlap > 0) {
        if (block >= overlap) {
            std::memcpy(history, inAudio + (block - overlap), static_cast<size_t>(overlap) * dbl);
        } else {
            const int shift = overlap - block;
            if (shift > 0) {
                std::memmove(history, history + block, static_cast<size_t>(shift) * dbl);
            }
            std::memcpy(history + shift, inAudio, static_cast<size_t>(block) * dbl);
        }
    }
    const int used = overlap + block;
    if (used < fftSize) {
        std::memset(time + used, 0, static_cast<size_t>(fftSize - used) * dbl);
    }
}

inline void packedSpectrumMul(
    const DSPDoubleSplitComplex* input,
    const DSPDoubleSplitComplex* kernel,
    DSPDoubleSplitComplex* work,
    vDSP_Length halfLen) {
    const double audioDC = input->realp[0];
    const double audioNyq = input->imagp[0];
    const double kernelDC = kernel->realp[0];
    const double kernelNyq = kernel->imagp[0];
    vDSP_zvmulD(input, 1, kernel, 1, work, 1, halfLen, 1);
    work->realp[0] = audioDC * kernelDC;
    work->imagp[0] = audioNyq * kernelNyq;
}

struct InterpolatorKernelBank {
    std::vector<double> re;
    std::vector<double> im;
    /// Partitioned only: cache-line-aligned strip layout `[strip][phaseGroup][pair][p]` + DC/Nyquist table.
    std::vector<double> packed;
    std::vector<double> dcNyq;
};

struct InterpolatorApplyWorkspace {
    std::vector<double> workRe;
    std::vector<double> workIm;
    std::vector<double> accRe;
    std::vector<double> accIm;
    std::vector<double> accDC;
    std::vector<double> accNyq;
    std::vector<double> xStrip;
    std::vector<double> phaseOut;
    std::vector<double> tempRe;
    std::vector<double> tempIm;
    DSPDoubleSplitComplex fftTemp{};
    FFTSetupD fftSetup = nullptr;
    bool ready = false;
};

/// Polyphase L-x float64 Accelerate interpolator: partitioned OLA for long filters, single-FFT OLS for short/golden.
/// Not thread-safe per instance (L/R use separate objects).
class InterpolatorDSP {
  public:
    InterpolatorDSP(int highRateTaps, int inputBlockSize, int multiplier);
    ~InterpolatorDSP();

    InterpolatorDSP(const InterpolatorDSP&) = delete;
    InterpolatorDSP& operator=(const InterpolatorDSP&) = delete;

    bool loadKernel(const double* taps, int count);
    /// Second kernel sharing the input FDL (hybrid-transient spectral mix).
    bool loadSecondKernel(const double* taps, int count);
    /// Copy an already-transformed kernel. Same spectra as a second FFT of the same taps.
    bool adoptPrimaryKernel(const InterpolatorDSP& src);
    bool adoptSecondKernel(const InterpolatorDSP& src);
    void process(const double* inAudio, double* outAudio);
    /// One TAP-rate FFT, two polyphase kernels. `outB` may be null to skip.
    void processDual(const double* inAudio, double* outA, double* outB);
    /// Split entry points for 4-lane parallel dual-kernel fanout (`quantap_fir_dual`).
    void prepareInput(const double* inAudio);
    void applyPrimary(double* outAudio);
    void applySecondary(double* outAudio);
    /// Clear FDL / OLS history / OLA tails. Kernels stay loaded.
    void resetRuntime();

    int inputBlockSize() const { return mInputBlock; }
    int multiplier() const { return mL; }

  private:
    static constexpr int kStripBins = 16;
    static constexpr int kStripPairs = kStripBins / 2;
    using KernelBank = InterpolatorKernelBank;
    using ApplyWorkspace = InterpolatorApplyWorkspace;

    void initWorkspace(ApplyWorkspace& ws, FFTSetupD setup);
    void ensureSecondaryWorkspace();
    void fftKernel(DSPDoubleSplitComplex kernel, const double* phaseTaps, int phaseCount);
    void fftWith(ApplyWorkspace& ws, DSPDoubleSplitComplex c, FFTDirection dir) const;
    std::shared_ptr<KernelBank> buildKernelBank(const double* taps, int count);
    void clearPartitionState();
    bool kernelGeometryMatches(const InterpolatorDSP& other) const;
    void applyUnpartitioned(const KernelBank& bank, ApplyWorkspace& ws, double* outAudio) const;
    void fftInputUnpartitioned(const double* inAudio);
    void fftInputPartitioned(const double* inAudio);
    void applyPartitioned(const KernelBank& bank, ApplyWorkspace& ws, double* olaTail, double* outAudio) const;

    int mHighRateTaps;
    int mL;
    int mPhaseLen;
    int mInputBlock;
    int mFFTSize;
    int mOverlap;
    int mParts;
    int mFdlHead;
    bool mPartitioned;
    vDSP_Length mLog2n;
    double mScaleFactor;
    FFTSetupD mFFTSetup;
    FFTSetupD mFFTSetupB = nullptr;

    std::shared_ptr<const KernelBank> mKernelBank;
    std::shared_ptr<const KernelBank> mKernelBankB;
    std::vector<double> mInputRe;
    std::vector<double> mInputIm;
    std::vector<double> mFdlRe;
    std::vector<double> mFdlIm;
    std::vector<double> mOlaTail;
    std::vector<double> mOlaTailB;
    std::vector<double> mHistory;
    std::vector<double> mTime;
    std::vector<double> mPhaseScratch;
    ApplyWorkspace mWsA;
    ApplyWorkspace mWsB;
};

extern "C" InterpolatorDSP* quantap_interpolator_backing(void* wrapper);
extern "C" void quantap_interpolator_reset_dsp(InterpolatorDSP* dsp);
extern "C" void quantap_fir_stereo(
    InterpolatorDSP* left,
    InterpolatorDSP* right,
    const double* inL,
    const double* inR,
    double* outL,
    double* outR);
extern "C" void quantap_fir_quad(
    InterpolatorDSP* a,
    InterpolatorDSP* b,
    InterpolatorDSP* c,
    InterpolatorDSP* d,
    const double* inA,
    const double* inB,
    const double* inC,
    const double* inD,
    double* outA,
    double* outB,
    double* outC,
    double* outD);
extern "C" void quantap_fir_dual(
    InterpolatorDSP* left,
    InterpolatorDSP* right,
    const double* inL,
    const double* inR,
    double* outLinL,
    double* outMinL,
    double* outLinR,
    double* outMinR);
