#pragma once

#include "AudioDeadlineShared.h"
#include "QuantapAtomic.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace quantap::dsp {

inline double flushTiny(double v) QUANTAP_RT {
    return std::fabs(v) < 1e-30 ? 0.0 : v;
}

inline int32_t framesFor(double seconds, double fs) QUANTAP_RT {
    const double n = std::round(seconds * fs);
    return n < 1 ? 1 : (int32_t)n;
}

inline double clampPCMRate(double fs) QUANTAP_RT {
    if (!(fs >= kPCMMinRate)) return kPCMMinRate;
    return std::min(fs, kPCMMaxRate);
}

template <
    typename Stage,
    typename Code,
    typename SnapFn,
    typename RetargetFn,
    typename StepParamsFn,
    typename StepFadeFn,
    typename KernelFn,
    typename StateFiniteFn,
    typename ClearFn>
inline void runFadeSlewProcess(
    Stage* s,
    double* left,
    double* right,
    int frames,
    SnapFn snapFn,
    RetargetFn retargetFn,
    StepParamsFn stepParamsFn,
    StepFadeFn stepFadeFn,
    KernelFn kernelFn,
    StateFiniteFn stateFiniteFn,
    ClearFn clearFn) QUANTAP_RT {
    if (s == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    const Code want = s->requested.load(std::memory_order_acquire);
    if (s->primed == 0) {
        snapFn(s, want);
    } else if (want != s->code) {
        retargetFn(s, want);
    }
    if (s->fadeAt == 0 && s->fadeGoal == 0) return;

    int i = 0;
    while (i < frames) {
        if (s->fadeAt == 0 && s->fadeGoal == 0) break;
        if (s->slewLeft > 0 || s->fadeAt != s->fadeGoal) {
            if (s->slewLeft > 0) stepParamsFn(s);
            if (s->fadeAt != s->fadeGoal) stepFadeFn(s);
            kernelFn(s, left + i, right + i, 1);
            ++i;
        } else {
            kernelFn(s, left + i, right + i, frames - i);
            i = frames;
        }
    }

    if (!stateFiniteFn(s)) clearFn(s);
    if (s->fadeAt == 0 && s->fadeGoal == 0) clearFn(s);
}

} // namespace quantap::dsp
