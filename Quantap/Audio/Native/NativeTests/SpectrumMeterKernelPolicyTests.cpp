#include "NativeTestAssert.hpp"
#include "SpectrumFFTInternal.h"
#include "SpectrumFFT.h"
#include "SpectrumFFTRing.h"
#include "SpectrumPolicyBridge.h"
#include "SpectrumSharedBufferBridge.h"
#include <cmath>
#include <numbers>
#include <vector>
#include "HostDiagPresentationBridge.h"
#include "SpectrumTraceBuild.h"

namespace sub_0 {
namespace {

constexpr double kRate = kPCMRate48000;
constexpr double kRMSTauSeconds = 0.3;

double ampDb(double amp) {
    return 20.0 * std::log10(amp);
}

std::vector<float> stereoSine(int frames, double hz, double amp, double phase) {
    std::vector<float> out(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const auto s = float(amp * std::sin(2.0 * std::numbers::pi * hz * double(i) / kRate + phase));
        out[size_t(i) * 2] = s;
        out[size_t(i) * 2 + 1] = s;
    }
    return out;
}

double samplePeakAbs(const std::vector<float>& interleaved) {
    double peak = 0.0;
    for (float s : interleaved) {
        if (!std::isfinite(s)) {
            continue;
        }
        peak = std::max(peak, double(std::fabs(s)));
    }
    return peak;
}

QuantapSpectrumMeterAccum pushAndCopy(QuantapSpectrumMeterKernel* meter, const std::vector<float>& interleaved) {
    quantap_spectrum_meter_kernel_push(
        meter, interleaved.data(), int(interleaved.size() / 2), kRate, kRMSTauSeconds, 0);
    QuantapSpectrumMeterAccum accum{};
    quantap_spectrum_meter_kernel_copy(meter, &accum);
    return accum;
}

QuantapSpectrumMeterKernel* openMeter() {
    QuantapSpectrumMeterKernel* meter = quantap_spectrum_meter_create();
    QUANTAP_NATIVE_EXPECT(meter != nullptr);
    if (meter != nullptr) {
        quantap_spectrum_meter_kernel_set_rate(meter, kRate);
        quantap_spectrum_meter_kernel_reset(meter);
    }
    return meter;
}

void testFullScaleSineRMSIsMinusThree() {
    QuantapSpectrumMeterKernel* meter = openMeter();
    if (meter == nullptr) {
        return;
    }
    const auto sine = stereoSine(kPCMRate48000, 1000.0, 1.0, 0.0);
    const QuantapSpectrumMeterAccum m = pushAndCopy(meter, sine);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(10.0 * std::log10(m.rmsMeanSq), -3.01, 0.8);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(ampDb(samplePeakAbs(sine)), 0.0, 0.2);
    QUANTAP_NATIVE_EXPECT(ampDb(m.truePeakAbs) > -0.5);
    quantap_spectrum_meter_kernel_destroy(meter);
}

void testTruePeakSeesTheInterSamplePeak() {
    QuantapSpectrumMeterKernel* meter = openMeter();
    if (meter == nullptr) {
        return;
    }
    // fs/4 at 45°: every sample sits at ±0.707, the analog peak is 1.0.
    const auto sine = stereoSine(4096, kRate / 4.0, 1.0, std::numbers::pi / 4.0);
    const QuantapSpectrumMeterAccum m = pushAndCopy(meter, sine);
    const double samplePeak = samplePeakAbs(sine);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(ampDb(samplePeak), -3.01, 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(ampDb(m.truePeakAbs), 0.0, 0.35);
    QUANTAP_NATIVE_EXPECT(m.clipCount == 0);
    QUANTAP_NATIVE_EXPECT(ampDb(m.truePeakAbs) > ampDb(samplePeak) + 2.5);

    // Reset clears the interpolator history: silence after reset reads no true peak.
    quantap_spectrum_meter_kernel_reset(meter);
    const QuantapSpectrumMeterAccum z = pushAndCopy(meter, std::vector<float>(64 * 2, 0.0f));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(ampDb(z.truePeakAbs)));
    quantap_spectrum_meter_kernel_destroy(meter);
}

void testAmpToDbEdges() {
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_amp_to_db(0.0)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_amp_to_db(-1.0)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_amp_to_db(NAN)));
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_spectrum_amp_to_db(1.0), 0.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_spectrum_amp_to_db(0.5), -6.02, 0.05);
}

void testPeakHzFindsTheLoudBin() {
    constexpr int fftSize = 32768;
    constexpr double rate = kPCMRate44100;
    std::vector<float> bins(size_t(fftSize / 2 + 1), -120.0f);
    const double binHz = rate / double(fftSize);
    const auto spike = size_t(std::llround(1000.0 / binHz));
    bins[spike] = 0.0f;
    const double hz = quantap_spectrum_peak_hz(bins.data(), int(bins.size()), rate, fftSize);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(hz, 1000.0, binHz * 1.5);
}

void testLUFSGatedCacheAndVectorizedSmoothBlend() {
    QuantapSpectrumMeterKernel* meter = openMeter();
    if (meter == nullptr) {
        return;
    }
    // 500 ms silent -> lufsBlockCount >= 2, passed == 0 -> cached gate -1.
    const QuantapSpectrumMeterAccum quiet1 = pushAndCopy(meter, std::vector<float>(24000 * 2, 0.0f));
    QuantapSpectrumMeterAccum quiet2{};
    quantap_spectrum_meter_kernel_copy(meter, &quiet2);
    QUANTAP_NATIVE_EXPECT_EQ(quiet1.lufsGate, -1);
    QUANTAP_NATIVE_EXPECT_EQ(quiet2.lufsGate, -1);

    // 600 ms full-scale sine -> invalidates cache and computes gated LUFS > 0, then caches it.
    const QuantapSpectrumMeterAccum loud1 = pushAndCopy(meter, stereoSine(28800, 1000.0, 0.5, 0.0));
    QuantapSpectrumMeterAccum loud2{};
    quantap_spectrum_meter_kernel_copy(meter, &loud2);
    QUANTAP_NATIVE_EXPECT_EQ(loud1.lufsGate, 1);
    QUANTAP_NATIVE_EXPECT_EQ(loud2.lufsGate, 1);
    QUANTAP_NATIVE_EXPECT_DBL(loud1.lufsGatedMs, loud2.lufsGatedMs);
    QUANTAP_NATIVE_EXPECT(loud2.lufsGatedMs > 0.0);

    quantap_spectrum_meter_kernel_reset(meter);
    QuantapSpectrumMeterAccum afterReset{};
    quantap_spectrum_meter_kernel_copy(meter, &afterReset);
    QUANTAP_NATIVE_EXPECT_EQ(afterReset.lufsGate, 0);
    quantap_spectrum_meter_kernel_destroy(meter);

    // Exercise vectorized blend_average (EMA + infinite) and smooth_into on odd bin count.
    double mag[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    double slot[9] = {};
    int has = 0;
    int count = 0;
    quantap_spectrum_fft_blend_average(mag, slot, 9, &has, &count, 0, 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(has, 1);
    for (int i = 0; i < 9; ++i) mag[i] = 0.0;
    quantap_spectrum_fft_blend_average(mag, slot, 9, &has, &count, 0, 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(mag[8], 4.5);
    quantap_spectrum_fft_blend_average(mag, slot, 9, &has, &count, 1, 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(count, 2);

    QuantapSpectrumFFTKernel* fft = quantap_spectrum_fft_create();
    if (fft != nullptr) {
        quantap_spectrum_fft_kernel_set_size(fft, 64, quantapSpectrumFFTWindowHann);
        quantap_spectrum_fft_kernel_prepare_paint(fft, 33, kPCMRate48000, 64, 1.0 / 3.0, 3.0);
        std::vector<double> smIn(33, 0.25);
        std::vector<double> smOut(33, 0.0);
        quantap_spectrum_fft_kernel_smooth_into(fft, smIn.data(), 33, smOut.data());
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(smOut[16], 0.25, 1e-12);
        float painted[33]{};
        quantap_spectrum_fft_kernel_paint_grid_db(fft, smOut.data(), 33, -120.0, 16, painted);
        QUANTAP_NATIVE_EXPECT(std::isfinite(painted[16]));
        quantap_spectrum_fft_kernel_destroy(fft);
    }
}

void testPeakHzAt88200UsesHopFFTSizeNotStale32768() {
    const QuantapSpectrumUsagePlan plan = quantap_spectrum_usage_resolve(88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.live, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.fftSize, 65536);
    QUANTAP_NATIVE_EXPECT(plan.fftSize != 32768);

    const int hopFFT = plan.fftSize;
    const int binCount = hopFFT / 2 + 1;
    // Same rule snapshotMeters / fillPumpAnalyserIn use: hop bins imply FFT size.
    QUANTAP_NATIVE_EXPECT_EQ((binCount - 1) * 2, hopFFT);

    QuantapSpectrumHopState* hop = quantap_spectrum_hop_create();
    QUANTAP_NATIVE_EXPECT(hop != nullptr);
    if (hop == nullptr) {
        return;
    }
    quantap_spectrum_hop_state_rebuild(hop, hopFFT, -120.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_state_bin_count(hop), binCount);
    const int snapshotFFT =
        quantap_spectrum_hop_state_bin_count(hop) > 1
            ? (quantap_spectrum_hop_state_bin_count(hop) - 1) * 2
            : 0;
    QUANTAP_NATIVE_EXPECT_EQ(snapshotFFT, hopFFT);

    std::vector<float> bins(size_t(binCount), -120.0f);
    constexpr int spikeBin = 1024;
    bins[size_t(spikeBin)] = 0.0f;
    const double rate = 88200.0;
    const double want = double(spikeBin) * rate / double(hopFFT);
    const double stale = double(spikeBin) * rate / 32768.0;
    const double hz = quantap_spectrum_peak_hz(bins.data(), binCount, rate, snapshotFFT);
    const double wrong = quantap_spectrum_peak_hz(bins.data(), binCount, rate, 32768);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(hz, want, 1e-9);
    QUANTAP_NATIVE_EXPECT(std::fabs(wrong - want) > 100.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(wrong, stale, 1e-9);
    quantap_spectrum_hop_state_destroy(hop);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SpectrumMeterKernelPolicyTests) {
    testFullScaleSineRMSIsMinusThree();
    testTruePeakSeesTheInterSamplePeak();
    testAmpToDbEdges();
    testPeakHzFindsTheLoudBin();
    testPeakHzAt88200UsesHopFFTSizeNotStale32768();
    testLUFSGatedCacheAndVectorizedSmoothBlend();
}

} // namespace sub_0

namespace sub_1 {
namespace {

struct TraceFixture {
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QuantapSpectrumTrace* trace = quantap_spectrum_trace_create();
    std::vector<QuantapSpectrumTraceVertex> verts = std::vector<QuantapSpectrumTraceVertex>(60000);

    ~TraceFixture() {
        quantap_spectrum_trace_destroy(trace);
        quantap_spectrum_store_destroy(store);
    }

    QuantapSpectrumTraceOut build(const QuantapSpectrumTraceSettings& s, int cap = -1) {
        QuantapSpectrumTraceOut out{};
        out.verts = verts.data();
        out.cap = cap < 0 ? static_cast<int>(verts.size()) : cap;
        quantap_spectrum_trace_build(trace, store, 0, &s, &out);
        return out;
    }
};

std::vector<float> ramp(int n, float top, float step) {
    std::vector<float> bins(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) bins[static_cast<size_t>(i)] = top - step * static_cast<float>(i % 64);
    return bins;
}

void publish(QuantapSpectrumStore* store, QuantapSpectrumLaneIn (&lanes)[quantapSpectrumLaneCount]) {
    QuantapSpectrumFrameScalars scalars = quantap_spectrum_frame_scalars_silent();
    scalars.hopSeq = 1;
    scalars.sourceOutBits = 24;
    quantap_spectrum_store_publish(store, lanes, &scalars);
}

QuantapSpectrumTraceSettings plotSettings(uint32_t showBits) {
    QuantapSpectrumTraceSettings s{};
    s.showBits = showBits;
    s.plotFloorKind = 0;
    s.meteringIsDBFS = 1;
    s.meteringFloorDb = -144.49;
    s.ceilingDb = 0;
    s.fMin = 20;
    s.fMax = 20000;
    s.pixels = 400;
    s.plotWidth = 400;
    s.plotHeight = 200;
    s.scale = 2;
    return s;
}

void testNullsAndFillFloor() {
    quantap_spectrum_trace_destroy(nullptr);
    QuantapSpectrumTraceSettings s = plotSettings(quantapSpectrumTraceShowTap);
    QuantapSpectrumTraceOut out{};
    out.total = 7;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_trace_build(nullptr, nullptr, 0, &s, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.total, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_trace_build(nullptr, nullptr, 0, nullptr, nullptr), 0);
    // A 16-bit grid fills to its mark; a mark under the plot floor or above the ceiling does not.
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-144.49, 16, 0) == -96.33);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-120, 24, 0) == -120);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-144.49, 0, 0) == -144.49);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-110, 0, 0) == -96.33);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-90, 0, 0) == -90);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-144.49, 16, -100) == -144.49);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_bit_floor_fill_floor_db(-60, 16, -60) == -60);
}

void testSourceLaneFillsAndTruncates() {
    TraceFixture f;
    std::vector<float> tap = ramp(1025, -20, 0.5f);
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    lanes[quantapSpectrumLaneTap] = {tap.data(), 1025, nullptr, 0, kPCMRate48000, 2048};
    publish(f.store, lanes);
    const QuantapSpectrumTraceSettings s = plotSettings(quantapSpectrumTraceShowTap);
    const QuantapSpectrumTraceOut out = f.build(s);
    QUANTAP_NATIVE_EXPECT(out.total > 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.count, out.total);
    QUANTAP_NATIVE_EXPECT_EQ(out.laneCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[0].colorID, (int)quantapSpectrumGPUColorBlue);
    QUANTAP_NATIVE_EXPECT(out.lanes[0].fillCount > 0);
    QUANTAP_NATIVE_EXPECT(out.lanes[0].strokeCount > 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[0].fillCount + out.lanes[0].strokeCount, out.total);
    QUANTAP_NATIVE_EXPECT_EQ(out.total % 6, 0);
    bool inside = true;
    for (int i = 0; i < out.lanes[0].fillCount; ++i) {
        const QuantapSpectrumTraceVertex& v = f.verts[static_cast<size_t>(i)];
        inside = inside && v.x >= 0 && v.x <= 800 && v.y >= 0 && v.y <= 400 && v.a < 0.5f;
    }
    QUANTAP_NATIVE_EXPECT(inside);
    const QuantapSpectrumTraceOut cut = f.build(s, 6);
    QUANTAP_NATIVE_EXPECT_EQ(cut.count, 6);
    QUANTAP_NATIVE_EXPECT_EQ(cut.total, out.total);
    QuantapSpectrumTraceOut none{};
    quantap_spectrum_trace_build(f.trace, f.store, 0, &s, &none);
    QUANTAP_NATIVE_EXPECT_EQ(none.count, 0);
    QUANTAP_NATIVE_EXPECT_EQ(none.total, out.total);
}

void testLaneOrderAndShortLanes() {
    TraceFixture f;
    std::vector<float> tap = ramp(1025, -20, 0.5f);
    std::vector<float> dsp = ramp(2049, -30, 0.25f);
    std::vector<float> tone = ramp(1025, -25, 0.5f);
    std::vector<float> hold = ramp(1025, -35, 0.5f);
    std::vector<float> shortLane = ramp(4, -10, 1);
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    lanes[quantapSpectrumLaneTap] = {tap.data(), 1025, tap.data(), 1025, kPCMRate48000, 2048};
    lanes[quantapSpectrumLaneDSP] = {dsp.data(), 2049, nullptr, 0, 96000, 4096};
    lanes[quantapSpectrumLaneTone] = {tone.data(), 1025, nullptr, 0, kPCMRate48000, 2048};
    lanes[quantapSpectrumLaneBypassHold] = {hold.data(), 1025, nullptr, 0, kPCMRate48000, 2048};
    lanes[quantapSpectrumLaneSoloDelta] = {shortLane.data(), 4, nullptr, 0, kPCMRate48000, 6};
    publish(f.store, lanes);
    QuantapSpectrumTraceSettings s = plotSettings(0x3FF);
    s.fMax = kPCMRate48000;
    const QuantapSpectrumTraceOut out = f.build(s);
    static constexpr int kOrder[] = {
        quantapSpectrumGPUColorPurple, quantapSpectrumGPUColorIndigo, quantapSpectrumGPUColorOrange,
        quantapSpectrumGPUColorTeal, quantapSpectrumGPUColorBlue};
    QUANTAP_NATIVE_EXPECT_EQ(out.laneCount, 5);
    for (int i = 0; i < 5 && i < out.laneCount; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out.lanes[i].colorID, kOrder[i]);
    }
    // Source always fills and carries the peak; DSP Unshaped is a line over it.
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[3].fillCount, 0);
    QUANTAP_NATIVE_EXPECT(out.lanes[4].fillCount > 0);
}

void testDeltaPaneSplitsBySign() {
    TraceFixture f;
    std::vector<float> delta(1025);
    for (int i = 0; i < 1025; ++i) delta[static_cast<size_t>(i)] = i < 300 ? 6.0f : -6.0f;
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    lanes[quantapSpectrumLaneDelta] = {delta.data(), 1025, nullptr, 0, kPCMRate48000, 2048};
    publish(f.store, lanes);
    QuantapSpectrumTraceSettings s = plotSettings(quantapSpectrumTraceShowDeltaAbove);
    s.deltaPlot = 1;
    QuantapSpectrumTraceOut out = f.build(s);
    QUANTAP_NATIVE_EXPECT_EQ(out.laneCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[0].colorID, (int)quantapSpectrumGPUColorTealSolid);
    QUANTAP_NATIVE_EXPECT(out.lanes[0].strokeCount > 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[0].negativeCount, 0);
    s.showBits = quantapSpectrumTraceShowDeltaBelow;
    out = f.build(s);
    QUANTAP_NATIVE_EXPECT(out.lanes[0].negativeCount > 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.lanes[0].strokeCount, 0);
    s.showBits = 0;
    QUANTAP_NATIVE_EXPECT_EQ(f.build(s).total, 0);
}

void testTonePlotLogFractionPinsTheEdges() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_log_fraction(20.0, 20.0, 20000.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_log_fraction(20000.0, 20.0, 20000.0), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_log_fraction(10.0, 20.0, 20000.0), 0.0);
    const double mid = quantap_dsp_tone_plot_log_fraction(std::sqrt(20.0 * 20000.0), 20.0, 20000.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(mid - 0.5) < 1e-12);
    const double back = quantap_dsp_tone_plot_hz_at_fraction(0.5, 20.0, 20000.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(back - std::sqrt(20.0 * 20000.0)) < 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_log_fraction(1000.0, 1000.0, 1000.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_db_fraction(-24.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_db_fraction(24.0), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_db_fraction(0.0), 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_db_at_fraction(0.0), 24.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_plot_db_at_fraction(1.0), -24.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dsp_tone_log10_hz(1000.0) - 3.0) < 1e-12);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dsp_tone_hz_from_log10(3.0) - 1000.0) < 1e-9);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SpectrumTraceBuildPolicyTests) {
    testNullsAndFillFloor();
    testSourceLaneFillsAndTruncates();
    testLaneOrderAndShortLanes();
    testDeltaPaneSplitsBySign();
    testTonePlotLogFractionPinsTheEdges();
}

} // namespace sub_1
