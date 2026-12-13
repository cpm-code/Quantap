#pragma once

#include "SpectrumFFT.h"
#include "RTHandoff.hpp"

#include <Accelerate/Accelerate.h>
#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "SpectrumFFTInternalMeter.hpp"
#include "SpectrumFFTInternalHop.hpp"
#include "SpectrumFFTInternalGrid.hpp"

struct QuantapSpectrumRing {
    static constexpr int kStampCapacity = 256;
    static constexpr int kSeqlockAttempts = 8;

    int capacity = 64;
    int maxWriteFrames = 32768;
    std::vector<uint32_t> samples;
    std::vector<float> scratch;
    alignas(kQuantapCacheLineBytes) uint32_t seq = 0;
    uint32_t writeIndex = 0;
    uint32_t filled = 0;
    uint64_t framesWritten = 0;
    uint64_t sourceCursor = 0;
    uint64_t rateBits = 0;
    uint64_t stampFrames[kStampCapacity]{};
    uint64_t stampSource[kStampCapacity]{};
    uint32_t stampIndex = 0;
    uint32_t stampCount = 0;
    alignas(kQuantapCacheLineBytes) uint32_t clearEpoch = 0;
    uint32_t seenClearEpoch = 0;
    uint32_t armedFlag = 0;

    QuantapSpectrumRing(int capFrames, int maxWrite)
        : capacity(std::max(capFrames, 64)),
          maxWriteFrames(std::max(maxWrite, 64)),
          samples(static_cast<size_t>(std::max(capFrames, 64)) * 2, 0u),
          scratch(static_cast<size_t>(std::max(maxWrite, 64)) * 2, 0.0f) {
        const double initRate = kPCMMinRate;
        std::memcpy(&rateBits, &initRate, sizeof(uint64_t));
    }
};

#include "SpectrumFFTInternalRingSeqlock.hpp"
#include "SpectrumFFTInternalRingNamesX.hpp"

using namespace quantapSpectrumRingDetail;

struct QuantapSpectrumFFTKernel {
    int fftN = 0;
    int log2n = 0;
    QuantapSpectrumFFTWindow windowKind = quantapSpectrumFFTWindowHann;
    FFTSetupD setup = nullptr;
    std::vector<double> window;
    std::vector<double> left;
    std::vector<double> right;
    std::vector<double> realWork;
    std::vector<double> fftRe;
    std::vector<double> fftIm;
    bool planarLoaded = false;
    int paintN = 0;
    double paintFs = 0;
    int paintFFT = 0;
    double paintFrac = 0;
    double paintSlope = 0;
    std::vector<int> smoothLo;
    std::vector<int> smoothHi;
    std::vector<double> slopeAdd;
    std::vector<double> powerPrefix;
    std::vector<int> finitePrefix;
    std::vector<double> dbWork;

    ~QuantapSpectrumFFTKernel() {
        if (setup) {
            vDSP_destroy_fftsetupD(setup);
        }
    }

    QuantapSpectrumFFTKernel() = default;
    QuantapSpectrumFFTKernel(const QuantapSpectrumFFTKernel&) = delete;
    QuantapSpectrumFFTKernel& operator=(const QuantapSpectrumFFTKernel&) = delete;
};

namespace quantapSpectrumMeter {

inline void smoothPower(
    const double* mag,
    int n,
    double fractionOfOctave,
    double sampleRate,
    int fftSize,
    const int* loTable,
    const int* hiTable,
    double* prefix,
    int* finitePrefix,
    double* out) {
    if (n <= 0 || mag == nullptr || out == nullptr) {
        return;
    }
    if (n <= 2 || fractionOfOctave <= 0.0 || sampleRate < kPCMMinRate) {
        if (out != mag) {
            std::memcpy(out, mag, static_cast<size_t>(n) * sizeof(double));
        }
        return;
    }
    if (out != mag) {
        out[0] = mag[0];
        out[n - 1] = mag[n - 1];
    }
    prefix[0] = 0;
    finitePrefix[0] = 0;
    for (int i = 0; i < n; ++i) {
        const double p = mag[i];
        const bool finite = std::isfinite(p);
        prefix[i + 1] = prefix[i] + (finite ? p * p : 0.0);
        finitePrefix[i + 1] = finitePrefix[i] + (finite ? 1 : 0);
    }
    if (loTable != nullptr && hiTable != nullptr) {
        int k = 1;
        for (; k + 2 <= n - 1; k += 2) {
            const int lo0 = loTable[k];
            const int hi0 = hiTable[k];
            const int lo1 = loTable[k + 1];
            const int hi1 = hiTable[k + 1];
            const int c0 = finitePrefix[hi0 + 1] - finitePrefix[lo0];
            const int c1 = finitePrefix[hi1 + 1] - finitePrefix[lo1];
            if (c0 > 0 && c1 > 0) {
                const float64x2_t sums = {
                    prefix[hi0 + 1] - prefix[lo0],
                    prefix[hi1 + 1] - prefix[lo1]};
                const float64x2_t cnts = {
                    static_cast<double>(c0),
                    static_cast<double>(c1)};
                vst1q_f64(out + k, vsqrtq_f64(vdivq_f64(sums, cnts)));
            } else {
                if (c0 > 0)
                    out[k] = std::sqrt((prefix[hi0 + 1] - prefix[lo0]) / static_cast<double>(c0));
                else
                    out[k] = mag[k];
                if (c1 > 0)
                    out[k + 1] = std::sqrt((prefix[hi1 + 1] - prefix[lo1]) / static_cast<double>(c1));
                else
                    out[k + 1] = mag[k + 1];
            }
        }
        for (; k < n - 1; ++k) {
            const int lo = loTable[k];
            const int hi = hiTable[k];
            const int count = finitePrefix[hi + 1] - finitePrefix[lo];
            if (count > 0) {
                out[k] = std::sqrt((prefix[hi + 1] - prefix[lo]) / static_cast<double>(count));
            } else {
                out[k] = mag[k];
            }
        }
        return;
    }
    const double fs = sampleRate;
    const double fftN = static_cast<double>(std::max(fftSize, 1));
    const double half = fractionOfOctave * 0.5 * std::log(2.0);
    for (int k = 1; k < n - 1; ++k) {
        const double hz = static_cast<double>(k) * fs / fftN;
        if (hz <= 0.0) {
            continue;
        }
        const double loHz = hz * std::exp(-half);
        const double hiHz = hz * std::exp(half);
        int lo = static_cast<int>(std::floor(loHz * fftN / fs));
        int hi = static_cast<int>(std::ceil(hiHz * fftN / fs));
        lo = std::max(1, lo);
        hi = std::min(n - 1, std::max(lo, hi));
        const int count = finitePrefix[hi + 1] - finitePrefix[lo];
        if (count > 0) {
            out[k] = std::sqrt((prefix[hi + 1] - prefix[lo]) / static_cast<double>(count));
        }
    }
}

} // namespace quantapSpectrumMeter
