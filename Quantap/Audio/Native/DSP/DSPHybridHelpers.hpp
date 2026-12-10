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
        double m = tap[i], delta = m - prev;
        int base = i * l, p = 0;
        float64x2_t vprev = vdupq_n_f64(prev);
        for (; p + 8 <= l; p += 8) {
            float64x2_t vp = vdupq_n_f64((double)p);
            float64x2_t vstep0 = vmulq_n_f64(vmulq_n_f64(vaddq_f64(vp, voff0), delta), inv);
            float64x2_t vstep2 = vmulq_n_f64(vmulq_n_f64(vaddq_f64(vp, voff2), delta), inv);
            float64x2_t vstep4 = vmulq_n_f64(vmulq_n_f64(vaddq_f64(vp, voff4), delta), inv);
            float64x2_t vstep6 = vmulq_n_f64(vmulq_n_f64(vaddq_f64(vp, voff6), delta), inv);
            vst1q_f64(out + base + p, vaddq_f64(vprev, vstep0));
            vst1q_f64(out + base + p + 2, vaddq_f64(vprev, vstep2));
            vst1q_f64(out + base + p + 4, vaddq_f64(vprev, vstep4));
            vst1q_f64(out + base + p + 6, vaddq_f64(vprev, vstep6));
        }
        for (; p + 2 <= l; p += 2) {
            float64x2_t vp = vdupq_n_f64((double)p);
            float64x2_t vstep = vmulq_n_f64(vmulq_n_f64(vaddq_f64(vp, voff0), delta), inv);
            vst1q_f64(out + base + p, vaddq_f64(vprev, vstep));
        }
        for (; p < l; p++) out[base + p] = prev + delta * (double)(p + 1) * inv;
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
