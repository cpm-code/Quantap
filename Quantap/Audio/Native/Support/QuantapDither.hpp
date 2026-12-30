#pragma once

/// Numerical Recipes LCG + HP-TPDF + Wannamaker 16-bit psychoacoustic noise shaping; bit-perfect paths never call this.
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstdint>

#include "QuantapAtomic.h"

namespace quantap {

inline constexpr uint32_t kDitherLCGMul = 1664525u;
inline constexpr uint32_t kDitherLCGInc = 1013904223u;
inline constexpr double kDitherUnit = 0x1p-32;

inline double ditherUniform(uint32_t& state) QUANTAP_RT {
    state = state * kDitherLCGMul + kDitherLCGInc;
    return static_cast<double>(state) * kDitherUnit;
}

inline double ditherHighPass(uint32_t& state, double& prev) QUANTAP_RT {
    const double r = ditherUniform(state);
    const double t = r - prev;
    prev = r;
    return t;
}

struct HPTPDF {
    uint32_t state;
    double prevL = 0;
    double prevR = 0;

    explicit constexpr HPTPDF(uint32_t seed) noexcept : state(seed) {}

    double nextUniform() QUANTAP_RT { return ditherUniform(state); }

    double next(int channel) QUANTAP_RT {
        return ditherHighPass(state, channel == 0 ? prevL : prevR);
    }
};

struct Psycho16Shaper {
    double psychoErrL[9]{};
    double psychoErrR[9]{};
    int psychoRegime = 0;

    static constexpr double kW9At44k[9] = {
        2.412, -3.370, 3.937, -4.174, 3.353, -2.205, 1.281, -0.569, 0.0847};
    static constexpr double kW9At48k[9] = {
        2.2374, -2.9301, 3.3105, -3.4188, 2.6810, -1.7204, 0.9712, -0.4150, 0.0598};
    static constexpr double kW3HighRate[3] = {1.623, -0.982, 0.109};

    static inline bool supportedFor(int bits, double sampleRate) QUANTAP_RT {
        return bits > 0 && bits <= 16 && sampleRate > 0.0 && sampleRate <= 96000.0;
    }

    static inline int regimeFor(double sampleRate) QUANTAP_RT {
        if (sampleRate <= 0.0 || sampleRate > 96000.0) {
            return 0;
        }
        return sampleRate <= 46000.0 ? 1 : (sampleRate <= 48000.0 ? 2 : 3);
    }

    void resetPsycho16() QUANTAP_RT {
        for (int k = 0; k < 9; ++k) {
            psychoErrL[k] = 0.0;
            psychoErrR[k] = 0.0;
        }
    }

    void sanitizePsycho16() QUANTAP_RT {
        for (int k = 0; k < 9; ++k) {
            if (!std::isfinite(psychoErrL[k])) psychoErrL[k] = 0.0;
            if (!std::isfinite(psychoErrR[k])) psychoErrR[k] = 0.0;
        }
    }

    int ensureRegime(double sampleRate) QUANTAP_RT {
        const int next = regimeFor(sampleRate);
        if (next != psychoRegime) {
            resetPsycho16();
            psychoRegime = next;
        }
        return next;
    }

    int32_t step(double scaled, int ch, double sampleRate, uint32_t& prngState, double minV, double maxV, int shift) QUANTAP_RT {
        const int reg = ensureRegime(sampleRate);
        const double cleanScaled = std::isfinite(scaled) ? scaled : 0.0;
        double* e = ch == 0 ? psychoErrL : psychoErrR;
        double fb = 0.0;
        int order = 9;
        if (reg <= 2) {
            const double* w = reg == 1 ? kW9At44k : kW9At48k;
            for (int k = 0; k < 9; ++k) {
                if (!std::isfinite(e[k])) e[k] = 0.0;
                fb += w[k] * e[k];
            }
        } else {
            order = 3;
            for (int k = 0; k < 3; ++k) {
                if (!std::isfinite(e[k])) e[k] = 0.0;
                fb += kW3HighRate[k] * e[k];
            }
        }
        const double ditherVal = ditherUniform(prngState) - ditherUniform(prngState);
        const double ideal = cleanScaled - fb;
        const double rounded = std::round(ideal + ditherVal);
        const double clamped = std::min(maxV, std::max(minV, rounded));
        const double err = std::min(2.0, std::max(-2.0, clamped - ideal));
        for (int k = order - 1; k > 0; --k) {
            e[k] = e[k - 1];
        }
        e[0] = err;
        return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(clamped)) << shift);
    }

    /// Vectorized stereo pair step: computes L and R Wannamaker feedback simultaneously in `float64x2_t`
    /// while preserving exact per-frame L-then-R PRNG draw order.
    inline void loadStereoState(float64x2_t out[9]) const QUANTAP_RT {
        for (int k = 0; k < 9; ++k) {
            out[k] = float64x2_t{psychoErrL[k], psychoErrR[k]};
        }
    }

    inline void storeStereoState(const float64x2_t in[9]) QUANTAP_RT {
        for (int k = 0; k < 9; ++k) {
            psychoErrL[k] = vgetq_lane_f64(in[k], 0);
            psychoErrR[k] = vgetq_lane_f64(in[k], 1);
        }
    }

    static inline float64x2_t stepStereoPairNeon(
        float64x2_t scaledLR,
        int reg,
        float64x2_t err[9],
        uint32_t& prngState,
        float64x2_t vMin,
        float64x2_t vMax) QUANTAP_RT {
        const float64x2_t vErrMin = vdupq_n_f64(-2.0);
        const float64x2_t vErrMax = vdupq_n_f64(2.0);
        float64x2_t fb = vdupq_n_f64(0.0);
        if (reg <= 2) {
            const double* w = reg == 1 ? kW9At44k : kW9At48k;
            fb = vmulq_n_f64(err[0], w[0]);
            fb = vfmaq_n_f64(fb, err[1], w[1]);
            fb = vfmaq_n_f64(fb, err[2], w[2]);
            fb = vfmaq_n_f64(fb, err[3], w[3]);
            fb = vfmaq_n_f64(fb, err[4], w[4]);
            fb = vfmaq_n_f64(fb, err[5], w[5]);
            fb = vfmaq_n_f64(fb, err[6], w[6]);
            fb = vfmaq_n_f64(fb, err[7], w[7]);
            fb = vfmaq_n_f64(fb, err[8], w[8]);
        } else {
            fb = vmulq_n_f64(err[0], kW3HighRate[0]);
            fb = vfmaq_n_f64(fb, err[1], kW3HighRate[1]);
            fb = vfmaq_n_f64(fb, err[2], kW3HighRate[2]);
        }
        const double dL = ditherUniform(prngState) - ditherUniform(prngState);
        const double dR = ditherUniform(prngState) - ditherUniform(prngState);
        const float64x2_t vDither{dL, dR};
        const float64x2_t ideal = vsubq_f64(scaledLR, fb);
        const float64x2_t rounded = vrndaq_f64(vaddq_f64(ideal, vDither));
        const float64x2_t clamped = vminq_f64(vMax, vmaxq_f64(vMin, rounded));
        const float64x2_t newErr = vminq_f64(vErrMax, vmaxq_f64(vErrMin, vsubq_f64(clamped, ideal)));
        if (reg <= 2) {
            err[8] = err[7];
            err[7] = err[6];
            err[6] = err[5];
            err[5] = err[4];
            err[4] = err[3];
            err[3] = err[2];
            err[2] = err[1];
            err[1] = err[0];
        } else {
            err[2] = err[1];
            err[1] = err[0];
        }
        err[0] = newErr;
        return clamped;
    }
};

} // namespace quantap
