#pragma once

#include "DSPPolicyBridge.h"
#include "UpsamplerDSP.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <type_traits>
#include <vector>

inline constexpr double kDSPPi = 3.14159265358979323846264338327950288;

inline int nextPow2AtLeast(int n) {
    int p = 8;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

inline vDSP_Length log2Pow2(int n) {
    vDSP_Length log2n = 0;
    while (n > 1) {
        n >>= 1;
        ++log2n;
    }
    return log2n;
}

inline bool isPow2AtLeast(int n, int minValue) {
    return n >= minValue && (n & (n - 1)) == 0;
}

inline double wrapToPi(double x) {
    if (!std::isfinite(x)) {
        return 0.0;
    }
    return std::remainder(x, 2.0 * kDSPPi);
}

/// Real-cepstrum min-phase spectrum of `taps` into `re`/`im` (length `n`).
inline void cepstrumLogMagnitudes(double* re, double* im, int n) {
    DSPDoubleSplitComplex split{re, im};
    const auto len = static_cast<vDSP_Length>(n);
    vDSP_zvabsD(&split, 1, re, 1, len);
    double maxMag = 1e-20;
    vDSP_maxvD(re, 1, &maxMag, len);
    maxMag = std::max(maxMag, 1e-20);
    double floorMag = maxMag * 1e-12;
    vDSP_vthrD(re, 1, &floorMag, re, 1, len);
    for (int i = 0; i < n; ++i) {
        re[static_cast<size_t>(i)] = std::log(re[static_cast<size_t>(i)]);
    }
    vDSP_vclrD(im, 1, len);
}

inline void fillMinPhaseSpectrum(
    const double* taps,
    long count,
    int n,
    int log2n,
    FFTSetupD setup,
    double* re,
    double* im) {
    const double invN = 1.0 / static_cast<double>(n);
    std::fill(re, re + n, 0.0);
    std::fill(im, im + n, 0.0);
    for (long i = 0; i < count; ++i) {
        re[static_cast<size_t>(i)] = taps[i];
    }

    DSPDoubleSplitComplex split{re, im};
    vDSP_fft_zipD(setup, &split, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);

    cepstrumLogMagnitudes(re, im, n);

    vDSP_fft_zipD(setup, &split, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
    vDSP_vsmulD(re, 1, &invN, re, 1, static_cast<vDSP_Length>(n));
    vDSP_vsmulD(im, 1, &invN, im, 1, static_cast<vDSP_Length>(n));

    const int nyquist = n / 2;
    for (int i = 1; i < nyquist; ++i) {
        re[static_cast<size_t>(i)] *= 2.0;
        im[static_cast<size_t>(i)] = 0.0;
    }
    im[0] = 0.0;
    im[static_cast<size_t>(nyquist)] = 0.0;
    for (int i = nyquist + 1; i < n; ++i) {
        re[static_cast<size_t>(i)] = 0.0;
        im[static_cast<size_t>(i)] = 0.0;
    }

    vDSP_fft_zipD(setup, &split, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);

    for (int i = 0; i < n; ++i) {
        const double mag = exp(re[static_cast<size_t>(i)]);
        const double ph = im[static_cast<size_t>(i)];
        re[static_cast<size_t>(i)] = mag * cos(ph);
        im[static_cast<size_t>(i)] = mag * sin(ph);
    }
}

inline void ifftCopyScaled(
    double* taps,
    long count,
    int n,
    int log2n,
    FFTSetupD setup,
    double* re,
    double* im) {
    const double invN = 1.0 / static_cast<double>(n);
    DSPDoubleSplitComplex split{re, im};
    vDSP_fft_zipD(setup, &split, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
    vDSP_vsmulD(re, 1, &invN, re, 1, static_cast<vDSP_Length>(n));

    double sumIn = 0.0;
    double sumOut = 0.0;
    bool finite = true;
    for (long i = 0; i < count; ++i) {
        sumIn += taps[i];
        const double y = re[static_cast<size_t>(i)];
        if (!std::isfinite(y)) {
            finite = false;
            break;
        }
        sumOut += y;
    }
    if (!finite) {
        return;
    }
    const double scale = (fabs(sumOut) > 1e-18) ? (sumIn / sumOut) : 1.0;
    for (long i = 0; i < count; ++i) {
        taps[i] = re[static_cast<size_t>(i)] * scale;
    }
}

inline bool prepareKernelFFT(
    long count,
    int* log2nOut,
    int* nOut,
    FFTSetupD* setupOut) {
    if (count < 3 || !log2nOut || !nOut || !setupOut) {
        return false;
    }
    int log2n = static_cast<int>(ceil(log2(2.0 * static_cast<double>(count))));
    if (log2n < 6) {
        log2n = 6;
    }
    FFTSetupD setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(log2n), kFFTRadix2);
    if (!setup) {
        return false;
    }
    *log2nOut = log2n;
    *nOut = 1 << log2n;
    *setupOut = setup;
    return true;
}

struct DesignSpectrum {
    int log2n = 0;
    int n = 0;
    FFTSetupD setup = nullptr;
    std::vector<double> re;
    std::vector<double> im;

    ~DesignSpectrum() {
        if (setup) {
            vDSP_destroy_fftsetupD(setup);
        }
    }

    DesignSpectrum() = default;
    DesignSpectrum(const DesignSpectrum&) = delete;
    DesignSpectrum& operator=(const DesignSpectrum&) = delete;
};

inline bool openDesignSpectrum(long count, DesignSpectrum& spec) {
    if (!prepareKernelFFT(count, &spec.log2n, &spec.n, &spec.setup)) {
        return false;
    }
    spec.re.assign(static_cast<size_t>(spec.n), 0.0);
    spec.im.assign(static_cast<size_t>(spec.n), 0.0);
    return true;
}

inline double idealLowpassMag(double f, double fc, double tw) {
    if (f <= std::max(0.0, fc - tw)) return 1.0;
    if (f >= fc + tw) return 0.0;
    const double t = (f - (fc - tw)) / std::max(2.0 * tw, 1e-18);
    return 0.5 * (1.0 + std::cos(kDSPPi * t));
}

inline void mirrorHermitianSpectrum(double* re, double* im, int nyquist, int n) {
    im[0] = 0.0;
    im[static_cast<size_t>(nyquist)] = 0.0;
    for (int k = 1; k < nyquist; ++k) {
        re[static_cast<size_t>(n - k)] = re[static_cast<size_t>(k)];
        im[static_cast<size_t>(n - k)] = -im[static_cast<size_t>(k)];
    }
}

/// Min-phase design with optional half-spectrum phase remap before Hermitian mirror + IFFT.
template <typename PhaseRemap>
inline void minPhaseDesignToTaps(double* taps, long count, PhaseRemap&& remap) {
    DesignSpectrum spec;
    if (!openDesignSpectrum(count, spec)) {
        return;
    }
    fillMinPhaseSpectrum(taps, count, spec.n, spec.log2n, spec.setup, spec.re.data(), spec.im.data());
    const int nyquist = spec.n / 2;
    if constexpr (!std::is_same_v<std::decay_t<PhaseRemap>, std::nullptr_t>) {
        remap(nyquist, spec.n, spec.re.data(), spec.im.data(), count);
        mirrorHermitianSpectrum(spec.re.data(), spec.im.data(), nyquist, spec.n);
    }
    ifftCopyScaled(taps, count, spec.n, spec.log2n, spec.setup, spec.re.data(), spec.im.data());
}

template <typename WindowAt>
inline void fillSymmetricSincHalf(
    double* taps,
    long count,
    double cutoff,
    double gain,
    WindowAt&& windowAt) {
    const double center = (static_cast<double>(count) - 1.0) / 2.0;
    const double m = static_cast<double>(count) - 1.0;
    const long half = count / 2;
    for (long i = 0; i < half; ++i) {
        const double x = kDSPPi * (static_cast<double>(i) - center);
        const double val = std::sin(cutoff * x) / x;
        const double tap = val * windowAt(i, count, center, m) * gain;
        taps[static_cast<size_t>(i)] = tap;
        taps[static_cast<size_t>(count - 1 - i)] = tap;
    }
}

namespace quantap_dsp_design {

inline int delayVisualPeakIndex(
    int tapCount,
    int multiplier,
    int phase,
    int convolve,
    int prototypePeakMin,
    int prototypePeakScaled) {
    const int n = tapCount > 0 ? tapCount : 1;
    const int L = multiplier > 0 ? multiplier : 1;
    if (L <= 1) return 0;
    const int last = n - 1;
    int visualPhase = phase;
    if (quantap_dsp_applies_bandwidth_mix(convolve, phase, L) != 0) {
        visualPhase = quantapDSPPhaseMinimum;
    }
    switch (visualPhase) {
    case quantapDSPPhaseLinear:
    case quantapDSPPhaseApodizing:
    case quantapDSPPhaseHybridBands:
    case quantapDSPPhaseHybridTransient:
        return last / 2;
    case quantapDSPPhaseGaussian:
        return 0;
    case quantapDSPPhaseMainLobe: {
        const int lob = std::max(L - 1, 0);
        return lob < last ? lob : last;
    }
    case quantapDSPPhaseMinimum: {
        const int p = prototypePeakMin < last ? prototypePeakMin : last;
        return p < 0 ? 0 : p;
    }
    case quantapDSPPhaseMaximum: {
        const int p = prototypePeakMin < last ? prototypePeakMin : last;
        const int q = p < 0 ? 0 : p;
        return last - q;
    }
    case quantapDSPPhaseIntermediate:
    case quantapDSPPhasePassbandLinear: {
        constexpr int kDelayPrototypeLength = 255;
        const double scaled = static_cast<double>(prototypePeakScaled) / static_cast<double>(kDelayPrototypeLength - 1) *
                              static_cast<double>(last);
        const int rounded = static_cast<int>(std::llround(scaled));
        if (rounded < 0) return 0;
        return rounded > last ? last : rounded;
    }
    default:
        return last / 2;
    }
}
bool remezTypeI(double* taps, long length, double cutoff, long multiplier);
void weightedLeastSquares(double* taps, long length, long multiplier, double cutoff);

} // namespace quantap_dsp_design

namespace quantap::dsp {

/// Midpoint of 20.0 -> 22.05 kHz on 44.1 kHz masters so apodizing stays flat through 20 kHz and hits deep stopband at Nyquist.
inline constexpr double kApodizingNyquistFraction = 0.9535147392290249;

void designLinearKernel(double* dst, int count, int multiplier, int passband, int allowImaging, int prototype);
void designApodizingKernel(double* dst, int count, int multiplier);

} // namespace quantap::dsp
