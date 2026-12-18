#pragma once

#include "SpectrumFFT.h"
#include "AudioDeadlineShared.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include "QuantapDbLin.hpp"

#include <Accelerate/Accelerate.h>
#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace quantapSpectrumMeter {

constexpr double kFloorDb = -120.0;
constexpr double kPivotHz = 1000.0;
constexpr double kSampleClip = 1.0;
constexpr double kTruePeakClip = 1.0;
constexpr double kCrestTau = 0.050;
// BS.1770 / BS.1771: 400 ms momentary and 3 s short-term from 100 ms sub-blocks (75% overlap).
constexpr double kLUFSSubBlock = 0.100;
constexpr int kLUFSMomentaryBlocks = 4;
constexpr int kLUFSShortBlocks = 30;
constexpr double kLUFSIntegrated = 300.0;
/// Gating blocks kept for the integrated window (one per 100 ms sub-block).
constexpr int kLUFSGatingBlocks = static_cast<int>(kLUFSIntegrated / kLUFSSubBlock);
constexpr double kLUFSOffsetDb = -0.691;
// Analyser clocks use the product PCM floor (`kPCMMinRate`, 44.1 kHz).

// BS.1770-4 Annex 2: 48-tap, 4-phase FIR for true peak (~-0.11..+0.22 dB ripple on sines).
constexpr int kTruePeakTaps = 12;
constexpr int kTruePeakPhases = 4;

// History tail for the interpolator (≥ the phase length − 1).
constexpr int kTruePeakHistMask = 31;
static_assert(kTruePeakHistMask + 1 >= kTruePeakTaps, "ITU phase must fit the ring");

constexpr double kTruePeakFIR[kTruePeakPhases][kTruePeakTaps] = {
    {0.0017089843750, 0.0109863281250, -0.0196533203125, 0.0332031250000,
     -0.0594482421875, 0.1373291015625, 0.9721679687500, -0.1022949218750,
     0.0476074218750, -0.0266113281250, 0.0148925781250, -0.0083007812500},
    {-0.0291748046875, 0.0292968750000, -0.0517578125000, 0.0891113281250,
     -0.1665039062500, 0.4650878906250, 0.7797851562500, -0.2003173828125,
     0.1015625000000, -0.0582275390625, 0.0330810546875, -0.0189208984375},
    {-0.0189208984375, 0.0330810546875, -0.0582275390625, 0.1015625000000,
     -0.2003173828125, 0.7797851562500, 0.4650878906250, -0.1665039062500,
     0.0891113281250, -0.0517578125000, 0.0292968750000, -0.0291748046875},
    {-0.0083007812500, 0.0148925781250, -0.0266113281250, 0.0476074218750,
     -0.1022949218750, 0.9721679687500, 0.1373291015625, -0.0594482421875,
     0.0332031250000, -0.0196533203125, 0.0109863281250, 0.0017089843750},
};

inline double coherentGain(QuantapSpectrumFFTWindow window) {
    switch (window) {
    case quantapSpectrumFFTWindowBlackman:
        return 0.42;
    case quantapSpectrumFFTWindowRectangular:
        return 1.0;
    default:
        return 0.5;
    }
}

/// Equivalent noise bandwidth in bins for the grid-paint lift.
inline double enbwBins(QuantapSpectrumFFTWindow window) {
    switch (window) {
    case quantapSpectrumFFTWindowBlackman:
        return 1.726757;
    case quantapSpectrumFFTWindowRectangular:
        return 1.0;
    default:
        return 1.5;
    }
}

/// Single-sided FFT processing gain under coherent amplitude scaling.
inline double processingGainDb(int fftN, QuantapSpectrumFFTWindow window) {
    if (fftN < 2) {
        return 0.0;
    }
    const double enbw = std::max(enbwBins(window), 1e-12);
    return 10.0 * std::log10(static_cast<double>(fftN) / (2.0 * enbw));
}

inline double gridMarkDb(int bits) {
    return bits <= 16 ? -96.33 : -144.49;
}

inline double ampToDb(double amp) {
    if (!std::isfinite(amp) || amp <= 0.0) {
        return -INFINITY;
    }
    const double db = quantap::linToDb(amp);
    return std::isfinite(db) ? db : -INFINITY;
}

inline double slopeGainDb(double hz, double dbPerOctave) {
    if (!std::isfinite(hz) || hz <= 0.0 || !std::isfinite(dbPerOctave) || dbPerOctave == 0.0) {
        return 0.0;
    }
    return dbPerOctave * std::log2(hz / kPivotHz);
}

struct Biquad {
    double b0 = 1;
    double b1 = 0;
    double b2 = 0;
    double a1 = 0;
    double a2 = 0;
    double z1 = 0;
    double z2 = 0;

    double process(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return std::isfinite(y) ? y : 0.0;
    }

    float64x2_t processStereo(Biquad& right, float64x2_t x) {
        const float64x2_t vz1 = {z1, right.z1};
        const float64x2_t vz2 = {z2, right.z2};
        float64x2_t y = vfmaq_n_f64(vz1, x, b0);
        const float64x2_t nz1 = vaddq_f64(vfmaq_n_f64(vmulq_n_f64(x, b1), y, -a1), vz2);
        const float64x2_t nz2 = vfmaq_n_f64(vmulq_n_f64(x, b2), y, -a2);
        z1 = vgetq_lane_f64(nz1, 0);
        right.z1 = vgetq_lane_f64(nz1, 1);
        z2 = vgetq_lane_f64(nz2, 0);
        right.z2 = vgetq_lane_f64(nz2, 1);
        if (!std::isfinite(vgetq_lane_f64(y, 0))) y = vsetq_lane_f64(0.0, y, 0);
        if (!std::isfinite(vgetq_lane_f64(y, 1))) y = vsetq_lane_f64(0.0, y, 1);
        return y;
    }

    void reset() {
        z1 = 0;
        z2 = 0;
    }
};

inline Biquad preFilter(double fs) {
    const double f0 = 1681.974450955533;
    const double G = 3.999843853973347;
    const double Q = 0.7071752369554196;
    const double K = std::tan(M_PI * f0 / fs);
    const double Vh = quantap::dbToLin(G);
    const double Vb = std::pow(Vh, 0.4996667741545416);
    const double a0 = 1.0 + K / Q + K * K;
    Biquad b;
    b.b0 = (Vh + Vb * K / Q + K * K) / a0;
    b.b1 = 2.0 * (K * K - Vh) / a0;
    b.b2 = (Vh - Vb * K / Q + K * K) / a0;
    b.a1 = 2.0 * (K * K - 1.0) / a0;
    b.a2 = (1.0 - K / Q + K * K) / a0;
    return b;
}

inline Biquad rlbHighpass(double fs) {
    const double f0 = 38.13547087602444;
    const double Q = 0.5003270373238773;
    const double K = std::tan(M_PI * f0 / fs);
    const double a0 = 1.0 + K / Q + K * K;
    Biquad b;
    b.b0 = 1.0 / a0;
    b.b1 = -2.0 / a0;
    b.b2 = 1.0 / a0;
    b.a1 = 2.0 * (K * K - 1.0) / a0;
    b.a2 = (1.0 - K / Q + K * K) / a0;
    return b;
}

/// L1 tile width for true-peak FIR sweeps.
constexpr int kTruePeakTile = 256;

/// True-peak channel history (`tail[kTail - 1]` is previous sample).
struct TruePeakState {
    static constexpr int kTail = kTruePeakHistMask;
    double tail[kTail] = {};

    void reset() {
        std::fill(std::begin(tail), std::end(tail), 0.0);
    }

    /// Max |·| over `x[i]` and 4 Annex 2 phases; tap-order FMA is bit-identical to scalar. `work >= kTail + n`.
    void pushBlock(
        const double* x,
        int n,
        double* out,
        double* work) {
        if (x == nullptr || out == nullptr || work == nullptr || n <= 0) {
            return;
        }
        std::memcpy(work, tail, sizeof(tail));
        std::memcpy(work + kTail, x, static_cast<size_t>(n) * sizeof(double));
        int i = 0;
        for (; i + 2 <= n; i += 2) {
            const double* cur = work + kTail + i;
            float64x2_t a0 = vdupq_n_f64(0.0);
            float64x2_t a1 = vdupq_n_f64(0.0);
            float64x2_t a2 = vdupq_n_f64(0.0);
            float64x2_t a3 = vdupq_n_f64(0.0);
            const float64x2_t x0 = vld1q_f64(cur);
            for (int t = 0; t < kTruePeakTaps; ++t) {
                const float64x2_t vx = vld1q_f64(cur - t);
                a0 = vfmaq_n_f64(a0, vx, kTruePeakFIR[0][t]);
                a1 = vfmaq_n_f64(a1, vx, kTruePeakFIR[1][t]);
                a2 = vfmaq_n_f64(a2, vx, kTruePeakFIR[2][t]);
                a3 = vfmaq_n_f64(a3, vx, kTruePeakFIR[3][t]);
            }
            const float64x2_t m01 = vmaxq_f64(vabsq_f64(a0), vabsq_f64(a1));
            const float64x2_t m23 = vmaxq_f64(vabsq_f64(a2), vabsq_f64(a3));
            vst1q_f64(out + i, vmaxq_f64(vabsq_f64(x0), vmaxq_f64(m01, m23)));
        }
        if (i < n) {
            const double* cur = work + kTail + i;
            double a0 = 0.0, a1 = 0.0, a2 = 0.0, a3 = 0.0;
            for (int t = 0; t < kTruePeakTaps; ++t) {
                const double vx = *(cur - t);
                a0 = std::fma(vx, kTruePeakFIR[0][t], a0);
                a1 = std::fma(vx, kTruePeakFIR[1][t], a1);
                a2 = std::fma(vx, kTruePeakFIR[2][t], a2);
                a3 = std::fma(vx, kTruePeakFIR[3][t], a3);
            }
            out[i] = std::max(
                std::fabs(*cur),
                std::max(std::max(std::fabs(a0), std::fabs(a1)), std::max(std::fabs(a2), std::fabs(a3))));
        }
        std::memcpy(tail, work + n, sizeof(tail));
    }
};

inline void smoothPower(
    const double* mag,
    int n,
    double fractionOfOctave,
    double sampleRate,
    const int* loTable,
    const int* hiTable,
    double* prefix,
    int* finitePrefix,
    double* out);

} // namespace quantapSpectrumMeter
using namespace quantapSpectrumMeter;

#include "SpectrumFFTInternalMeterKernel.hpp"
