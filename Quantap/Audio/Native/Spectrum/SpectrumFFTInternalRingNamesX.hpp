#pragma once

#include "AudioDeadlineShared.h"
#include "QuantapAtomic.h"
#include "SpectrumFFT.h"
#include "SpectrumFFTRing.h"

namespace quantapSpectrumRingDetail {

inline int spectrumRingCopyEndingImpl(
    const QuantapSpectrumRing* ring, uint64_t end, float* dest, int maxFrames,
    int stride, int phase, double* outSampleRate, uint64_t* outSeq) {
    if (ring == nullptr || dest == nullptr) {
        if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
        if (outSeq) *outSeq = 0;
        return 0;
    }
    const int cap = ring->capacity;
    const uint32_t* src = ring->samples.data();
    const int step = std::max(stride, 1);
    for (int attempt = 0; attempt < QuantapSpectrumRing::kSeqlockAttempts; ++attempt) {
        const uint32_t before = quantap_atomic_load32(&ring->seq);
        if (!spectrumSeqlockIsStable(before)) continue;
        if (spectrumRingClearPending(ring)) {
            if (spectrumSeqlockAccept(before, quantap_atomic_load32(&ring->seq))) {
                if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
                if (outSeq) *outSeq = 0;
                return 0;
            }
            continue;
        }
        const int writeIdx = static_cast<int>(quantap_atomic_load32(&ring->writeIndex));
        const int filled = static_cast<int>(quantap_atomic_load32(&ring->filled));
        const uint64_t written = quantap_atomic_load64(&ring->framesWritten);
        const uint64_t rBits = quantap_atomic_load64(&ring->rateBits);
        double sampleRate = kPCMMinRate;
        std::memcpy(&sampleRate, &rBits, sizeof(double));
        const double rate = step == 1 ? sampleRate : (sampleRate / static_cast<double>(step));
        // Keep the oldest full window still stored instead of jumping to the write head, so the hop stays continuous and on the same moment the other rings can still show.
        uint64_t cursor = end;
        if (written == 0 || end > written) {
            cursor = written;
        } else if (cap > 0 && (written - end) >= static_cast<uint64_t>(cap)) {
            const int window = maxFrames > 0 ? maxFrames : 1;
            const int keep = window < cap ? window : cap;
            cursor = written - static_cast<uint64_t>(cap) + static_cast<uint64_t>(keep);
            if (cursor == 0 || cursor > written) cursor = written;
        }
        if (step > 1) {
            const uint64_t mis = cursor % static_cast<uint64_t>(step);
            if (mis != 0 && cursor >= mis) cursor -= mis;
        }
        const int lag = static_cast<int>(written - cursor);
        const int have = std::max(filled - lag, 0);
        const int n = std::min(std::max(maxFrames, 0), have / step);
        if (n > 0) {
            const int endPos = (writeIdx - lag + cap) % cap;
            const int start = (endPos - n * step + cap) % cap;
            const int pick = std::min(std::max(phase, 0), step - 1);
            if (step == 1) {
                const int first = std::min(n, cap - start);
                spectrumAtomicReadSamples(
                    dest,
                    src + static_cast<size_t>(start) * 2,
                    static_cast<size_t>(first) * 2);
                if (first < n) {
                    spectrumAtomicReadSamples(
                        dest + static_cast<size_t>(first) * 2,
                        src,
                        static_cast<size_t>(n - first) * 2);
                }
            } else {
                for (int i = 0; i < n; ++i) {
                    const int pos = (start + i * step + pick) % cap;
                    spectrumAtomicReadSamples(dest + i * 2, src + pos * 2, 2);
                }
            }
        }
        quantap_seqlock_read_fence();
        const uint32_t after = quantap_atomic_load32(&ring->seq);
        if (spectrumSeqlockAccept(before, after)) {
            if (outSampleRate) *outSampleRate = rate;
            if (outSeq) *outSeq = cursor;
            return n;
        }
    }
    if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
    if (outSeq) *outSeq = 0;
    return 0;
}

inline int spectrumRingCopyLatestImpl(
    const QuantapSpectrumRing* ring, float* dest, int maxFrames,
    double* outSampleRate, uint64_t* outSeq) {
    return spectrumRingCopyEndingImpl(
        ring, UINT64_MAX, dest, maxFrames, 1, 0, outSampleRate, outSeq);
}

inline int spectrumBlockAverageDecimateImpl(
    const float* source, int sourceFrames, int stride, float* dest, int maxFrames) {
    if (source == nullptr || dest == nullptr) return 0;
    const int step = std::max(stride, 1);
    const int out = std::min(std::max(maxFrames, 0), std::max(sourceFrames, 0) / step);
    if (out <= 0) return 0;
    const float inv = 1.0f / static_cast<float>(step);
    for (int i = 0; i < out; ++i) {
        const int base = i * step;
        float32x2_t sum = vdup_n_f32(0.0f);
        for (int j = 0; j < step; ++j) {
            sum = vadd_f32(sum, vld1_f32(source + (base + j) * 2));
        }
        vst1_f32(dest + i * 2, vmul_n_f32(sum, inv));
    }
    return out;
}

struct SpectrumAxisEnds {
    double lo;
    double hi;
};

/// Shared ends for the log axis and its inverse. Non-finite or non-positive
/// `fMin` is the literal 20 Hz. `fMax` that is not above `lo` becomes `lo * 2`.
inline SpectrumAxisEnds spectrumAxisLoHi(double fMin, double fMax) {
    SpectrumAxisEnds ends;
    ends.lo = (std::isfinite(fMin) && fMin > 0.0) ? fMin : 20.0;
    ends.hi = (std::isfinite(fMax) && fMax > ends.lo) ? fMax : ends.lo * 2.0;
    return ends;
}

inline double spectrumAxisT(double hz, double fMin, double fMax) {
    const SpectrumAxisEnds ends = spectrumAxisLoHi(fMin, fMax);
    const double f = (std::isfinite(hz) && hz > 0.0) ? hz : ends.lo;
    const double clamped = std::min(ends.hi, std::max(ends.lo, f));
    return std::log(clamped / ends.lo) / std::log(ends.hi / ends.lo);
}

inline double spectrumAxisHz(double t, double fMin, double fMax) {
    const SpectrumAxisEnds ends = spectrumAxisLoHi(fMin, fMax);
    const double x = std::isfinite(t) ? std::min(1.0, std::max(0.0, t)) : 0.0;
    return ends.lo * std::pow(ends.hi / ends.lo, x);
}

inline void spectrumTraceBuildColumnMapImpl(
    int binCount, int fftSize, int pixels, double sampleRate,
    double fMin, double fMax, int32_t* outColumns) {
    if (outColumns == nullptr || binCount <= 0) return;
    if (pixels <= 0 || fftSize <= 0 || !(sampleRate >= kPCMMinRate) || binCount <= 1) {
        for (int k = 0; k < binCount; ++k) outColumns[k] = -1;
        return;
    }
    const SpectrumAxisEnds ends = spectrumAxisLoHi(fMin, fMax);
    const double invLo = 1.0 / ends.lo;
    const double invLogSpan = 1.0 / std::log(ends.hi * invLo);
    const double pixScale = static_cast<double>(pixels) * invLogSpan;
    const double invFFT = sampleRate / static_cast<double>(fftSize);
    for (int k = 0; k < binCount; ++k) {
        const double hz = static_cast<double>(k) * invFFT;
        if (!std::isfinite(hz) || hz < fMin || hz > fMax) {
            outColumns[k] = -1;
            continue;
        }
        const double f = hz > 0.0 ? hz : ends.lo;
        const double clamped = std::min(ends.hi, std::max(ends.lo, f));
        const int col = static_cast<int>(std::log(clamped * invLo) * pixScale);
        outColumns[k] = static_cast<int32_t>(std::min(pixels - 1, std::max(0, col)));
    }
}

inline double spectrumHermite(
    double p, double x0, double y0, double m0, double x1, double y1, double m1) {
    const double dx = x1 - x0;
    if (!(dx > 0.0)) return y0;
    const double t = (p - x0) / dx, t2 = t * t, t3 = t2 * t;
    const double y = (2.0 * t3 - 3.0 * t2 + 1.0) * y0 + (t3 - 2.0 * t2 + t) * dx * m0 + (-2.0 * t3 + 3.0 * t2) * y1 + (t3 - t2) * dx * m1;
    return std::isfinite(y) ? y : (y0 + (y1 - y0) * t);
}

struct SpectrumTraceScratch {
    std::vector<double> column;
    std::vector<double> xs;
    std::vector<double> ys;
    std::vector<double> delta;
    std::vector<double> slope;
};

inline int spectrumTraceCurveSamplesImpl(
    const float* bins, const int32_t* columns, int binCount, int pixels,
    double floorDb, double* outT, double* outDb, int maxSamples, int holdToPlotEdge) {
    if (bins == nullptr || columns == nullptr || outT == nullptr || outDb == nullptr || pixels <= 0 || binCount <= 1 || maxSamples <= 0) return 0;
    const int holdLeft = holdToPlotEdge == quantapSpectrumTraceHoldBoth ||
                         holdToPlotEdge == quantapSpectrumTraceHoldLeft;
    const int holdRight = holdToPlotEdge == quantapSpectrumTraceHoldBoth;
    thread_local SpectrumTraceScratch s;
    const double nanVal = std::numeric_limits<double>::quiet_NaN();
    s.column.assign(static_cast<size_t>(pixels), nanVal);
    double* colData = s.column.data();
    for (int k = 0; k < binCount; ++k) {
        const int x = static_cast<int>(columns[k]);
        if (static_cast<unsigned>(x) >= static_cast<unsigned>(pixels)) continue;
        const float bf = bins[k];
        if (!std::isfinite(bf)) continue;
        const double db = static_cast<double>(bf);
        const double cur = colData[x];
        if (!(cur == cur) || db > cur) {
            colData[x] = db;
        }
    }
    s.xs.clear();
    s.ys.clear();
    s.xs.reserve(static_cast<size_t>(pixels) + 2);
    s.ys.reserve(static_cast<size_t>(pixels) + 2);
    bool haveFirst = false;
    for (int x = 0; x < pixels; ++x) {
        const double v = colData[x];
        if (std::isfinite(v)) {
            if (!haveFirst) {
                haveFirst = true;
                if (holdLeft != 0 && x > 0) {
                    s.xs.push_back(0.0);
                    s.ys.push_back(v);
                }
            }
            s.xs.push_back(static_cast<double>(x));
            s.ys.push_back(v);
        }
    }
    if (s.xs.empty()) return 0;
    if (holdRight != 0 && s.xs.back() < static_cast<double>(pixels - 1)) {
        s.xs.push_back(static_cast<double>(pixels - 1));
        s.ys.push_back(s.ys.back());
    }
    const size_t n = s.xs.size();
    const double* xs = s.xs.data();
    const double* ys = s.ys.data();
    int written = 0;
    const double invPixels = 1.0 / static_cast<double>(pixels);
    if (n == 1) {
        outT[0] = (holdLeft != 0 && xs[0] == 0.0) ? 0.0 : (xs[0] + 0.5) * invPixels;
        outDb[0] = ys[0];
        written = 1;
    } else {
        s.delta.assign(n - 1, 0.0);
        double* delta = s.delta.data();
        for (size_t i = 0; i < n - 1; ++i) {
            const double dx = xs[i + 1] - xs[i];
            delta[i] = (dx == 0.0) ? 0.0 : (ys[i + 1] - ys[i]) / dx;
        }
        s.slope.assign(n, 0.0);
        double* slope = s.slope.data();
        slope[0] = delta[0];
        slope[n - 1] = delta[n - 2];
        for (size_t i = 1; i + 1 < n; ++i) {
            if (delta[i - 1] == 0.0 || delta[i] == 0.0 || (delta[i - 1] > 0.0) != (delta[i] > 0.0)) {
                slope[i] = 0.0;
            } else {
                slope[i] = (delta[i - 1] + delta[i]) * 0.5;
            }
        }
        for (size_t i = 0; i < n - 1; ++i) {
            if (delta[i] == 0.0) {
                slope[i] = 0.0;
                slope[i + 1] = 0.0;
                continue;
            }
            const double a = slope[i] / delta[i], b = slope[i + 1] / delta[i];
            const double h = a * a + b * b;
            if (h > 9.0) {
                const double tau = 3.0 / std::sqrt(h);
                slope[i] = tau * a * delta[i];
                slope[i + 1] = tau * b * delta[i];
            }
        }
        for (size_t i = 0; i < n - 1; ++i) {
            const double x0 = xs[i], x1 = xs[i + 1], y0 = ys[i], y1 = ys[i + 1];
            const int start = (i == 0) ? static_cast<int>(x0) : static_cast<int>(x0) + 1;
            const int end = static_cast<int>(x1);
            for (int p = start; p <= end && written < maxSamples; ++p) {
                double db = (p == static_cast<int>(x0))
                                ? y0
                                : ((p == end) ? y1 : spectrumHermite(static_cast<double>(p), x0, y0, slope[i], x1, y1, slope[i + 1]));
                const int onLeftEdge = (i == 0 && p == 0 && holdLeft != 0 && xs[0] == 0.0) ? 1 : 0;
                outT[written] = onLeftEdge != 0 ? 0.0 : (static_cast<double>(p) + 0.5) * invPixels;
                outDb[written] = db;
                ++written;
            }
        }
    }
    while (written > 0) {
        const double db = outDb[written - 1];
        if (std::isfinite(db) && db > floorDb) break;
        --written;
    }
    return written;
}
} // namespace quantapSpectrumRingDetail
