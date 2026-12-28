#include "DSPBlockInternal.hpp"
#include "MeterSyntheticBridge.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace {

constexpr uint32_t meterWindowCap() {
    return static_cast<uint32_t>(QuantapDSPRun::kMeterWindowCap);
}

void dspMeterPush(QuantapDSPRun* run, float l, float r) {
    const uint32_t w = run->meterWrite.load(std::memory_order_relaxed);
    const uint32_t rd = run->meterRead.load(std::memory_order_acquire);
    if (w - rd >= meterWindowCap()) return;
    run->meterWindows[w % meterWindowCap()] = QuantapDSPRun::MeterWindow{l, r};
    run->meterWrite.store(w + 1, std::memory_order_release);
}

int dspMeterWindowFrames(double sampleRate) {
    const double hz = quantap_spectrum_pump_cadence_hz();
    const double cadence = hz > 1.0 ? hz : 120.0;
    if (!(sampleRate > 0.0)) return 0;
    const int frames = static_cast<int>(std::llround(sampleRate / cadence));
    return frames > 0 ? frames : 1;
}

float dspMeterAbs(double x) {
    if (!std::isfinite(x)) return 0.0f;
    const double mag = std::fabs(x);
    return mag > 0.0 ? static_cast<float>(mag) : 0.0f;
}

float dspMeterPeakPlanarD(const double* data, int n) {
    double mag = 0.0;
    vDSP_maxmgvD(data, 1, &mag, static_cast<vDSP_Length>(n));
    if (std::isfinite(mag)) return mag > 0.0 ? static_cast<float>(mag) : 0.0f;
    float peak = 0.0f;
    for (int i = 0; i < n; ++i) peak = std::max(peak, dspMeterAbs(data[i]));
    return peak;
}

float dspMeterPeakStridedF(const float* data, int n) {
    float mag = 0.0f;
    vDSP_maxmgv(data, 2, &mag, static_cast<vDSP_Length>(n));
    if (std::isfinite(mag)) return mag > 0.0f ? mag : 0.0f;
    float peak = 0.0f;
    for (int i = 0; i < n; ++i) peak = std::max(peak, dspMeterAbs(data[i * 2]));
    return peak;
}

} // namespace

int dspRunMeterPop(QuantapDSPRun* run, float* l, float* r) {
    if (run->meterWindowsLive.load(std::memory_order_acquire) == 0) return 0;
    const uint32_t epoch = run->meterEpoch.load(std::memory_order_acquire);
    uint32_t rd = run->meterRead.load(std::memory_order_relaxed);
    const uint32_t wr = run->meterWrite.load(std::memory_order_acquire);
    if (epoch != run->meterSeenEpoch) {
        run->meterSeenEpoch = epoch;
        run->meterRead.store(wr, std::memory_order_release);
        return 0;
    }
    if (rd == wr) return 0;
    const QuantapDSPRun::MeterWindow sample = run->meterWindows[rd % meterWindowCap()];
    run->meterRead.store(rd + 1, std::memory_order_release);
    if (l) *l = sample.l;
    if (r) *r = sample.r;
    return 1;
}

void dspRunClearMeterWindows(QuantapDSPRun* run) {
    if (run == nullptr) return;
    run->meterWindowsLive.store(0, std::memory_order_relaxed);
    run->meterHoldL.store(0.0f, std::memory_order_relaxed);
    run->meterHoldR.store(0.0f, std::memory_order_relaxed);
    run->meterEpoch.fetch_add(1, std::memory_order_release);
}

void quantap_dsp_run_enqueue_meter_windows(
    QuantapDSPRun* run, const double* left, const double* right, int frames, double sampleRate) {
    if (run == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    const int window = dspMeterWindowFrames(sampleRate);
    if (window <= 0) return;
    for (int at = 0; at < frames; at += window) {
        const int n = std::min(window, frames - at);
        dspMeterPush(run, dspMeterPeakPlanarD(left + at, n), dspMeterPeakPlanarD(right + at, n));
    }
    run->meterWindowsLive.store(1, std::memory_order_release);
}

void quantap_dsp_run_enqueue_meter_windows_interleaved(
    QuantapDSPRun* run, const float* interleaved, int frames, double sampleRate) {
    if (run == nullptr || interleaved == nullptr || frames <= 0) return;
    const int window = dspMeterWindowFrames(sampleRate);
    if (window <= 0) return;
    for (int at = 0; at < frames; at += window) {
        const int n = std::min(window, frames - at);
        dspMeterPush(
            run,
            dspMeterPeakStridedF(interleaved + at * 2, n),
            dspMeterPeakStridedF(interleaved + at * 2 + 1, n));
    }
    run->meterWindowsLive.store(1, std::memory_order_release);
}
