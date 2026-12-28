#include "AudioTimingAcc.hpp"
#include "AudioTimingBridge.h"
#include "ControlTestHelpers.hpp"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"

#include <CoreAudio/AudioHardware.h>

namespace {

struct NowGuard {
    NowGuard() {
        quantap_now_test_enable(1);
        quantap_now_test_set(0);
    }
    ~NowGuard() { quantap_now_test_enable(0); }
};

struct DACFixture {
    NowGuard clock;
    QuantapTimingAcc acc;
    DACFixture() {
        acc.reset();
        quantap_timing_bind(kTThDAC, &acc);
        quantap_timing_reset_composer();
    }
    ~DACFixture() {
        quantap_timing_unbind(kTThDAC, &acc);
        quantap_timing_reset_composer();
    }
};

uint64_t periodAt(int frames, double hz) { return quantap_timing_period_ns(frames, hz); }

void noteDAC(QuantapTimingAcc* acc, uint64_t now, uint64_t period, int frames, uint64_t renderNs, int64_t avail, int sampledQ) {
    quantap_now_test_set(now);
    uint64_t stages[kTStCount] = {};
    stages[kTStDACRender] = renderNs;
    quantap_timing_note(acc, now, period, frames, stages, avail, sampledQ, renderNs);
}

void closeWin(QuantapTimingAcc* acc, uint64_t period, int frames, uint64_t renderNs, int64_t avail, int sampledQ) {
    noteDAC(acc, 0, period, frames, renderNs, avail, sampledQ);
    noteDAC(acc, quantap_timing_window_ns(), period, frames, renderNs, avail, sampledQ);
}

QuantapDSPLiveGraph* openGraph(double hz, int taps, int multiplier, QuantapToneEQ** outTone) {
    QuantapToneEQ* tone = quantap_tone_eq_create(hz, 0);
    if (tone == nullptr) return nullptr;
    QuantapLivePipelineKernelSnap snap{};
    snap.phase = quantapDSPPhaseLinear;
    snap.filterLength = taps;
    snap.multiplier = multiplier;
    snap.blockFrames = 512;
    QuantapDSPLiveGraph* graph = nullptr;
    if (quantap_dsp_live_open(&snap, tone, hz, 0, 1, -0.1, 1, &graph) == 0) {
        quantap_tone_eq_destroy(tone);
        return nullptr;
    }
    *outTone = tone;
    return graph;
}

void closeGraph(QuantapDSPLiveGraph* graph, QuantapToneEQ* tone) {
    quantap_timing_set_dsp_graph(nullptr);
    quantap_dsp_live_graph_destroy(graph);
    quantap_tone_eq_destroy(tone);
}

void testDACRenderPeriod(double hz) {
    DACFixture f;
    const int frames = 512;
    const uint64_t period = periodAt(frames, hz);
    QUANTAP_NATIVE_EXPECT_EQ(period, static_cast<uint64_t>(std::llround(1e9 * (double)frames / hz)));
    closeWin(&f.acc, period, frames, 1000, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(f.acc.periodNs, period);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDACRender].present, 1);
    QUANTAP_NATIVE_EXPECT_EQ(t.threadPresent[kTThDAC], 1);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDACRender].thread, kTThDAC);
}

void testDACRenderRowAt44100And48000() {
    testDACRenderPeriod(kPCMRate44100);
    testDACRenderPeriod(kPCMRate48000);
}

void testEgressLatencyFromAvailFrames() {
    DACFixture f;
    const int frames = 512;
    const double dacHz = kPCMRate48000;
    const uint64_t period = periodAt(frames, dacHz);
    const int64_t avail = 2400;
    closeWin(&f.acc, period, frames, 1000, avail, 1);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStEgress].present, 1);
    // Same reconstruction as compose: dacHz = blockFrames * 1e9 / periodNs.
    const double hz = (double)frames * 1e9 / (double)period;
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStEgress].latMs, (double)avail / hz * 1000.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStEgress].latMinMs, (double)avail / hz * 1000.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStEgress].latMaxMs, (double)avail / hz * 1000.0);
}

void testLimiterLatency3200At768k() {
    DACFixture f;
    QuantapToneEQ* tone = nullptr;
    QuantapDSPLiveGraph* graph = openGraph(768000.0, 64, 1, &tone);
    QUANTAP_NATIVE_EXPECT(graph != nullptr);
    if (graph == nullptr) return;
    const int look = quantap_dsp_live_graph_look_ahead_tap_frames(graph);
    // 4 ms look-ahead at 768 kHz is 3072 samples, then cascade walk (3199 TAP frames).
    QUANTAP_NATIVE_EXPECT_EQ(look, 3199);
    quantap_timing_set_dsp_graph(graph);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStLimiter].present, 1);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStLimiter].latMs, (double)look / 768000.0 * 1000.0);
    closeGraph(graph, tone);
}

void testFIRLatencyFromPeakIndex() {
    DACFixture f;
    QuantapToneEQ* tone = nullptr;
    QuantapDSPLiveGraph* graph = openGraph(kPCMRate44100, 16384, 16, &tone);
    QUANTAP_NATIVE_EXPECT(graph != nullptr);
    if (graph == nullptr) return;
    const int peak = quantap_dsp_live_graph_peak_index(graph);
    QUANTAP_NATIVE_EXPECT(peak >= 0);
    quantap_timing_set_dsp_graph(graph);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStFIR].present, 1);
    // Peak index is in ×16 output samples: 16384 taps centred near 8192 is ~11.6 ms, not ~186 ms.
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStFIR].latMs, (double)peak / (16.0 * kPCMRate44100) * 1000.0);
    QUANTAP_NATIVE_EXPECT(t.rows[kTStFIR].latMs < 50.0);
    closeGraph(graph, tone);
}

void testDeviceLatencyFromFakedPort() {
    DACFixture f;
    quantap::native_test::FakeHALPort port;
    port.mDeviceLatencyFrames = 512;
    uint32_t frames = 0;
    QUANTAP_NATIVE_EXPECT_EQ(port.deviceLatencyFrames(7, &frames), 0);
    QUANTAP_NATIVE_EXPECT_EQ(frames, 512u);
    const double dacHz = kPCMRate48000;
    quantap_timing_set_device_latency((int)frames, 0, dacHz);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDevice].present, 1);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStDevice].latMs, 512.0 / dacHz * 1000.0);
}

void testPresentLatencyRowsNonNegativeAndTotal() {
    DACFixture f;
    const int frames = 512;
    const double dacHz = kPCMRate48000;
    closeWin(&f.acc, periodAt(frames, dacHz), frames, 1000, 2400, 1);
    quantap::native_test::FakeHALPort port;
    port.mDeviceLatencyFrames = 128;
    uint32_t deviceFrames = 0;
    QUANTAP_NATIVE_EXPECT_EQ(port.deviceLatencyFrames(1, &deviceFrames), 0);
    quantap_timing_set_device_latency((int)deviceFrames, 0, dacHz);
    QuantapToneEQ* tone = nullptr;
    QuantapDSPLiveGraph* graph = openGraph(kPCMRate44100, 256, 1, &tone);
    QUANTAP_NATIVE_EXPECT(graph != nullptr);
    if (graph != nullptr) quantap_timing_set_dsp_graph(graph);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    double sum = 0;
    for (int i = 0; i < kTStCount; ++i) {
        const QuantapTimingRow& r = t.rows[i];
        if (r.present == 0 || quantap_timing_stage_has_lat(i) == 0) continue;
        QUANTAP_NATIVE_EXPECT(r.latMs >= 0.0);
        QUANTAP_NATIVE_EXPECT(r.latMinMs >= 0.0);
        QUANTAP_NATIVE_EXPECT(r.latMaxMs >= 0.0);
        sum += r.latMs;
    }
    QUANTAP_NATIVE_EXPECT_DBL(t.totalLatMs, sum);
    if (graph != nullptr) closeGraph(graph, tone);
}

void testForcedUnderrunSetsWarn() {
    DACFixture f;
    quantap_timing_note_underrun();
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT(t.underruns >= 1ull);
    QUANTAP_NATIVE_EXPECT((t.warn & kTWnUnderrun) != 0);
}

void testFakedOverloadIncrementsSkips() {
    DACFixture f;
    quantap_timing_health_event(kAudioDeviceProcessorOverload, 0);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT(t.skips >= 1ull);
    QUANTAP_NATIVE_EXPECT((t.warn & kTWnSkip) != 0);
}

void testHealthCountsSplitBySide() {
    DACFixture f;
    QuantapTimingHealthCounts before{};
    quantap_timing_copy_health(&before);
    quantap_timing_health_event(kAudioDeviceProcessorOverload, 1);
    quantap_timing_health_event(kAudioDeviceProcessorOverload, 1);
    quantap_timing_health_event(kAudioDeviceProcessorOverload, 0);
    quantap_timing_note_underrun();
    quantap_timing_health_event(kAudioDevicePropertyIOStoppedAbnormally, 0);
    QuantapTimingHealthCounts after{};
    quantap_timing_copy_health(&after);
    QUANTAP_NATIVE_EXPECT_EQ(after.tapOverloads - before.tapOverloads, 2ull);
    QUANTAP_NATIVE_EXPECT_EQ(after.dacOverloads - before.dacOverloads, 1ull);
    QUANTAP_NATIVE_EXPECT_EQ(after.renderUnderruns - before.renderUnderruns, 1ull);
    QUANTAP_NATIVE_EXPECT_EQ(after.abnormalStops - before.abnormalStops, 1ull);
    quantap_timing_copy_health(nullptr);
}

void testResetClearsDACAcc() {
    DACFixture f;
    closeWin(&f.acc, periodAt(512, kPCMRate48000), 512, 2000, 100, 1);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDACRender].present, 1);
    f.acc.reset();
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDACRender].present, 0);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStEgress].present, 0);
    QUANTAP_NATIVE_EXPECT_EQ(t.threadPresent[kTThDAC], 0);
    QuantapTimingPublished snap{};
    QUANTAP_NATIVE_EXPECT(f.acc.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.live, 0);
}

void testLiveDelayResetPeaksAndStageHelp() {
    DACFixture f;
    // Idle -> 0.0 ms.
    QUANTAP_NATIVE_EXPECT_DBL(quantap_timing_live_delay_ms(), 0.0);

    // Live window with peak spike 9000 ns followed by 1000 ns window.
    const uint64_t win = quantap_timing_window_ns();
    const uint64_t period = periodAt(512, kPCMRate48000);
    noteDAC(&f.acc, 0, period, 512, 9000, 2400, 1);
    noteDAC(&f.acc, win, period, 512, 1000, 2400, 1);
    noteDAC(&f.acc, win * 2, period, 512, 1000, 2400, 1);
    quantap_now_test_set(win * 2);

    const double delayMs = quantap_timing_live_delay_ms();
    QUANTAP_NATIVE_EXPECT(delayMs > 40.0);

    QuantapTimingTable before{};
    quantap_timing_copy_table(&before);
    QUANTAP_NATIVE_EXPECT_DBL(before.rows[kTStDACRender].sessMaxUs, 9.0);
    QUANTAP_NATIVE_EXPECT_DBL(before.rows[kTStDACRender].maxUs, 1.0);

    quantap_timing_health_event(kAudioDeviceProcessorOverload, 1);
    quantap_timing_note_underrun();
    quantap_timing_reset_peaks();

    QuantapTimingHealthCounts counts{};
    quantap_timing_copy_health(&counts);
    QUANTAP_NATIVE_EXPECT_EQ(counts.tapOverloads, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(counts.dacOverloads, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(counts.renderUnderruns, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(counts.abnormalStops, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(counts.tapDrops, 0ull);

    QuantapTimingTable after{};
    quantap_timing_copy_table(&after);
    QUANTAP_NATIVE_EXPECT_DBL(after.rows[kTStDACRender].sessMaxUs, 1.0);

    // Stale window (> 4 s old) -> live_delay_ms returns 0.0.
    quantap_now_test_set(win * 2 + 5000000000ULL);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_timing_live_delay_ms(), 0.0);

    // Stage glossary help covers all stage names and returns empty on unknown/null.
    const char* stages[] = {
        "TAP IOProc", "Handoff", "Grid + vote", "Hunt", "Convert", "Ring write",
        "DSP-in", "Lift", "PEQ", "Crossfeed", "FIR", "Limiter", "Pack",
        "A/B + write", "Egress ring", "DAC render", "Device", "Other",
        "Capture", "DSP", "DAC"};
    for (const char* name : stages) {
        QUANTAP_NATIVE_EXPECT(quantap_timing_stage_help(name)[0] != '\0');
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_stage_help(nullptr)[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_stage_help("")[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_stage_help("UnrecognizedStage")[0], '\0');
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AudioTimingDACTests) {
    testDACRenderRowAt44100And48000();
    testEgressLatencyFromAvailFrames();
    testLimiterLatency3200At768k();
    testFIRLatencyFromPeakIndex();
    testDeviceLatencyFromFakedPort();
    testPresentLatencyRowsNonNegativeAndTotal();
    testForcedUnderrunSetsWarn();
    testFakedOverloadIncrementsSkips();
    testHealthCountsSplitBySide();
    testResetClearsDACAcc();
    testLiveDelayResetPeaksAndStageHelp();
}
