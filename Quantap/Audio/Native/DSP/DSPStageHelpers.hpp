#pragma once

#include "QuantapAtomic.h"

#include <arm_neon.h>
#include <cmath>
#include <cstdint>

namespace quantap::dsp {

inline bool blockInRange(
    const double* __restrict left, const double* __restrict right, int n, double limit = 1e6) QUANTAP_RT {
    const float64x2_t vLim = vdupq_n_f64(limit);
    uint64x2_t ok = vdupq_n_u64(~uint64_t{0});
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const uint64x2_t m0 = vcleq_f64(vabsq_f64(vld1q_f64(left + i)), vLim);
        const uint64x2_t m1 = vcleq_f64(vabsq_f64(vld1q_f64(left + i + 2)), vLim);
        const uint64x2_t m2 = vcleq_f64(vabsq_f64(vld1q_f64(right + i)), vLim);
        const uint64x2_t m3 = vcleq_f64(vabsq_f64(vld1q_f64(right + i + 2)), vLim);
        ok = vandq_u64(ok, vandq_u64(vandq_u64(m0, m1), vandq_u64(m2, m3)));
    }
    if ((vgetq_lane_u64(ok, 0) & vgetq_lane_u64(ok, 1)) == 0) {
        return false;
    }
    for (; i < n; ++i) {
        if (!(std::fabs(left[i]) <= limit) || !(std::fabs(right[i]) <= limit)) {
            return false;
        }
    }
    return true;
}

} // namespace quantap::dsp
