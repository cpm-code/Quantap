#include "DSPToneEQ.h"
#include "DSPToneEQSOSInternal.hpp"
#include "QuantapOverlapFeeder.hpp"
#include "DSPToneEQInternal.hpp"
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstring>
#include <mutex>

// Right-channel parametric EQ feeder (L runs on caller, R on worker; falls back to caller if missing/busy/aliased).
// Copies caller FTZ/DAZ; no allocations on process path.

namespace {

struct SOSJob {
    const double* coeffs = nullptr;
    double* state = nullptr;
    double* samples = nullptr;
    int nSections = 0;
    int frames = 0;
};

void runJob(const SOSJob& job) {
    sosChannel(job.coeffs, job.nSections, job.state, job.samples, job.frames);
}

quantapOverlap::Feeder<SOSJob> feeder;

} // namespace

void quantap_dsp_tone_eq_sos_prepare(void) {
    feeder.prepare(&runJob);
}

void quantap_dsp_tone_eq_process_sos_overlap(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    if (coeffs == nullptr || stateL == nullptr || stateR == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (nSections <= 0 || frames <= 0) return;
    // Skip waking Quantap.R for light PEQ where single-core NEON matches 2-core scalar without semaphore overhead.
    constexpr int kOverlapMinWork = 8192;
    if (frames * nSections < kOverlapMinWork) {
        quantap_dsp_tone_eq_process_sos(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    const int stateN = nSections * 4;
    SOSJob rightJob;
    rightJob.coeffs = coeffs;
    rightJob.state = stateR;
    rightJob.samples = right;
    rightJob.nSections = nSections;
    rightJob.frames = frames;
    const quantapOverlap::Range leftBufs[] = {{left, frames}, {stateL, stateN}};
    const quantapOverlap::Range rightBufs[] = {{right, frames}, {stateR, stateN}};
    if (feeder.serialOn() || !quantapOverlap::allApart(leftBufs, rightBufs) || !feeder.post(rightJob)) {
        quantap_dsp_tone_eq_process_sos(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    sosChannel(coeffs, nSections, stateL, left, frames);
    feeder.wait();
}

QUANTAP_OVERLAP_TEST_HOOKS(
    quantap_dsp_tone_eq_sos_set_test_serial,
    quantap_dsp_tone_eq_sos_worker_live_for_test,
    quantap_dsp_tone_eq_sos_overlap_posts_for_test,
    feeder)

namespace {

constexpr int kSOSTileFrames = 128;

inline bool sosApart(const double* a, int lenA, const double* b, int lenB) {
    return (a + lenA <= b) || (b + lenB <= a);
}

inline void sosStereoTiledNeon(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    for (int offset = 0; offset < frames; offset += kSOSTileFrames) {
        const int n = std::min(kSOSTileFrames, frames - offset);
        double* pxL = left + offset;
        double* pxR = right + offset;
        for (int s = 0; s < nSections; ++s) {
            const double* c = coeffs + s * 5;
            const double b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
            double* stL = stateL + s * 4;
            double* stR = stateR + s * 4;
            float64x2_t x2 = {stL[0], stR[0]};
            float64x2_t x1 = {stL[1], stR[1]};
            float64x2_t y2 = {stL[2], stR[2]};
            float64x2_t y1 = {stL[3], stR[3]};
            for (int i = 0; i < n; ++i) {
                const float64x2_t x0 = {pxL[i], pxR[i]};
                float64x2_t y0 = vmulq_n_f64(x0, b0);
                y0 = vfmaq_n_f64(y0, x1, b1);
                y0 = vfmaq_n_f64(y0, x2, b2);
                y0 = vfmsq_n_f64(y0, y1, a1);
                y0 = vfmsq_n_f64(y0, y2, a2);
                x2 = x1;
                x1 = x0;
                y2 = y1;
                y1 = y0;
                pxL[i] = vgetq_lane_f64(y0, 0);
                pxR[i] = vgetq_lane_f64(y0, 1);
            }
            stL[0] = vgetq_lane_f64(x2, 0);
            stL[1] = vgetq_lane_f64(x1, 0);
            stL[2] = vgetq_lane_f64(y2, 0);
            stL[3] = vgetq_lane_f64(y1, 0);
            if (!std::isfinite(stL[2]) || !std::isfinite(stL[3])) {
                stL[0] = stL[1] = stL[2] = stL[3] = 0.0;
            }
            stR[0] = vgetq_lane_f64(x2, 1);
            stR[1] = vgetq_lane_f64(x1, 1);
            stR[2] = vgetq_lane_f64(y2, 1);
            stR[3] = vgetq_lane_f64(y1, 1);
            if (!std::isfinite(stR[2]) || !std::isfinite(stR[3])) {
                stR[0] = stR[1] = stR[2] = stR[3] = 0.0;
            }
        }
    }
}

} // namespace

void sosChannel(
    const double* coeffs,
    int nSections,
    double* state,
    double* x,
    int frames) {
    if (coeffs == nullptr || state == nullptr || x == nullptr || nSections <= 0 || frames <= 0) return;
    for (int offset = 0; offset < frames; offset += kSOSTileFrames) {
        const int n = std::min(kSOSTileFrames, frames - offset);
        double* px = x + offset;
        for (int s = 0; s < nSections; ++s) {
            const double* c = coeffs + s * 5;
            const double b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
            double* st = state + s * 4;
            double x2 = st[0], x1 = st[1], y2 = st[2], y1 = st[3];
            for (int i = 0; i < n; ++i) {
                const double x0 = px[i];
                double y0 = b0 * x0;
                y0 = std::fma(x1, b1, y0);
                y0 = std::fma(x2, b2, y0);
                y0 = std::fma(-y1, a1, y0);
                y0 = std::fma(-y2, a2, y0);
                x2 = x1;
                x1 = x0;
                y2 = y1;
                y1 = y0;
                px[i] = y0;
            }
            st[0] = x2;
            st[1] = x1;
            st[2] = y2;
            st[3] = y1;
            if (!std::isfinite(st[2]) || !std::isfinite(st[3])) {
                st[0] = st[1] = st[2] = st[3] = 0.0;
            }
        }
    }
}

void quantap_dsp_tone_eq_process_sos(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    if (coeffs == nullptr || stateL == nullptr || stateR == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (nSections <= 0 || frames <= 0) {
        return;
    }
    if (sosApart(left, frames, right, frames) && sosApart(stateL, nSections * 4, stateR, nSections * 4)) {
        sosStereoTiledNeon(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    // Serial fallback when buffers overlap.
    sosChannel(coeffs, nSections, stateL, left, frames);
    sosChannel(coeffs, nSections, stateR, right, frames);
}

void quantap_dsp_tone_eq_process_graphic_scalar(
    const double* ir,
    int taps,
    double* histL,
    double* histR,
    int* write,
    double* left,
    double* right,
    int frames) {
    if (ir == nullptr || histL == nullptr || histR == nullptr || write == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (taps <= 0 || frames <= 0) {
        return;
    }
    int w = *write;
    if (w < 0 || w >= taps) {
        w = 0;
    }
    for (int i = 0; i < frames; ++i) {
        histL[w] = left[i];
        histR[w] = right[i];
        float64x2_t acc = vdupq_n_f64(0.0);
        int j = w;
        for (int t = 0; t < taps; ++t) {
            const float64x2_t h = {histL[j], histR[j]};
            acc = vaddq_f64(acc, vmulq_n_f64(h, ir[t]));
            if (j == 0) {
                j = taps - 1;
            } else {
                --j;
            }
        }
        left[i] = vgetq_lane_f64(acc, 0);
        right[i] = vgetq_lane_f64(acc, 1);
        ++w;
        if (w == taps) {
            w = 0;
        }
    }
    *write = w;
}

void quantap_dsp_tone_eq_process_graphic(
    const double* ir,
    int taps,
    double* hist,
    double* work,
    double* x,
    int frames) {
    if (ir == nullptr || x == nullptr || frames <= 0 || taps <= 0) {
        return;
    }
    if (taps == 1) {
        const double g = ir[0];
        vDSP_vsmulD(x, 1, &g, x, 1, static_cast<vDSP_Length>(frames));
        return;
    }
    if (hist == nullptr || work == nullptr) {
        return;
    }
    const int histN = taps - 1;
    std::memcpy(work, hist, static_cast<size_t>(histN) * sizeof(double));
    std::memcpy(work + histN, x, static_cast<size_t>(frames) * sizeof(double));
    // Split impulses > 44.1/48 length into pieces and sum (`work` holds `frames` doubles after input window).
    const int direct = quantap_tone_graphic_tap_count();
    if (direct > 0 && taps > direct) {
        double* acc = work + histN + frames;
        int offset = 0;
        bool first = true;
        while (offset < taps) {
            const int seg = std::min(direct, taps - offset);
            const double* signal = work + (histN - (offset + seg - 1));
            double* dest = first ? x : acc;
            vDSP_convD(
                signal,
                1,
                ir + offset + seg - 1,
                -1,
                dest,
                1,
                static_cast<vDSP_Length>(frames),
                static_cast<vDSP_Length>(seg));
            if (!first) {
                vDSP_vaddD(x, 1, acc, 1, x, 1, static_cast<vDSP_Length>(frames));
            }
            first = false;
            offset += seg;
        }
    } else {
        // Stride −1 on the last tap: C[n] = sum_p A[n+p] * h[P-1-p] = convolution.
        vDSP_convD(
            work,
            1,
            ir + taps - 1,
            -1,
            x,
            1,
            static_cast<vDSP_Length>(frames),
            static_cast<vDSP_Length>(taps));
    }
    std::memcpy(hist, work + frames, static_cast<size_t>(histN) * sizeof(double));
}
