#include "AnalyserUtilityGatherBridge.h"
#include "DSPBlockXInternal.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "LiveMeterPresentationBridge.h"
#include "MeterSyntheticBridge.h"
#include "NativeTestAssert.hpp"
#include "SharedMeterBufferBridge.h"
#include <atomic>
#include <cmath>
#include <limits>
#include "VUMeterPeakDelay.h"
#include "PCMRingMeterBridge.h"
#include "TapHALBridge.h"
#include "TapPathHandoff.h"

namespace sub_0 {
namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

struct Rig {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    ~Rig() {
        quantap_vu_meter_store_destroy(store);
    }
    Rig() = default;
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void tick(float tapL, float tapR, float dspL, float dspR, int dspOn) const {
        QuantapVUMeterGatherTickIn in{};
        in.store = store;
        in.rawTapL = tapL;
        in.rawTapR = tapR;
        in.dspPeakL = dspL;
        in.dspPeakR = dspR;
        in.dspOn = dspOn;
        quantap_vu_meter_gather_tick(&in);
    }

    QuantapVUMeterFrame take() const {
        QuantapVUMeterFrame out{};
        quantap_vu_meter_store_take_display(store, &out);
        return out;
    }

    QuantapVUMeterLane dsp(float tapL, float tapR, float dspL, float dspR, int dspOn) const {
        tick(tapL, tapR, dspL, dspR, dspOn);
        return take().dsp;
    }
};

bool same(float a, float b) {
    return a == b;
}

void notePeak(std::atomic<float>& slot, float v) {
    float cur = slot.load(std::memory_order_relaxed);
    while (v > cur && !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
    }
}

void testDSPOffClearsTheLaneAndKeepsTap() {
    Rig rig;
    rig.tick(0.4f, 0.3f, 0.9f, 0.8f, 0);
    const QuantapVUMeterFrame f = rig.take();
    QUANTAP_NATIVE_EXPECT(same(f.dsp.l, 0) && same(f.dsp.r, 0));
    QUANTAP_NATIVE_EXPECT(same(f.dsp.holdL, 0) && same(f.dsp.holdR, 0));
    QUANTAP_NATIVE_EXPECT(same(f.tap.l, 0.4f) && same(f.tap.r, 0.3f));
}

void testDSPLaneIsTheDSPOutputPerChannel() {
    Rig rig;
    QuantapVUMeterLane lane = rig.dsp(0.2f, 0.7f, 0.6f, 0.1f, 1);
    QUANTAP_NATIVE_EXPECT(same(lane.l, 0.6f));
    QUANTAP_NATIVE_EXPECT(same(lane.r, 0.1f));
    QUANTAP_NATIVE_EXPECT(same(lane.holdL, 0.6f));
    QUANTAP_NATIVE_EXPECT(same(lane.holdR, 0.1f));
    lane = rig.dsp(0.5f, 0.5f, 0.5f, 0.5f, 1);
    QUANTAP_NATIVE_EXPECT(same(lane.l, 0.5f) && same(lane.r, 0.5f));
    lane = rig.dsp(0.3f, 0.25f, 0, 0, 1);
    QUANTAP_NATIVE_EXPECT(same(lane.l, 0) && same(lane.r, 0));
}

void testSilenceHotAndClippingPassThrough() {
    constexpr float kLevels[] = {0.0f, 1e-7f, 0.0008f, 0.5f, 0.99f, 1.0f, 1.5f, 8.0f};
    Rig rig;
    for (float v : kLevels) {
        const QuantapVUMeterLane fromDSP = rig.dsp(0, 0, v, v, 1);
        QUANTAP_NATIVE_EXPECT(same(fromDSP.l, v) && same(fromDSP.r, v));
        const QuantapVUMeterLane fromTap = rig.dsp(v, v, 0, 0, 1);
        QUANTAP_NATIVE_EXPECT(same(fromTap.l, 0) && same(fromTap.r, 0));
    }
}

void testNonFiniteAndNegativeInputs() {
    struct Row {
        float tap, dsp, want;
    };
    const Row rows[] = {
        {0.5f, kNaN, 0.0f},
        {kNaN, 0.5f, 0.5f},
        {kNaN, kNaN, 0.0f},
        {0.5f, kInf, 0.0f},
        {kInf, 0.2f, 0.2f},
        {0.5f, -kInf, 0.0f},
        {-kInf, -kInf, 0.0f},
        {-0.5f, -0.25f, 0.0f},
        {-0.5f, 0.25f, 0.25f},
        {0.0f, -0.0f, 0.0f},
    };
    Rig rig;
    for (const Row& row : rows) {
        const QuantapVUMeterLane lane = rig.dsp(row.tap, row.tap, row.dsp, row.dsp, 1);
        QUANTAP_NATIVE_EXPECT(same(lane.l, row.want));
        QUANTAP_NATIVE_EXPECT(same(lane.r, row.want));
        QUANTAP_NATIVE_EXPECT(std::isfinite(lane.holdL) && std::isfinite(lane.holdR));
    }
}

void testOnOffTransitionsTakeEffectOnTheNextTick() {
    Rig rig;
    QUANTAP_NATIVE_EXPECT(same(rig.dsp(0.2f, 0.2f, 0.6f, 0.6f, 0).l, 0));
    QUANTAP_NATIVE_EXPECT(same(rig.dsp(0.2f, 0.2f, 0.6f, 0.6f, 1).l, 0.6f));
    QUANTAP_NATIVE_EXPECT(same(rig.dsp(0.2f, 0.2f, 0.6f, 0.6f, 0).l, 0));
    QUANTAP_NATIVE_EXPECT(same(rig.dsp(0.2f, 0.2f, 0.0f, 0.0f, 1).l, 0));
    rig.tick(0.1f, 0.1f, 0.7f, 0.7f, 1);
    rig.tick(0.1f, 0.1f, 0.7f, 0.7f, 0);
    QUANTAP_NATIVE_EXPECT(same(rig.take().dsp.l, 0.7f));
    QUANTAP_NATIVE_EXPECT(same(rig.take().dsp.l, 0));
    QUANTAP_NATIVE_EXPECT(same(rig.dsp(0.3f, 0.3f, 0, 0, 1).l, 0));
}

void testEveryRateReachesTheDSPLaneAt60And120Hz() {
    constexpr double kSources[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    constexpr int kMultipliers[] = {2, 4, 8, 16};
    constexpr int kBlocks[] = {512, 4096};
    constexpr double kDisplayHz[] = {60.0, 120.0};
    constexpr double kMeterHz = 120.0;
    constexpr float kTap = 0.05f;
    constexpr float kSpike = 0.9f;
    int checked = 0;
    for (double source : kSources) {
        for (int mult : kMultipliers) {
            if (source * mult > 768000.0) continue;
            for (int block : kBlocks) {
                const double blockSeconds = block / source;
                for (double displayHz : kDisplayHz) {
                    QuantapDSPRun* run = quantap_dsp_run_create();
                    Rig rig;
                    bool seen = false;
                    bool heldQuiet = false;
                    int nextBlock = 0;
                    int nextTick = 1;
                    const int spikeBlock = 3;
                    for (int frame = 1; frame <= static_cast<int>(displayHz / 2); frame++) {
                        const double displayAt = frame / displayHz;
                        while (nextTick / kMeterHz <= displayAt) {
                            const double tickAt = nextTick / kMeterHz;
                            while (nextBlock * blockSeconds <= tickAt) {
                                const float v = nextBlock == spikeBlock ? kSpike : 0.02f;
                                notePeak(run->peakL, v);
                                notePeak(run->peakR, v);
                                run->peakNoted.store(1, std::memory_order_release);
                                nextBlock += 1;
                            }
                            float dl = 0;
                            float dr = 0;
                            quantap_dsp_run_take_peaks(run, &dl, &dr);
                            rig.tick(kTap, kTap, dl, dr, 1);
                            nextTick += 1;
                        }
                        const QuantapVUMeterFrame f = rig.take();
                        seen = seen || same(f.dsp.l, kSpike);
                        heldQuiet = heldQuiet || same(f.dsp.l, 0.02f);
                        QUANTAP_NATIVE_EXPECT(!same(f.dsp.l, kTap));
                    }
                    QUANTAP_NATIVE_EXPECT(seen);
                    if (blockSeconds > 1.0 / displayHz) QUANTAP_NATIVE_EXPECT(heldQuiet);
                    quantap_dsp_run_destroy(run);
                    checked += 1;
                }
            }
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(checked, 18 * 2 * 2);
}

void testDSPMeterWindowsAdvanceOneTickAtATime() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    const double tickRate = quantap_spectrum_pump_cadence_hz();
    QUANTAP_NATIVE_EXPECT(tickRate > 1.0);
    const double left[] = {0.2, -0.5, 0.1, 0.8};
    const double right[] = {0.2, 0.4, 0.1, 0.3};
    quantap_dsp_run_enqueue_meter_windows(run, left, right, 4, tickRate);
    float l = 0.0f;
    float r = 0.0f;
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.2f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.2f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.5f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.4f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.1f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.1f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.3f);
    notePeak(run->peakL, 0.99f);
    notePeak(run->peakR, 0.99f);
    run->peakNoted.store(1, std::memory_order_release);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.3f);
    const double wideL[] = {0.1, 0.4, 0.2, 0.9};
    const double wideR[] = {0.1, 0.15, 0.2, 0.25};
    quantap_dsp_run_enqueue_meter_windows(run, wideL, wideR, 4, tickRate * 2.0);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.4f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.15f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.25f);
    const double badL[] = {std::numeric_limits<double>::quiet_NaN(), 0.25};
    const double badR[] = {0.1, std::numeric_limits<double>::infinity()};
    quantap_dsp_run_enqueue_meter_windows(run, badL, badR, 2, tickRate);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.1f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.25f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
    const float interleaved[] = {-0.3f, 0.6f, 0.7f, -0.2f};
    quantap_dsp_run_enqueue_meter_windows_interleaved(run, interleaved, 2, tickRate);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.3f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.6f);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.7f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.2f);
    quantap_dsp_run_enqueue_meter_windows(nullptr, left, right, 4, tickRate);
    quantap_dsp_run_enqueue_meter_windows(run, nullptr, right, 4, tickRate);
    quantap_dsp_run_enqueue_meter_windows(run, left, nullptr, 4, tickRate);
    quantap_dsp_run_enqueue_meter_windows(run, left, right, 0, tickRate);
    quantap_dsp_run_enqueue_meter_windows(run, left, right, -1, tickRate);
    quantap_dsp_run_enqueue_meter_windows(run, left, right, 4, 0.0);
    quantap_dsp_run_enqueue_meter_windows_interleaved(nullptr, interleaved, 2, tickRate);
    quantap_dsp_run_enqueue_meter_windows_interleaved(run, nullptr, 2, tickRate);
    quantap_dsp_run_enqueue_meter_windows_interleaved(run, interleaved, 0, tickRate);
    quantap_dsp_run_enqueue_meter_windows_interleaved(run, interleaved, 2, 0.0);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.7f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.2f);
    quantap_dsp_run_enqueue_meter_windows(run, left, right, 4, tickRate);
    quantap_dsp_run_request_reset(run);
    quantap_dsp_run_take_peaks(run, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
    quantap_dsp_run_destroy(run);
}

void testBallisticsMatchAt60And120Hz() {
    struct Segment {
        float input;
        int steps60;
    };
    constexpr Segment kSegments[] = {{0.5f, 30}, {0.0f, 30}, {0.95f, 30}, {0.1f, 30}, {0.0f, 240}};
    QuantapLiveMeterChannel at60{};
    QuantapLiveMeterChannel at120{};
    double now = 0;
    for (const Segment& seg : kSegments) {
        const float input = seg.input;
        for (int step = 0; step < seg.steps60; step++) {
            now += 1.0 / 60.0;
            quantap_live_meter_ballistics_step(&at60, input, 1.0 / 60.0, now);
            quantap_live_meter_ballistics_step(&at120, input, 1.0 / 120.0, now - 1.0 / 120.0);
            quantap_live_meter_ballistics_step(&at120, input, 1.0 / 120.0, now);
        }
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(at60.level, at120.level, 1e-3f);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(at60.hold, at120.hold, 1e-3f);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(VUMeterDSPLanePolicyTests) {
    testDSPOffClearsTheLaneAndKeepsTap();
    testDSPLaneIsTheDSPOutputPerChannel();
    testSilenceHotAndClippingPassThrough();
    testNonFiniteAndNegativeInputs();
    testOnOffTransitionsTakeEffectOnTheNextTick();
    testEveryRateReachesTheDSPLaneAt60And120Hz();
    testDSPMeterWindowsAdvanceOneTickAtATime();
    testBallisticsMatchAt60And120Hz();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testDelayNs() {
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_vu_meter_peak_delay_ns(0, 48000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_vu_meter_peak_delay_ns(48, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_vu_meter_peak_delay_ns(-1, 48000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_ns(48, 48000.0), 1000000);
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_ns(441, 44100.0), 10000000);
}

void testZeroDelayPassesThrough() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    quantap_vu_meter_peak_delay_push(&delay, 1000, 0.5f, 0.25f);
    float l = -1.0f;
    float r = -1.0f;
    quantap_vu_meter_peak_delay_read(&delay, 1000, 0, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.5f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.25f);
}

void testPulseWaitsForDelayThenAppears() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    const uint64_t delayNs = 50 * 1000 * 1000;
    quantap_vu_meter_peak_delay_push(&delay, 0, 0.8f, 0.4f);
    float l = 1.0f;
    float r = 1.0f;
    quantap_vu_meter_peak_delay_read(&delay, 20 * 1000 * 1000, delayNs, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
    quantap_vu_meter_peak_delay_read(&delay, 50 * 1000 * 1000, delayNs, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.4f);
}

void testLaterPeakReplacesOnceDue() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    const uint64_t delayNs = 10 * 1000 * 1000;
    quantap_vu_meter_peak_delay_push(&delay, 0, 0.2f, 0.2f);
    quantap_vu_meter_peak_delay_push(&delay, 5 * 1000 * 1000, 0.9f, 0.1f);
    float l = 0.0f;
    float r = 0.0f;
    quantap_vu_meter_peak_delay_read(&delay, 10 * 1000 * 1000, delayNs, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.2f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.2f);
    quantap_vu_meter_peak_delay_read(&delay, 15 * 1000 * 1000, delayNs, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.1f);
}

void testResetClearsPendingPeak() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_push(&delay, 0, 1.0f, 1.0f);
    float shownL = 0.0f;
    float shownR = 0.0f;
    quantap_vu_meter_peak_delay_read(&delay, 0, 0, &shownL, &shownR);
    QUANTAP_NATIVE_EXPECT_FLOAT6(shownL, 1.0f);
    quantap_vu_meter_peak_delay_reset(&delay);
    float l = 1.0f;
    float r = 1.0f;
    quantap_vu_meter_peak_delay_read(&delay, 100, 0, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
}

void testHoldsShownPeakUntilTheNextOneIsDue() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    quantap_vu_meter_peak_delay_push(&delay, 0, 0.8f, 0.4f);
    float l = 1.0f;
    float r = 1.0f;
    quantap_vu_meter_peak_delay_read(&delay, 50 * 1000 * 1000, 50 * 1000 * 1000, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.4f);
    quantap_vu_meter_peak_delay_push(&delay, 60 * 1000 * 1000, 0.2f, 0.1f);
    quantap_vu_meter_peak_delay_read(&delay, 70 * 1000 * 1000, 50 * 1000 * 1000, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.4f);
    quantap_vu_meter_peak_delay_read(&delay, 110 * 1000 * 1000, 50 * 1000 * 1000, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.2f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.1f);
}

void testDueSilenceReplacesTheHeldPeak() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    quantap_vu_meter_peak_delay_push(&delay, 0, 0.8f, 0.8f);
    float l = 0.0f;
    float r = 0.0f;
    quantap_vu_meter_peak_delay_read(&delay, 0, 0, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.8f);
    quantap_vu_meter_peak_delay_push(&delay, 10, 0.0f, 0.0f);
    quantap_vu_meter_peak_delay_read(&delay, 10, 0, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
}

void testSlewAbsorbsALatencyJump() {
    QuantapVUMeterPeakDelay delay{};
    quantap_vu_meter_peak_delay_reset(&delay);
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(nullptr, 0, 12), 12);
    const uint64_t t0 = 1000;
    const uint64_t ms = 1000 * 1000;
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(&delay, t0, 50 * ms), (int)(50 * ms));
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(&delay, t0 + 8 * ms, 0), (int)(42 * ms));
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(&delay, t0 + 16 * ms, 100 * ms), (int)(50 * ms));
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(&delay, t0, 0), (int)(50 * ms));
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_vu_meter_peak_delay_slew(&delay, t0 + 24 * ms, 0), (int)(42 * ms));
}

void testAlignSlewsTheDACDelayAndHolds() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    float l = -1.0f;
    float r = -1.0f;
    quantap_vu_meter_store_align_dsp(store, 0, 50 * 1000 * 1000, 1, 0.9f, 0.3f, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
    quantap_vu_meter_store_align_dsp(
        store, 50 * 1000 * 1000, 50 * 1000 * 1000, 1, 0.2f, 0.2f, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.3f);
    quantap_vu_meter_store_align_dsp(
        store, 58 * 1000 * 1000, 0, 1, 0.1f, 0.1f, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.3f);
    quantap_vu_meter_store_align_dsp(store, 58 * 1000 * 1000, 0, 0, 0.5f, 0.5f, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.0f);
    quantap_vu_meter_store_align_dsp(store, 58 * 1000 * 1000, 0, 1, 0.4f, 0.4f, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 0.4f);
    quantap_vu_meter_store_destroy(store);
}

} // namespace

QUANTAP_NATIVE_TEST(VUMeterPeakDelayPolicyTests) {
    testDelayNs();
    testZeroDelayPassesThrough();
    testPulseWaitsForDelayThenAppears();
    testLaterPeakReplacesOnceDue();
    testResetClearsPendingPeak();
    testHoldsShownPeakUntilTheNextOneIsDue();
    testDueSilenceReplacesTheHeldPeak();
    testSlewAbsorbsALatencyJump();
    testAlignSlewsTheDACDelayAndHolds();
    return 0;
}

} // namespace sub_1

namespace sub_2 {
namespace {

constexpr double kSourceRates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
constexpr int kMultipliers[] = {1, 2, 4, 8, 16};
constexpr double kMaxOutputRate = 768000.0;
constexpr double kMeterTickHz = 120.0;

QuantapVUMeterFrame frameWithTap(float level, double fill) {
    QuantapVUMeterFrame f = quantap_vu_meter_frame_silent();
    f.tap.l = level;
    f.tap.r = level * 0.5f;
    f.dac.holdL = level;
    f.fill = fill;
    return f;
}

void testTakeDisplayKeepsPeakSincePreviousTake() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QuantapVUMeterFrame f = frameWithTap(0.2f, 0.1);
    quantap_vu_meter_store_publish(store, &f);
    f = frameWithTap(0.9f, 0.2);
    quantap_vu_meter_store_publish(store, &f);
    f = frameWithTap(0.3f, 0.3);
    quantap_vu_meter_store_publish(store, &f);
    QuantapVUMeterFrame out{};
    quantap_vu_meter_store_take_display(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.9f);
    QUANTAP_NATIVE_EXPECT(out.tap.r == 0.45f);
    QUANTAP_NATIVE_EXPECT(out.dac.holdL == 0.9f);
    QUANTAP_NATIVE_EXPECT(out.fill == 0.3);
    quantap_vu_meter_store_take_display(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.3f);
    f = frameWithTap(0.8f, 0.4);
    quantap_vu_meter_store_publish(store, &f);
    f = frameWithTap(0.1f, 0.5);
    quantap_vu_meter_store_publish(store, &f);
    quantap_vu_meter_store_snapshot(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.1f);
    quantap_vu_meter_store_take_display(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.8f);
    f = frameWithTap(0.7f, 0.6);
    quantap_vu_meter_store_publish(store, &f);
    quantap_vu_meter_store_reset(store);
    quantap_vu_meter_store_take_display(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.0f);
    quantap_vu_meter_store_take_display(nullptr, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.0f);
    quantap_vu_meter_store_destroy(store);
}

void testDisplayRatesNeverDropAPublish() {
    constexpr double kDisplayHz[] = {60.0, 120.0, 144.0};
    for (double displayHz : kDisplayHz) {
        for (int spike = 3; spike < 40; spike += 7) {
            QuantapVUMeterStore* store = quantap_vu_meter_store_create();
            bool seen = false;
            int publish = 0;
            for (int frame = 1; frame <= 60; frame++) {
                const double displayAt = frame / displayHz;
                for (;;) {
                    const double jitter = (publish % 3 == 1) ? 0.003 : 0.0;
                    if ((publish / kMeterTickHz) + jitter > displayAt) {
                        break;
                    }
                    const QuantapVUMeterFrame f = frameWithTap(publish == spike ? 1.0f : 0.1f, 0);
                    quantap_vu_meter_store_publish(store, &f);
                    publish += 1;
                }
                QuantapVUMeterFrame out{};
                quantap_vu_meter_store_take_display(store, &out);
                seen = seen || out.tap.l == 1.0f;
            }
            QUANTAP_NATIVE_EXPECT(seen);
            quantap_vu_meter_store_destroy(store);
        }
    }
}

void testEveryOutputRateReachesTheMeter() {
    int checked = 0;
    for (double source : kSourceRates) {
        for (int mult : kMultipliers) {
            const double rate = source * mult;
            if (rate > kMaxOutputRate) {
                continue;
            }
            const uint32_t block = quantap_tap_hal_buffer_frames(rate);
            QUANTAP_NATIVE_EXPECT(block >= 512);
            QUANTAP_NATIVE_EXPECT(block <= 4096);
            QUANTAP_NATIVE_EXPECT(block <= static_cast<uint32_t>(quantapTapMaxIOFrames));
            const double ioHz = rate / block;
            QUANTAP_NATIVE_EXPECT(ioHz > 80.0);
            QUANTAP_NATIVE_EXPECT(ioHz < 190.0);
            for (int spike = 0; spike < 12; spike++) {
                QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
                bool seen = false;
                int io = 0;
                for (int tick = 1; tick <= 24; tick++) {
                    while (io / ioHz <= tick / kMeterTickHz) {
                        const float level = io == spike ? 1.0f : 0.05f;
                        quantap_pcm_ring_meter_note_output(meter, level, level);
                        io += 1;
                    }
                    float l = 0;
                    float r = 0;
                    quantap_pcm_ring_meter_take_display(meter, &l, &r);
                    seen = seen || l == 1.0f;
                }
                QUANTAP_NATIVE_EXPECT(seen);
                quantap_pcm_ring_meter_destroy(meter);
            }
            checked += 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(checked, 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(705600.0), 4096u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(768000.0), 4096u);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(VUMeterRatePolicyTests) {
    testTakeDisplayKeepsPeakSincePreviousTake();
    testDisplayRatesNeverDropAPublish();
    testEveryOutputRateReachesTheMeter();
}

} // namespace sub_2
