#pragma once

#include "QuantapAtomic.h"

#include <arm_neon.h>

namespace quantap {
namespace mix {

// Unfused a + w * (b - a), bit-identical to the scalar expression. FMA is
// not used: it can change the last bit, and that would change the sound.
#pragma float_control(push)
#pragma clang fp contract(off)

/// dest[i] = a[i] + w * (b[i] - a[i]). dest may alias a or b.
inline void lerp(double* dest, const double* a, const double* b, double w, int frames) QUANTAP_RT {
    if (dest == nullptr || a == nullptr || b == nullptr || frames <= 0) return;
    int i = 0;
    const float64x2_t vw = vdupq_n_f64(w);
    for (; i + 8 <= frames; i += 8) {
        const float64x2_t va0 = vld1q_f64(a + i);
        const float64x2_t vb0 = vld1q_f64(b + i);
        const float64x2_t va1 = vld1q_f64(a + i + 2);
        const float64x2_t vb1 = vld1q_f64(b + i + 2);
        const float64x2_t va2 = vld1q_f64(a + i + 4);
        const float64x2_t vb2 = vld1q_f64(b + i + 4);
        const float64x2_t va3 = vld1q_f64(a + i + 6);
        const float64x2_t vb3 = vld1q_f64(b + i + 6);
        vst1q_f64(dest + i, vaddq_f64(va0, vmulq_f64(vw, vsubq_f64(vb0, va0))));
        vst1q_f64(dest + i + 2, vaddq_f64(va1, vmulq_f64(vw, vsubq_f64(vb1, va1))));
        vst1q_f64(dest + i + 4, vaddq_f64(va2, vmulq_f64(vw, vsubq_f64(vb2, va2))));
        vst1q_f64(dest + i + 6, vaddq_f64(va3, vmulq_f64(vw, vsubq_f64(vb3, va3))));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t va = vld1q_f64(a + i);
        const float64x2_t vb = vld1q_f64(b + i);
        vst1q_f64(dest + i, vaddq_f64(va, vmulq_f64(vw, vsubq_f64(vb, va))));
    }
    for (; i < frames; ++i) {
        dest[i] = a[i] + w * (b[i] - a[i]);
    }
}

/// dest[i] = a[i] + w[i] * (b[i] - a[i]). dest may alias a or b.
inline void lerp(double* dest, const double* a, const double* b, const double* w, int frames) QUANTAP_RT {
    if (dest == nullptr || a == nullptr || b == nullptr || w == nullptr || frames <= 0) return;
    int i = 0;
    for (; i + 8 <= frames; i += 8) {
        const float64x2_t va0 = vld1q_f64(a + i);
        const float64x2_t vb0 = vld1q_f64(b + i);
        const float64x2_t vw0 = vld1q_f64(w + i);
        const float64x2_t va1 = vld1q_f64(a + i + 2);
        const float64x2_t vb1 = vld1q_f64(b + i + 2);
        const float64x2_t vw1 = vld1q_f64(w + i + 2);
        const float64x2_t va2 = vld1q_f64(a + i + 4);
        const float64x2_t vb2 = vld1q_f64(b + i + 4);
        const float64x2_t vw2 = vld1q_f64(w + i + 4);
        const float64x2_t va3 = vld1q_f64(a + i + 6);
        const float64x2_t vb3 = vld1q_f64(b + i + 6);
        const float64x2_t vw3 = vld1q_f64(w + i + 6);
        vst1q_f64(dest + i, vaddq_f64(va0, vmulq_f64(vw0, vsubq_f64(vb0, va0))));
        vst1q_f64(dest + i + 2, vaddq_f64(va1, vmulq_f64(vw1, vsubq_f64(vb1, va1))));
        vst1q_f64(dest + i + 4, vaddq_f64(va2, vmulq_f64(vw2, vsubq_f64(vb2, va2))));
        vst1q_f64(dest + i + 6, vaddq_f64(va3, vmulq_f64(vw3, vsubq_f64(vb3, va3))));
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t va = vld1q_f64(a + i);
        const float64x2_t vb = vld1q_f64(b + i);
        const float64x2_t vw = vld1q_f64(w + i);
        vst1q_f64(dest + i, vaddq_f64(va, vmulq_f64(vw, vsubq_f64(vb, va))));
    }
    for (; i < frames; ++i) {
        dest[i] = a[i] + w[i] * (b[i] - a[i]);
    }
}

#pragma float_control(pop)

} // namespace mix
} // namespace quantap
