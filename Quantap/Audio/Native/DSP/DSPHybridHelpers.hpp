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
    if (out == nullptr || a == nullptr || b == nullptr || frames <= 0) return 0.0;
    float64x2_t vpeak = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float64x2_t d0 = vsubq_f64(vld1q_f64(a + i), vld1q_f64(b + i));
        const float64x2_t d1 = vsubq_f64(vld1q_f64(a + i + 2), vld1q_f64(b + i + 2));
        vst1q_f64(out + i, d0);
        vst1q_f64(out + i + 2, d1);
        vpeak = vmaxq_f64(vpeak, vmaxq_f64(vabsq_f64(d0), vabsq_f64(d1)));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t d = vsubq_f64(vld1q_f64(a + i), vld1q_f64(b + i));
        vst1q_f64(out + i, d);
        vpeak = vmaxq_f64(vpeak, vabsq_f64(d));
    }
    double peak = vmaxvq_f64(vpeak);
    for (; i < frames; ++i) {
        const double d = a[i] - b[i];
        out[i] = d;
        const double ad = std::fabs(d);
        if (ad > peak) peak = ad;
    }
    return peak;
}

inline void quantap_mix_per_sample(const double* linear, const double* aligned, const double* mix, int frames, double* out) {
    if (linear == nullptr || aligned == nullptr || mix == nullptr || out == nullptr || frames <= 0) return;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float64x2_t va0 = vld1q_f64(linear + i);
        const float64x2_t va1 = vld1q_f64(linear + i + 2);
        const float64x2_t d0 = vsubq_f64(vld1q_f64(aligned + i), va0);
        const float64x2_t d1 = vsubq_f64(vld1q_f64(aligned + i + 2), va1);
        vst1q_f64(out + i, vfmaq_f64(va0, d0, vld1q_f64(mix + i)));
        vst1q_f64(out + i + 2, vfmaq_f64(va1, d1, vld1q_f64(mix + i + 2)));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t va = vld1q_f64(linear + i);
        vst1q_f64(out + i, vfmaq_f64(va, vsubq_f64(vld1q_f64(aligned + i), va), vld1q_f64(mix + i)));
    }
    for (; i < frames; ++i) {
        out[i] = std::fma(aligned[i] - linear[i], mix[i], linear[i]);
    }
}

inline double quantap_mix_per_sample_and_delta_peak(
    const double* linear,
    const double* aligned,
    const double* mix,
    int frames,
    double* out) {
    float64x2_t vpeak = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 8 <= frames; i += 8) {
        const float64x2_t va0 = vld1q_f64(linear + i);
        const float64x2_t vb0 = vld1q_f64(aligned + i);
        const float64x2_t vm0 = vld1q_f64(mix + i);
        const float64x2_t va1 = vld1q_f64(linear + i + 2);
        const float64x2_t vb1 = vld1q_f64(aligned + i + 2);
        const float64x2_t vm1 = vld1q_f64(mix + i + 2);
        const float64x2_t va2 = vld1q_f64(linear + i + 4);
        const float64x2_t vb2 = vld1q_f64(aligned + i + 4);
        const float64x2_t vm2 = vld1q_f64(mix + i + 4);
        const float64x2_t va3 = vld1q_f64(linear + i + 6);
        const float64x2_t vb3 = vld1q_f64(aligned + i + 6);
        const float64x2_t vm3 = vld1q_f64(mix + i + 6);

        const float64x2_t d0 = vsubq_f64(vb0, va0);
        const float64x2_t d1 = vsubq_f64(vb1, va1);
        const float64x2_t d2 = vsubq_f64(vb2, va2);
        const float64x2_t d3 = vsubq_f64(vb3, va3);

        vpeak = vmaxq_f64(vpeak, vmaxq_f64(vmaxq_f64(vabsq_f64(d0), vabsq_f64(d1)), vmaxq_f64(vabsq_f64(d2), vabsq_f64(d3))));
        vst1q_f64(out + i, vfmaq_f64(va0, d0, vm0));
        vst1q_f64(out + i + 2, vfmaq_f64(va1, d1, vm1));
        vst1q_f64(out + i + 4, vfmaq_f64(va2, d2, vm2));
        vst1q_f64(out + i + 6, vfmaq_f64(va3, d3, vm3));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t va = vld1q_f64(linear + i);
        const float64x2_t vb = vld1q_f64(aligned + i);
        const float64x2_t vm = vld1q_f64(mix + i);
        const float64x2_t d = vsubq_f64(vb, va);
        vpeak = vmaxq_f64(vpeak, vabsq_f64(d));
        vst1q_f64(out + i, vfmaq_f64(va, d, vm));
    }
    double peak = vmaxvq_f64(vpeak);
    for (; i < frames; ++i) {
        const double d = aligned[i] - linear[i];
        peak = std::max(peak, std::fabs(d));
        out[i] = std::fma(d, mix[i], linear[i]);
    }
    return peak;
}

inline double quantap_add_and_delta_peak(const double* linear, const double* aligned, int frames, double* out) {
    float64x2_t vpeak = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 8 <= frames; i += 8) {
        const float64x2_t va0 = vld1q_f64(linear + i);
        const float64x2_t vb0 = vld1q_f64(aligned + i);
        const float64x2_t va1 = vld1q_f64(linear + i + 2);
        const float64x2_t vb1 = vld1q_f64(aligned + i + 2);
        const float64x2_t va2 = vld1q_f64(linear + i + 4);
        const float64x2_t vb2 = vld1q_f64(aligned + i + 4);
        const float64x2_t va3 = vld1q_f64(linear + i + 6);
        const float64x2_t vb3 = vld1q_f64(aligned + i + 6);

        const float64x2_t d0 = vsubq_f64(vb0, va0);
        const float64x2_t d1 = vsubq_f64(vb1, va1);
        const float64x2_t d2 = vsubq_f64(vb2, va2);
        const float64x2_t d3 = vsubq_f64(vb3, va3);

        vpeak = vmaxq_f64(vpeak, vmaxq_f64(vmaxq_f64(vabsq_f64(d0), vabsq_f64(d1)), vmaxq_f64(vabsq_f64(d2), vabsq_f64(d3))));
        vst1q_f64(out + i, vaddq_f64(va0, vb0));
        vst1q_f64(out + i + 2, vaddq_f64(va1, vb1));
        vst1q_f64(out + i + 4, vaddq_f64(va2, vb2));
        vst1q_f64(out + i + 6, vaddq_f64(va3, vb3));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t va = vld1q_f64(linear + i);
        const float64x2_t vb = vld1q_f64(aligned + i);
        vpeak = vmaxq_f64(vpeak, vabsq_f64(vsubq_f64(vb, va)));
        vst1q_f64(out + i, vaddq_f64(va, vb));
    }
    double peak = vmaxvq_f64(vpeak);
    for (; i < frames; ++i) {
        peak = std::max(peak, std::fabs(aligned[i] - linear[i]));
        out[i] = linear[i] + aligned[i];
    }
    return peak;
}
