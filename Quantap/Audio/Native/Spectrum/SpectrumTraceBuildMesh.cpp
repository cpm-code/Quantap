#include "SpectrumTraceBuildInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "HostDiagPresentationBridge.h"
#include "SpectrumFFTRing.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include "SpectrumPresentClock.hpp"
#include <arm_neon.h>
#include <cstdint>

#pragma clang fp contract(off)

// Trace geometry: bins → per-column curve samples → fill strips and stroke quads (y down from ceiling).

namespace quantapSpectrumTrace {

namespace {

constexpr int kColumnMapsKept = 16;
/// Tail trim level for curve samples (`SpectrumMode.floorDb`).
constexpr double kCurveFloorDb = -120.0;

struct Mesh {
    double width;
    double height;
    double floorDb;
    double ceilDb;
    double scale;
    double half;
};

void rgbaOf(int colorID, float out[4]) {
    const QuantapRGBA c = quantap_spectrum_gpu_color(colorID);
    out[0] = c.r;
    out[1] = c.g;
    out[2] = c.b;
    out[3] = c.a;
}

Placed placed(double t, double db, const Mesh& m) {
    const double span = maxOf(m.ceilDb - m.floorDb, 1);
    double clamped = db;
    if (!std::isfinite(clamped)) clamped = m.floorDb;
    clamped = minOf(m.ceilDb, maxOf(m.floorDb, clamped));
    const double x = (std::isfinite(t) ? minOf(1, maxOf(0, t)) : 0) * maxOf(m.width, 0);
    const double y = (1 - (clamped - m.floorDb) / span) * maxOf(m.height, 0);
    return {static_cast<float>(x * m.scale), static_cast<float>(y * m.scale)};
}

/// Stroke quad from sample `i` to `i + 1` (two triangles); nothing for a zero-length segment.
void strokeQuad(const Placed* pts, int i, const Mesh& m, const float rgba[4], VertexWriter& w) {
    const Placed a = pts[i];
    const Placed b = pts[i + 1];
    const float64x2_t d = {static_cast<double>(b.x - a.x), static_cast<double>(b.y - a.y)};
    const float64x2_t d2 = vmulq_f64(d, d);
    const double lenSq = vgetq_lane_f64(d2, 0) + vgetq_lane_f64(d2, 1);
    const double len = vgetq_lane_f64(vsqrtq_f64(vdupq_n_f64(lenSq)), 0);
    if (!(len > 0)) return;
    const float64x2_t n = vmulq_n_f64(float64x2_t{-vgetq_lane_f64(d, 1), vgetq_lane_f64(d, 0)}, m.half / len);
    const float nx = static_cast<float>(vgetq_lane_f64(n, 0));
    const float ny = static_cast<float>(vgetq_lane_f64(n, 1));
    w.push(a.x + nx, a.y + ny, rgba);
    w.push(a.x - nx, a.y - ny, rgba);
    w.push(b.x + nx, b.y + ny, rgba);
    w.push(a.x - nx, a.y - ny, rgba);
    w.push(b.x - nx, b.y - ny, rgba);
    w.push(b.x + nx, b.y + ny, rgba);
}

bool finitePair(const double* db, int i) { return std::isfinite(db[i]) && std::isfinite(db[i + 1]); }

/// Written as positive tests so NaN sizes skip the lane, like the Swift guards.
bool drawable(const Mesh& m) { return m.width > 1 && m.height > 1 && m.scale > 0; }

bool strokable(const Mesh& m) { return drawable(m) && m.half > 0; }

void fillStrip(const Placed* pts, const double* db, int n, const Mesh& m, const LaneDraw& lane, VertexWriter& w) {
    if (n <= 1 || !drawable(m)) return;
    float stroke[4];
    rgbaOf(lane.colorID, stroke);
    const QuantapRGBA f = quantap_spectrum_gpu_fill(stroke[0], stroke[1], stroke[2]);
    const float paint[4] = {f.r, f.g, f.b, f.a};
    const double span = maxOf(m.ceilDb - m.floorDb, 1);
    const double fillFloor = lane.fillFloorDb;
    const double clampedFill =
        minOf(m.ceilDb, maxOf(m.floorDb, std::isfinite(fillFloor) ? fillFloor : m.floorDb));
    const auto bottom = static_cast<float>((1 - (clampedFill - m.floorDb) / span) * maxOf(m.height, 0) * m.scale);
    for (int i = 0; i < n - 1; ++i) {
        if (!finitePair(db, i)) continue;
        const Placed a = pts[i];
        const Placed b = pts[i + 1];
        w.push(a.x, a.y, paint);
        w.push(a.x, bottom, paint);
        w.push(b.x, b.y, paint);
        w.push(a.x, bottom, paint);
        w.push(b.x, bottom, paint);
        w.push(b.x, b.y, paint);
    }
}

/// Signed lanes: quads sharing sign; below-zero uses `negativeColorID` (`negativePass` draws first).
void signedStroke(
    const Placed* pts, const double* db, int n, const Mesh& m, const LaneDraw& lane, bool negativePass, VertexWriter& w) {
    float pos[4];
    float neg[4] = {0, 0, 0, 0};
    rgbaOf(lane.colorID, pos);
    if (lane.negativeColorID >= 0) rgbaOf(lane.negativeColorID, neg);
    for (int i = 0; i < n - 1; ++i) {
        const bool p0 = db[i] >= 0;
        const bool p1 = db[i + 1] >= 0;
        if (p0 != p1 || !finitePair(db, i)) continue;
        if (p0 ? !lane.positive : lane.negativeColorID < 0) continue;
        if (p0 == negativePass) continue;
        strokeQuad(pts, i, m, p0 ? pos : neg, w);
    }
}

} // namespace

const ColumnMap& columnMapFor(QuantapSpectrumTrace& trace, const LaneView& bins, const QuantapSpectrumTraceSettings& s) {
    const int fftSize = bins.fftSize >= 1 ? bins.fftSize : 1;
    auto& maps = trace.columns;
    for (size_t i = 0; i < maps.size(); ++i) {
        const ColumnMap& m = maps[i];
        if (m.binCount == bins.dbCount && m.fftSize == fftSize && m.pixels == s.pixels &&
            m.sampleRate == bins.sampleRate && m.fMin == s.fMin && m.fMax == s.fMax) {
            std::rotate(maps.begin(), maps.begin() + static_cast<std::ptrdiff_t>(i), maps.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            return maps[0];
        }
    }
    if (static_cast<int>(maps.size()) < kColumnMapsKept) maps.emplace_back();
    std::rotate(maps.begin(), maps.end() - 1, maps.end());
    ColumnMap& m = maps[0];
    m.binCount = bins.dbCount;
    m.fftSize = fftSize;
    m.pixels = s.pixels;
    m.sampleRate = bins.sampleRate;
    m.fMin = s.fMin;
    m.fMax = s.fMax;
    const bool builds = s.pixels > 0 && bins.sampleRate >= quantap_pcm_min_rate() && bins.dbCount > 1;
    m.column.resize(builds ? static_cast<size_t>(bins.dbCount) : 0);
    if (builds) {
        quantap_spectrum_trace_build_column_map(
            bins.dbCount, fftSize, s.pixels, bins.sampleRate, s.fMin, s.fMax, m.column.data());
    }
    return m;
}

QuantapSpectrumTraceLaneSpan emitLane(
    QuantapSpectrumTrace& trace, const LaneDraw& lane, const QuantapSpectrumTraceSettings& s, VertexWriter& w) {
    QuantapSpectrumTraceLaneSpan span{lane.colorID, 0, 0, 0};
    const int pixels = s.pixels;
    const ColumnMap& map = columnMapFor(trace, lane.bins, s);
    if (pixels <= 0 || static_cast<int>(map.column.size()) != lane.bins.dbCount) return span;
    trace.sampleT.resize(static_cast<size_t>(pixels));
    trace.sampleDb.resize(static_cast<size_t>(pixels));
    double* t = trace.sampleT.data();
    double* db = trace.sampleDb.data();
    const int n = quantap_spectrum_trace_curve_samples(
        lane.bins.db, map.column.data(), lane.bins.dbCount, pixels, kCurveFloorDb, t, db, pixels,
        quantap_spectrum_trace_hold_edges(lane.bins.sampleRate, s.fMax));
    if (n <= 0) return span;
    const Mesh m{s.plotWidth, s.plotHeight, lane.floorDb, lane.ceilDb, s.scale, 0.7 * s.scale};
    trace.placedPts.resize(static_cast<size_t>(n));
    Placed* pts = trace.placedPts.data();
    for (int i = 0; i < n; ++i) {
        pts[i] = placed(t[i], db[i], m);
    }
    const bool split = lane.isSigned || lane.negativeColorID >= 0 || !lane.positive;
    if (split) {
        if (n <= 1 || !strokable(m)) return span;
        int before = w.total;
        signedStroke(pts, db, n, m, lane, true, w);
        span.negativeCount = w.total - before;
        before = w.total;
        signedStroke(pts, db, n, m, lane, false, w);
        span.strokeCount = w.total - before;
        return span;
    }
    int before = w.total;
    if (lane.fill) fillStrip(pts, db, n, m, lane, w);
    span.fillCount = w.total - before;
    before = w.total;
    if (n > 1 && m.width > 1 && m.height > 1 && m.scale > 0 && m.half > 0) {
        float rgba[4];
        rgbaOf(lane.colorID, rgba);
        for (int i = 0; i < n - 1; ++i) {
            if (finitePair(db, i)) strokeQuad(pts, i, m, rgba, w);
        }
    }
    span.strokeCount = w.total - before;
    return span;
}

} // namespace quantapSpectrumTrace

namespace quantapSpectrumPresent {

double ballisticBlend(double perStep, double dtSeconds, double nominalHz) {
    if (!(perStep > 0.0)) {
        return 0.0;
    }
    if (perStep >= 1.0) {
        return 1.0;
    }
    if (!std::isfinite(dtSeconds) || !(dtSeconds > 0.0) || !(nominalHz > 0.0)) {
        return perStep;
    }
    const double steps = dtSeconds * nominalHz;
    return 1.0 - std::pow(1.0 - perStep, steps);
}

double binHz(int bin, double sampleRate, int fftSize) {
    if (bin < 0 || fftSize <= 0 || !std::isfinite(sampleRate) || !(sampleRate > 0.0)) {
        return 0.0;
    }
    return static_cast<double>(bin) * sampleRate / static_cast<double>(fftSize);
}

double FrameClock::stamp(double contentSeconds, double hostSeconds) {
    double next = hostSeconds - lateness;
    const bool hasContent = std::isfinite(contentSeconds) && contentSeconds > 0.0;
    if (hasContent && std::isfinite(hostSeconds)) {
        const double observed = hostSeconds - contentSeconds;
        const bool backwards = anchored && contentSeconds < lastContent;
        if (!anchored || backwards || std::fabs(observed - offset) > kReanchorSeconds) {
            offset = observed;
            anchored = true;
        } else if (observed < offset) {
            offset = observed;
        } else if (contentSeconds > lastContent) {
            const double creep = (contentSeconds - lastContent) * kOffsetRisePerSecond;
            offset += std::min(observed - offset, creep);
        }
        if (contentSeconds != lastContent || !(lastStamp > 0.0)) {
            next = contentSeconds + offset;
            lateness = std::max(0.0, hostSeconds - next);
        }
        lastContent = contentSeconds;
    }
    if (lastStamp > 0.0 && next < lastStamp + kMinStampStepSeconds) {
        next = lastStamp + kMinStampStepSeconds;
    }
    lastStamp = next;
    return next;
}

void FrameClock::reset() {
    *this = FrameClock{};
}

void Sampler::noteFrame(double stamp, double arrivalHost) {
    if (!std::isfinite(stamp) || !std::isfinite(arrivalHost)) {
        return;
    }
    if (hasFrame) {
        const double wait = std::max(0.0, arrivalHost - newestStamp);
        if (wait >= waitPeak) {
            waitPeak = wait;
            waitPeakAt = arrivalHost;
        } else if (arrivalHost - waitPeakAt > kLatencyHoldSeconds) {
            const double dt = std::max(0.0, arrivalHost - lastArrival);
            const double release = 1.0 - std::exp(-dt / kLatencyReleaseSeconds);
            waitPeak += (wait - waitPeak) * release;
        }
    }
    newestStamp = std::max(newestStamp, stamp);
    lastArrival = arrivalHost;
    hasFrame = true;
}

double Sampler::latency() const {
    return std::clamp(waitPeak + kLatencyMarginSeconds, kMinLatencySeconds, kMaxLatencySeconds);
}

double Sampler::tick(double targetHost) {
    if (!hasFrame || !std::isfinite(targetHost)) {
        return present;
    }
    const double desired = std::min(targetHost - latency(), newestStamp);
    if (!running) {
        present = desired;
        lastTarget = targetHost;
        running = true;
        return present;
    }
    const double dt = targetHost - lastTarget;
    if (!(dt > 0.0)) {
        return present;
    }
    lastTarget = targetHost;
    const double predicted = present + dt;
    const double error = (targetHost - latency()) - predicted;
    double next = predicted;
    if (std::fabs(error) > kResyncSeconds || dt > kResyncSeconds) {
        next = targetHost - latency();
    } else {
        const double limit = kMaxSlew * dt;
        next += std::clamp(error * dt / kSlewSeconds, -limit, limit);
    }
    next = std::min(next, newestStamp);
    present = std::max(present, next);
    return present;
}

void Sampler::reset() {
    *this = Sampler{};
}

Bracket bracketAt(const double* stamps, int count, double present) {
    Bracket out{};
    if (stamps == nullptr || count <= 0) {
        return out;
    }
    if (count == 1 || present <= stamps[0]) {
        out.older = 0;
        out.newer = 0;
        out.weight = 0.0f;
        return out;
    }
    if (present >= stamps[count - 1]) {
        out.older = count - 1;
        out.newer = count - 1;
        out.weight = 1.0f;
        return out;
    }
    int i = 0;
    while (i + 1 < count && stamps[i + 1] <= present) {
        ++i;
    }
    out.older = i;
    out.newer = i + 1;
    const double span = stamps[i + 1] - stamps[i];
    if (!(span > 0.0) || span > kMaxBridgeSeconds) {
        out.weight = 1.0f;
        return out;
    }
    const double w = (present - stamps[i]) / span;
    out.weight = static_cast<float>(std::clamp(w, 0.0, 1.0));
    return out;
}

// A short read must match the prefix of a wide read. NEON does a separate
// multiply and add; leave the scalar tail uncontracted so it rounds the same.
#pragma clang fp contract(off)
void lerpBins(const float* older, const float* newer, int count, float weight, float* out) {
    if (older == nullptr || newer == nullptr || out == nullptr || count <= 0) {
        return;
    }
    const float w = std::clamp(weight, 0.0f, 1.0f);
    const float32x4_t vw = vdupq_n_f32(w);
    const uint32x4_t expMask = vdupq_n_u32(0x7F800000u);
    int k = 0;
    for (; k + 4 <= count; k += 4) {
        const float32x4_t va = vld1q_f32(older + k);
        const float32x4_t vb = vld1q_f32(newer + k);
        const uint32x4_t bad = vorrq_u32(
            vceqq_u32(vandq_u32(vreinterpretq_u32_f32(va), expMask), expMask),
            vceqq_u32(vandq_u32(vreinterpretq_u32_f32(vb), expMask), expMask));
        const float32x4_t interp = vaddq_f32(va, vmulq_f32(vsubq_f32(vb, va), vw));
        const float32x4_t fallback = w < 0.5f ? va : vb;
        vst1q_f32(out + k, vbslq_f32(bad, fallback, interp));
    }
    for (; k < count; ++k) {
        const float a = older[k];
        const float b = newer[k];
        if (std::isfinite(a) && std::isfinite(b)) {
            out[k] = a + (b - a) * w;
        } else {
            out[k] = w < 0.5f ? a : b;
        }
    }
}
#pragma clang fp contract(on)

} // namespace quantapSpectrumPresent
