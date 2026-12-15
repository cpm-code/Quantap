#pragma once

#include <algorithm>
#include <cmath>
#include <arm_neon.h>
#include <Accelerate/Accelerate.h>

inline double quantap_lerp_tap(const double* tap, int tapFrames, int multiplier, double prevTap, double* out) {
    int l = std::max(multiplier, 1);
    double inv = 1.0 / (double)l, prev = prevTap;
    const float64x2_t voff0 = {1.0, 2.0};
    const float64x2_t voff2 = {3.0, 4.0};
    const float64x2_t voff4 = {5.0, 6.0};
    const float64x2_t voff6 = {7.0, 8.0};
    for (int i = 0; i < tapFrames; i++) {
        const double m = tap[i];
        const double step = (m - prev) * inv;
        int base = i * l, p = 0;
        const float64x2_t vprev = vdupq_n_f64(prev);
        for (; p + 8 <= l; p += 8) {
            const float64x2_t vp = vdupq_n_f64((double)p);
            vst1q_f64(out + base + p, vfmaq_n_f64(vprev, vaddq_f64(vp, voff0), step));
            vst1q_f64(out + base + p + 2, vfmaq_n_f64(vprev, vaddq_f64(vp, voff2), step));
            vst1q_f64(out + base + p + 4, vfmaq_n_f64(vprev, vaddq_f64(vp, voff4), step));
            vst1q_f64(out + base + p + 6, vfmaq_n_f64(vprev, vaddq_f64(vp, voff6), step));
        }
        for (; p + 2 <= l; p += 2) {
            const float64x2_t vp = vdupq_n_f64((double)p);
            vst1q_f64(out + base + p, vfmaq_n_f64(vprev, vaddq_f64(vp, voff0), step));
        }
        for (; p < l; p++) out[base + p] = prev + step * (double)(p + 1);
        prev = m;
    }
    return prev;
}

inline double quantap_delta_peak_of(const double* a, const double* b, int frames, double* out) {
    double peak = 0;
    if (out != nullptr) {
        vDSP_vsubD(b, 1, a, 1, out, 1, (vDSP_Length)frames);
        vDSP_maxmgvD(out, 1, &peak, (vDSP_Length)frames);
    }
    return peak;
}

inline void quantap_mix_per_sample(const double* linear, const double* aligned, const double* mix, int frames, double* out) {
    vDSP_vsubD(linear, 1, aligned, 1, out, 1, (vDSP_Length)frames);
    vDSP_vmaD(out, 1, mix, 1, linear, 1, out, 1, (vDSP_Length)frames);
}
