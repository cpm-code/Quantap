#include "AnalyserUtilityGatherBridge.h"
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "SpectrumPumpPublishBridge.h"
#include "PCMRingMeterBridge.h"
#include "SharedMeterBufferBridge.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"

#include "NativeTestAssert.hpp"

#include <cmath>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace {

void vuTick(void*) {}
void spectrumTick(void*) {}

void testCadenceAndLabels() {
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_analyser_utility_pump_cadence_hz() - 120.0) < 1e-12);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_analyser_utility_pump_vu_queue_label(), "com.quantap.meters") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_analyser_utility_pump_spectrum_queue_label(), "com.quantap.spectrum") == 0);
}

void testPumpNullSafe() {
    quantap_analyser_utility_pump_destroy(nullptr);
    quantap_analyser_utility_pump_set_tap_vu_tick(nullptr, vuTick, nullptr);
    quantap_analyser_utility_pump_set_spectrum_tick(nullptr, spectrumTick, nullptr);
    quantap_analyser_utility_pump_start_tap_vu(nullptr, dispatch_get_main_queue());
    quantap_analyser_utility_pump_stop_tap_vu(nullptr);
    quantap_analyser_utility_pump_start_spectrum(nullptr, dispatch_get_main_queue());
    quantap_analyser_utility_pump_stop_spectrum(nullptr);
}

void testCreateDestroy() {
    QuantapAnalyserUtilityPump* pump = quantap_analyser_utility_pump_create();
    QUANTAP_NATIVE_EXPECT(pump != nullptr);
    quantap_analyser_utility_pump_destroy(pump);
}

void testUtilityTickIdleWithoutFFT() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QuantapSpectrumPumpUtilityTickIn in{};
    QuantapSpectrumPumpUtilityTickOut out{};
    in.runsFFT = 0;
    quantap_spectrum_pump_context_utility_tick(ctx, &in, &out);
    QUANTAP_NATIVE_EXPECT(out.idle != 0);
    QUANTAP_NATIVE_EXPECT(out.hopCount == 0);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testUtilityScratchNonNullAfterCreate() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_pump_context_utility_scratch(
                              ctx, quantapSpectrumGatherScratchTap) != nullptr);
    quantap_spectrum_pump_context_utility_reset(ctx);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_pump_context_utility_scratch(
                              ctx, quantapSpectrumGatherScratchShaped) != nullptr);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testUtilityTickNullSafe() {
    QuantapSpectrumPumpUtilityTickOut out{};
    quantap_spectrum_pump_context_utility_tick(nullptr, nullptr, &out);
    quantap_spectrum_pump_context_utility_reset(nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_pump_context_utility_scratch(nullptr, 0) == nullptr);
}

void testPCMRingMeterLatchTake() {
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    quantap_pcm_ring_meter_note_ingest(meter, 0.5f, 0.25f);
    float l = 0;
    float r = 0;
    quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.5f);
    QUANTAP_NATIVE_EXPECT(r == 0.25f);
    quantap_pcm_ring_meter_note_ingest(meter, 0.1f, 0.9f);
    quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.5f);
    QUANTAP_NATIVE_EXPECT(r == 0.9f);
    quantap_pcm_ring_meter_destroy(meter);
}

} // namespace

int runAnalyserUtilityBridgeMicroPolicyTestsMore();

QUANTAP_NATIVE_TEST(AnalyserUtilityBridgeMicroPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testCadenceAndLabels();
    testPumpNullSafe();
    testCreateDestroy();
    testUtilityTickIdleWithoutFFT();
    testUtilityScratchNonNullAfterCreate();
    testUtilityTickNullSafe();
    testPCMRingMeterLatchTake();
    if (runAnalyserUtilityBridgeMicroPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void writeLockstepBlocks(
    QuantapSpectrumRing* pipe, QuantapSpectrumRing* hold, int blocks, int B, int L, uint64_t* stamp) {
    std::vector<double> l(static_cast<size_t>(B * L), 0.1);
    std::vector<double> r(static_cast<size_t>(B * L), -0.1);
    std::vector<float> pcm(static_cast<size_t>(B) * 2, 0.1f);
    for (int b = 0; b < blocks; ++b) {
        *stamp += static_cast<uint64_t>(B);
        if (pipe != nullptr) {
            quantap_spectrum_ring_write_planar_double(pipe, l.data(), r.data(), B * L, 176400.0, 1, *stamp);
        }
        if (hold != nullptr) {
            quantap_spectrum_ring_write_interleaved(hold, pcm.data(), B, kPCMRate44100, 1, *stamp);
        }
    }
}

void testGatherHoldEndMatchesPipeStamp() {
    QuantapSpectrumRing* hold = quantap_spectrum_ring_create(256, 256);
    QuantapSpectrumRing* pipe = quantap_spectrum_ring_create(1024, 1024);
    QUANTAP_NATIVE_EXPECT(hold != nullptr);
    QUANTAP_NATIVE_EXPECT(pipe != nullptr);
    if (hold == nullptr || pipe == nullptr) {
        quantap_spectrum_ring_destroy(hold);
        quantap_spectrum_ring_destroy(pipe);
        return;
    }
    quantap_spectrum_ring_set_armed(hold, 1);
    quantap_spectrum_ring_set_armed(pipe, 1);

    SpectrumPumpGather::HopGates gates;
    gates.dspOn = 1;
    gates.holdOutputAligned = 1;
    gates.shapedFeed = pipe;
    gates.holdFeed = hold;
    gates.decide.hasShapedCursor = 1;
    gates.decide.multiplier = 4;

    uint64_t stamp = 100000;
    writeLockstepBlocks(pipe, hold, 5, 2, 4, &stamp);
    gates.decide.shapedCursor = 24;
    SpectrumPumpGather::FeedEnd got = SpectrumPumpGather::feedCopyEnd(gates, hold, false);
    QUANTAP_NATIVE_EXPECT_EQ(got.skip, 0);
    QUANTAP_NATIVE_EXPECT_EQ(got.end, 6ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_ring_source_cursor(hold, got.end), quantap_spectrum_ring_source_cursor(pipe, 24));

    stamp += 2;
    std::vector<float> pcm(4, 0.1f);
    quantap_spectrum_ring_write_interleaved(hold, pcm.data(), 2, kPCMRate44100, 1, stamp);
    got = SpectrumPumpGather::feedCopyEnd(gates, hold, false);
    QUANTAP_NATIVE_EXPECT_EQ(got.skip, 0);
    QUANTAP_NATIVE_EXPECT_EQ(got.end, 6ull);

    quantap_spectrum_ring_clear(hold);
    quantap_spectrum_ring_clear(pipe);
    stamp = 100000;
    writeLockstepBlocks(pipe, nullptr, 5, 2, 4, &stamp);
    stamp = 100000;
    writeLockstepBlocks(nullptr, hold, 2, 2, 4, &stamp);
    gates.decide.shapedCursor = 40;
    got = SpectrumPumpGather::feedCopyEnd(gates, hold, false);
    QUANTAP_NATIVE_EXPECT_EQ(got.skip, 1);

    gates.decide.hasShapedCursor = 0;
    got = SpectrumPumpGather::feedCopyEnd(gates, hold, false);
    QUANTAP_NATIVE_EXPECT_EQ(got.skip, 1);

    gates.dspOn = 0;
    got = SpectrumPumpGather::feedCopyEnd(gates, hold, true);
    QUANTAP_NATIVE_EXPECT_EQ(got.skip, 0);
    QUANTAP_NATIVE_EXPECT_EQ(got.end, 0ull);

    float zoh[] = {0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5};
    QUANTAP_NATIVE_EXPECT_EQ(SpectrumPumpGather::holdWindowForPhase(zoh, 6, 1, 4), 4);
    QUANTAP_NATIVE_EXPECT(zoh[0] == 1.0f);
    QUANTAP_NATIVE_EXPECT(zoh[6] == 4.0f);
    QUANTAP_NATIVE_EXPECT_EQ(SpectrumPumpGather::holdWindowForPhase(zoh, 6, 0, 4), 6);

    quantap_spectrum_ring_destroy(hold);
    quantap_spectrum_ring_destroy(pipe);
}

void testCopyEndingKeepsTheOldestWindowWhenTheStampIsGone() {
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(64, 64);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    if (ring == nullptr) return;
    quantap_spectrum_ring_set_armed(ring, 1);
    std::vector<float> buf(64 * 2, 0.5f);
    quantap_spectrum_ring_write_interleaved(ring, buf.data(), 64, kPCMRate48000, 0, 0);
    quantap_spectrum_ring_write_interleaved(ring, buf.data(), 64, kPCMRate48000, 0, 0);
    float dest[16] = {};
    double rate = 0;
    uint64_t seq = 0;
    const int kept = quantap_spectrum_ring_copy_ending(ring, 32, dest, 8, 1, 0, &rate, &seq);
    QUANTAP_NATIVE_EXPECT_EQ(kept, 8);
    QUANTAP_NATIVE_EXPECT_EQ(seq, 72ull);
    seq = 0;
    const int fresh = quantap_spectrum_ring_copy_ending(ring, 120, dest, 8, 1, 0, &rate, &seq);
    QUANTAP_NATIVE_EXPECT_EQ(fresh, 8);
    QUANTAP_NATIVE_EXPECT_EQ(seq, 120ull);
    quantap_spectrum_ring_destroy(ring);
}

void testVUMeterGatherNullSafe() {
    quantap_vu_meter_gather_tick(nullptr);
    QuantapPCMRingMeter* play = quantap_pcm_ring_meter_create();
    quantap_pcm_ring_meter_note_ingest(play, 0.5f, 0.25f);
    QuantapVUMeterGatherTickIn in{};
    in.playRingMeter = play;
    in.rawTapL = 0.4f;
    quantap_vu_meter_gather_tick(&in);
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    in.store = store;
    in.rawTapR = 0.2f;
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    deadline->notePeaks(0.3f, 0.1f);
    in.dacDeadline = deadline;
    quantap_vu_meter_gather_tick(&in);
    QuantapVUMeterFrame frame{};
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(frame.tap.l == 0.4f);
    QUANTAP_NATIVE_EXPECT(frame.tap.r == 0.2f);
    QUANTAP_NATIVE_EXPECT(frame.httpRx.l == 0.5f);
    QUANTAP_NATIVE_EXPECT(frame.httpRx.r == 0.25f);
    QUANTAP_NATIVE_EXPECT(frame.dac.l == 0.3f);
    QUANTAP_NATIVE_EXPECT(frame.dac.r == 0.1f);
    QUANTAP_NATIVE_EXPECT(frame.dsp.l == 0.0f);
    QUANTAP_NATIVE_EXPECT(frame.dsp.r == 0.0f);
    quantap_vu_meter_store_destroy(store);
    quantap_pcm_ring_meter_destroy(play);
    quantap_dac_deadline_destroy(deadline);
}

void testDACDeadlineTakePeaksLatch() {
    quantap_dac_deadline_take_peaks(nullptr, nullptr, nullptr);
    quantap_dac_deadline_peek_peaks(nullptr, nullptr, nullptr);
    float nl = -1.f;
    float nr = -1.f;
    quantap_dac_deadline_peek_peaks(nullptr, &nl, &nr);
    QUANTAP_NATIVE_EXPECT(nl == 0.f);
    QUANTAP_NATIVE_EXPECT(nr == 0.f);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    if (deadline == nullptr) return;
    float l = -1.f;
    float r = -1.f;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_hal_live(deadline), 0);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.f);
    QUANTAP_NATIVE_EXPECT(r == 0.f);
    deadline->notePeaks(0.2f, 0.1f);
    deadline->notePeaks(0.6f, 0.3f);
    deadline->notePeaks(0.4f, 0.2f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_hal_live(deadline), 1);
    float pl = -1.f;
    float pr = -1.f;
    quantap_dac_deadline_peek_peaks(deadline, &pl, &pr);
    QUANTAP_NATIVE_EXPECT(pl == 0.6f);
    QUANTAP_NATIVE_EXPECT(pr == 0.3f);
    quantap_dac_deadline_peek_peaks(deadline, &pl, &pr);
    QUANTAP_NATIVE_EXPECT(pl == 0.6f);
    QUANTAP_NATIVE_EXPECT(pr == 0.3f);
    quantap_dac_deadline_peek_peaks(deadline, nullptr, nullptr);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.6f);
    QUANTAP_NATIVE_EXPECT(r == 0.3f);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.4f);
    QUANTAP_NATIVE_EXPECT(r == 0.2f);
    deadline->notePeaks(0.f, 0.f);
    quantap_dac_deadline_peek_peaks(deadline, &pl, &pr);
    QUANTAP_NATIVE_EXPECT(pl == 0.4f);
    QUANTAP_NATIVE_EXPECT(pr == 0.2f);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.4f);
    QUANTAP_NATIVE_EXPECT(r == 0.2f);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.f);
    QUANTAP_NATIVE_EXPECT(r == 0.f);
    quantap_dac_deadline_take_peaks(deadline, nullptr, nullptr);
    quantap_dac_deadline_destroy(deadline);
}

void testDACDeadlineTakePeaksWriterReaderNoLock() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    if (deadline == nullptr) return;
    constexpr int kSteps = 20000;
    std::atomic<int> done{0};
    std::thread writer([&] {
        for (int i = 1; i <= kSteps; ++i) {
            const float v = static_cast<float>(i % 1000) / 1000.f;
            deadline->notePeaks(v, v * 0.5f);
        }
        deadline->notePeaks(0.25f, 0.125f);
        done.store(1, std::memory_order_release);
    });
    int bad = 0;
    while (done.load(std::memory_order_acquire) == 0) {
        float l = 0;
        float r = 0;
        quantap_dac_deadline_take_peaks(deadline, &l, &r);
        if (l < 0.f || l >= 1.f || r < 0.f || r >= 0.5f) bad += 1;
    }
    writer.join();
    QUANTAP_NATIVE_EXPECT_EQ(bad, 0);
    float l = 0;
    float r = 0;
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l >= 0.f);
    QUANTAP_NATIVE_EXPECT(l < 1.f);
    QUANTAP_NATIVE_EXPECT(r >= 0.f);
    QUANTAP_NATIVE_EXPECT(r < 0.5f);
    quantap_dac_deadline_take_peaks(deadline, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.25f);
    QUANTAP_NATIVE_EXPECT(r == 0.125f);
    quantap_dac_deadline_destroy(deadline);
}

void testVUMeterGatherDACLaneSource() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QuantapPCMRingMeter* fallback = quantap_pcm_ring_meter_create();
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapVUMeterGatherTickIn in{};
    in.store = store;
    in.dacFallbackMeter = fallback;
    in.dacDeadline = deadline;
    QuantapVUMeterFrame frame{};

    quantap_pcm_ring_meter_note_output(fallback, 0.7f, 0.6f);
    quantap_vu_meter_gather_tick(&in);
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(frame.dac.l == 0.7f);
    QUANTAP_NATIVE_EXPECT(frame.dac.r == 0.6f);

    deadline->notePeaks(0.2f, 0.1f);
    quantap_pcm_ring_meter_note_output(fallback, 0.9f, 0.9f);
    quantap_vu_meter_store_reset(store);
    quantap_vu_meter_gather_tick(&in);
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(frame.dac.l == 0.2f);
    QUANTAP_NATIVE_EXPECT(frame.dac.r == 0.1f);

    in.dacDeadline = nullptr;
    in.dacFallbackMeter = nullptr;
    quantap_vu_meter_store_reset(store);
    quantap_vu_meter_gather_tick(&in);
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(frame.dac.l == 0.f);
    QUANTAP_NATIVE_EXPECT(frame.dac.r == 0.f);

    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_meter_destroy(fallback);
    quantap_vu_meter_store_destroy(store);
}

void testVUMeterGatherRestoresPreVolumeDACPeaks() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapVUMeterGatherTickIn in{};
    in.store = store;
    in.dacDeadline = deadline;
    in.dspOn = 1;
    in.dspPeakL = 0.8f;
    in.dspPeakR = 0.4f;
    in.dspOutGainL = 0.025f;
    in.dspOutGainR = 0.025f;
    in.dspOutGainActive = 1;
    QuantapVUMeterFrame frame{};

    // Rescale post-volume egress peaks (0.02 / 0.01) back to pre-volume (0.8 / 0.4).
    deadline->notePeaks(0.02f, 0.01f);
    quantap_vu_meter_gather_tick(&in);
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(std::abs(frame.dac.l - 0.8f) < 1e-4f);
    QUANTAP_NATIVE_EXPECT(std::abs(frame.dac.r - 0.4f) < 1e-4f);

    // Zero egress peak stays zero once the previous latched peak drains (underrun / silence stays honest).
    deadline->notePeaks(0.f, 0.f);
    float drainL = 0.f;
    float drainR = 0.f;
    quantap_dac_deadline_take_peaks(deadline, &drainL, &drainR);
    quantap_vu_meter_store_reset(store);
    quantap_vu_meter_gather_tick(&in);
    quantap_vu_meter_store_take_display(store, &frame);
    QUANTAP_NATIVE_EXPECT(frame.dac.l == 0.f);
    QUANTAP_NATIVE_EXPECT(frame.dac.r == 0.f);

    // Continuous alignOutGain transitions: cold-start falls back to inL/inR; USB->SW and SW->USB hold across delayNs.
    constexpr uint64_t kDelayNs = 100ull * 1000ull * 1000ull;
    float gL = 0.f;
    float gR = 0.f;
    quantap_vu_meter_store_reset(store);
    VUMeterGather::alignOutGain(store, 0, kDelayNs, 1, 0.025f, 0.025f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 0.025f) < 1e-6f);
    QUANTAP_NATIVE_EXPECT(std::abs(gR - 0.025f) < 1e-6f);

    quantap_vu_meter_store_reset(store);
    VUMeterGather::alignOutGain(store, 0, kDelayNs, 1, 1.0f, 1.0f, &gL, &gR);
    VUMeterGather::alignOutGain(store, kDelayNs, kDelayNs, 1, 1.0f, 1.0f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 1.0f) < 1e-6f);
    // Flip USB -> Software: must hold 1.0f until kDelayNs elapses.
    VUMeterGather::alignOutGain(store, kDelayNs + 10ull * 1000ull * 1000ull, kDelayNs, 1, 0.025f, 0.025f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 1.0f) < 1e-6f);
    VUMeterGather::alignOutGain(store, 2 * kDelayNs + 10ull * 1000ull * 1000ull, kDelayNs, 1, 0.025f, 0.025f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 0.025f) < 1e-6f);
    // Flip Software -> USB: must keep 0.025f until kDelayNs elapses.
    VUMeterGather::alignOutGain(store, 2 * kDelayNs + 20ull * 1000ull * 1000ull, kDelayNs, 1, 1.0f, 1.0f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 0.025f) < 1e-6f);
    VUMeterGather::alignOutGain(store, 3 * kDelayNs + 20ull * 1000ull * 1000ull, kDelayNs, 1, 1.0f, 1.0f, &gL, &gR);
    QUANTAP_NATIVE_EXPECT(std::abs(gL - 1.0f) < 1e-6f);

    quantap_dac_deadline_destroy(deadline);
    quantap_vu_meter_store_destroy(store);
}

} // namespace

int runAnalyserUtilityBridgeMicroPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testGatherHoldEndMatchesPipeStamp();
    testCopyEndingKeepsTheOldestWindowWhenTheStampIsGone();
    testVUMeterGatherNullSafe();
    testDACDeadlineTakePeaksLatch();
    testDACDeadlineTakePeaksWriterReaderNoLock();
    testVUMeterGatherDACLaneSource();
    testVUMeterGatherRestoresPreVolumeDACPeaks();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runAnalyserUtilityBridgeMicroPolicyTestsMore() { return more_section::runAnalyserUtilityBridgeMicroPolicyTestsMore(); }
