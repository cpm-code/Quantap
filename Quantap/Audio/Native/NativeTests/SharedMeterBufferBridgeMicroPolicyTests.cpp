#include "NativeTestAssert.hpp"
#include "SpectrumFFTInternal.h"
#include "SharedMeterBufferBridge.h"
#include "SpectrumFFT.h"
#include "SpectrumFFTRing.h"
#include "SpectrumSharedBufferBridge.h"

#include <cstring>
#include <vector>

#include "NativeTestAssert.hpp"
#include "SharedMeterBufferBridge.h"
#include "SpectrumFFT.h"
#include "SpectrumFFTRing.h"
#include "SpectrumSharedBufferBridge.h"

#include <cstring>
#include <vector>

namespace SharedMeterBufferBridgeMicroPolicyTestsSupport {

inline void publishTapSpectrumFixture(QuantapSpectrumStore* store) {
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    std::vector<float> tapDb = {-6.0f, -12.0f, -18.0f, -24.0f};
    std::vector<float> tapSec = {-3.0f, -9.0f, -15.0f, -21.0f};
    lanes[quantapSpectrumLaneTap].db = tapDb.data();
    lanes[quantapSpectrumLaneTap].dbCount = (int)tapDb.size();
    lanes[quantapSpectrumLaneTap].dbSecondary = tapSec.data();
    lanes[quantapSpectrumLaneTap].dbSecondaryCount = (int)tapSec.size();
    lanes[quantapSpectrumLaneTap].sampleRate = kPCMRate48000;
    lanes[quantapSpectrumLaneTap].fftSize = 8;
    QuantapSpectrumFrameScalars scalars = quantap_spectrum_frame_scalars_silent();
    scalars.hopSeq = 42;
    scalars.dspLive = 1;
    scalars.dspPipeSampleRate = 96000.0;
    scalars.deltaKind = 1;
    std::strncpy(scalars.deltaTitle, "DSP - Source", sizeof(scalars.deltaTitle) - 1);
    scalars.meters.rmsDb = -1.5;
    scalars.sourceOutBits = 24;
    quantap_spectrum_store_publish(store, lanes, &scalars);
}

} // namespace SharedMeterBufferBridgeMicroPolicyTestsSupport

namespace {
using namespace SharedMeterBufferBridgeMicroPolicyTestsSupport;

void testSilentAndRoundTrip() {
    QuantapVUMeterFrame silent = quantap_vu_meter_frame_silent();
    QUANTAP_NATIVE_EXPECT_EQ(silent.holding, 0);
    QUANTAP_NATIVE_EXPECT(silent.tap.l == 0.0f);
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    QuantapVUMeterFrame frame = silent;
    frame.tap.l = 0.5f;
    frame.tap.r = 0.25f;
    frame.holding = 1;
    frame.fill = 0.8;
    quantap_vu_meter_store_publish(store, &frame);
    QuantapVUMeterFrame out{};
    quantap_vu_meter_store_snapshot(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.5f);
    QUANTAP_NATIVE_EXPECT(out.tap.r == 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(out.holding, 1);
    QUANTAP_NATIVE_EXPECT(out.fill == 0.8);
    const QuantapDelayFrameSnap delayIn{1, 4096, 2048, 16};
    quantap_vu_meter_store_publish_delay(store, &delayIn);
    QuantapDelayFrameSnap delayOut{};
    quantap_vu_meter_store_snapshot_delay(store, &delayOut);
    QUANTAP_NATIVE_EXPECT_EQ(delayOut.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(delayOut.tapFrames, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(delayOut.compareFrames, 2048);
    QUANTAP_NATIVE_EXPECT_EQ(delayOut.multiplier, 16);
    quantap_vu_meter_store_reset(store);
    quantap_vu_meter_store_snapshot(store, &out);
    QUANTAP_NATIVE_EXPECT(out.tap.l == 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(out.holding, 0);
    quantap_vu_meter_store_destroy(store);
}

void testDisplayTickPublishesFrameAndDelay() {
    QuantapVUMeterStore* store = quantap_vu_meter_store_create();
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    QuantapVUMeterTickInputs in{};
    in.tapL = 0.4f;
    in.tapR = 0.3f;
    in.dspOn = 1;
    in.dspInputL = 0.2f;
    in.dspInputR = 0.25f;
    in.fill = 0.5;
    in.holding = 1;
    in.delayDSPOn = 1;
    in.delayTapFrames = 100;
    in.delayCompareFrames = 50;
    in.delayMultiplier = 16;
    quantap_vu_meter_store_display_tick(store, &in);
    QuantapVUMeterFrame out{};
    quantap_vu_meter_store_snapshot(store, &out);
    static constexpr float kTap[] = {0.4f, 0.3f};
    static constexpr float kDSP[] = {0.2f, 0.25f};
    QUANTAP_NATIVE_EXPECT(out.tap.l == kTap[0]);
    QUANTAP_NATIVE_EXPECT(out.tap.r == kTap[1]);
    QUANTAP_NATIVE_EXPECT(out.dsp.l == kDSP[0]);
    QUANTAP_NATIVE_EXPECT(out.dsp.r == kDSP[1]);
    QUANTAP_NATIVE_EXPECT(out.fill == 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(out.holding, 1);
    QuantapDelayFrameSnap delay{};
    quantap_vu_meter_store_snapshot_delay(store, &delay);
    QUANTAP_NATIVE_EXPECT_EQ(delay.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(delay.tapFrames, 100);
    QUANTAP_NATIVE_EXPECT_EQ(delay.multiplier, 16);
    quantap_vu_meter_store_destroy(store);
}

void testSpectrumAxisRoundTrip() {
    const double fMin = 20.0;
    const double fMax = 20000.0;
    static constexpr double kHz[] = {30.0, 440.0, 1000.0, 15000.0};
    for (double hz : kHz) {
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_spectrum_axis_hz(quantap_spectrum_axis_t(hz, fMin, fMax), fMin, fMax), hz);
    }
    const double mid = quantap_spectrum_axis_hz(0.5, fMin, fMax);
    QUANTAP_NATIVE_EXPECT(mid > fMin);
    QUANTAP_NATIVE_EXPECT(mid < fMax);
}

void testHopFIFOKeepsNewestFrames() {
    quantap_spectrum_hop_state_destroy(nullptr);
    quantap_spectrum_hop_state_rebuild(nullptr, 8, -120.f);
    quantap_spectrum_hop_state_append_fifo(nullptr, nullptr, 4, 4);
    QuantapSpectrumHopState* hop = quantap_spectrum_hop_create();
    if (hop == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_spectrum_hop_state_rebuild(hop, 8, -120.f);
    std::vector<float> frames(12);
    for (int i = 0; i < 6; ++i) {
        frames[(size_t)i * 2] = (float)i;
        frames[(size_t)i * 2 + 1] = (float)i + 0.5f;
    }
    quantap_spectrum_hop_state_append_fifo(hop, frames.data(), 6, 4);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_hop_state_pending_frames(hop) == 4);
    quantap_spectrum_hop_state_linearize_fifo(hop, 4);
    const float* newest = quantap_spectrum_hop_state_linear_samples(hop);
    QUANTAP_NATIVE_EXPECT(newest != nullptr);
    if (newest != nullptr) {
        QUANTAP_NATIVE_EXPECT(newest[0] == 2.f);
        QUANTAP_NATIVE_EXPECT(newest[6] == 5.f);
    }
    quantap_spectrum_hop_state_destroy(hop);
}

void testSilentChromeAndRoundTrip() {
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    QuantapSpectrumChrome chrome = quantap_spectrum_chrome_silent();
    QUANTAP_NATIVE_EXPECT_EQ(chrome.hopSeq, 0u);
    QUANTAP_NATIVE_EXPECT(chrome.tapLive == 0);
    QuantapSpectrumFrameScalars silent = quantap_spectrum_frame_scalars_silent();
    QUANTAP_NATIVE_EXPECT_EQ(silent.hopSeq, 0u);
    publishTapSpectrumFixture(store);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 42u);
    quantap_spectrum_store_snapshot_chrome(store, &chrome);
    static constexpr struct {
        int hopSeq;
        int tapLive;
        int dspLive;
        double tapRate;
        double tapNyq;
        double overlayNyq;
        int deltaKind;
        double rmsDb;
        int sourceBits;
    } kExpect = {42, 1, 1, kPCMRate48000, 24000.0, kPCMRate48000, 1, -1.5, 24};
    QUANTAP_NATIVE_EXPECT_EQ(chrome.hopSeq, (uint32_t)kExpect.hopSeq);
    QUANTAP_NATIVE_EXPECT(chrome.tapLive == kExpect.tapLive);
    QUANTAP_NATIVE_EXPECT(chrome.dspLive == kExpect.dspLive);
    QUANTAP_NATIVE_EXPECT(chrome.tapSampleRate == kExpect.tapRate);
    QUANTAP_NATIVE_EXPECT(chrome.tapNyquist == kExpect.tapNyq);
    QUANTAP_NATIVE_EXPECT(chrome.overlayNyquist == kExpect.overlayNyq);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.deltaKind, kExpect.deltaKind);
    QUANTAP_NATIVE_EXPECT(std::strcmp(chrome.deltaTitle, "DSP - Source") == 0);
    QUANTAP_NATIVE_EXPECT(chrome.meters.rmsDb == kExpect.rmsDb);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.sourceOutBits, kExpect.sourceBits);
    QuantapSpectrumLaneOut outs[quantapSpectrumLaneCount]{};
    std::vector<float> outDb(8, 0.0f);
    std::vector<float> outSec(8, 0.0f);
    outs[quantapSpectrumLaneTap].db = outDb.data();
    outs[quantapSpectrumLaneTap].dbCap = (int)outDb.size();
    outs[quantapSpectrumLaneTap].dbSecondary = outSec.data();
    outs[quantapSpectrumLaneTap].dbSecondaryCap = (int)outSec.size();
    QuantapSpectrumFrameScalars pulled{};
    quantap_spectrum_store_copy_frame(store, outs, &pulled);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbCount, 4);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbSecondaryCount, 4);
    static constexpr float kDb[] = {-6.0f, -24.0f};
    static constexpr float kSec[] = {-9.0f};
    QUANTAP_NATIVE_EXPECT(outDb[0] == kDb[0]);
    QUANTAP_NATIVE_EXPECT(outDb[3] == kDb[1]);
    QUANTAP_NATIVE_EXPECT(outSec[1] == kSec[0]);
    QUANTAP_NATIVE_EXPECT(outs[quantapSpectrumLaneTap].sampleRate == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].fftSize, 8);
    QUANTAP_NATIVE_EXPECT_EQ(pulled.hopSeq, 42u);
    QUANTAP_NATIVE_EXPECT(pulled.dspPipeSampleRate == 96000.0);
    quantap_spectrum_store_reset(store);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 0u);
    quantap_spectrum_store_snapshot_chrome(store, &chrome);
    QUANTAP_NATIVE_EXPECT(chrome.tapLive == 0);
    quantap_spectrum_store_destroy(store);
}

// Every lane read for one refresh is the same instant between two frames.

// One read reports every lane's source counts next to what it wrote, so a
// reader reusing last frame's buffers sees a size change without a probe.

} // namespace

int runSharedMeterBufferBridgeMicroPolicyTestsMore();

QUANTAP_NATIVE_TEST(SharedMeterBufferBridgeMicroPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testSilentAndRoundTrip();
    testDisplayTickPublishesFrameAndDelay();
    testSpectrumAxisRoundTrip();
    testHopFIFOKeepsNewestFrames();
    testSilentChromeAndRoundTrip();
    if (runSharedMeterBufferBridgeMicroPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace SharedMeterBufferBridgeMicroPolicyTestsSupport;

void publishLevel(QuantapSpectrumStore* store, uint32_t hopSeq, float tapDb, float dspDb) {
    float tap[4] = {tapDb, tapDb, tapDb, tapDb};
    float dsp[4] = {dspDb, dspDb, dspDb, dspDb};
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    lanes[quantapSpectrumLaneTap] = {tap, 4, nullptr, 0, kPCMRate48000, 8};
    lanes[quantapSpectrumLaneDSP] = {dsp, 4, nullptr, 0, kPCMRate48000, 8};
    QuantapSpectrumFrameScalars scalars = quantap_spectrum_frame_scalars_silent();
    scalars.hopSeq = hopSeq;
    quantap_spectrum_store_publish(store, lanes, &scalars);
}

struct PresentRead {
    float tap[4] = {};
    float dsp[4] = {};
    uint32_t hopSeq = 0;
};

PresentRead readPresent(QuantapSpectrumStore* store, uint64_t presentSeq) {
    PresentRead read;
    QuantapSpectrumLaneOut outs[quantapSpectrumLaneCount]{};
    outs[quantapSpectrumLaneTap].db = read.tap;
    outs[quantapSpectrumLaneTap].dbCap = 4;
    outs[quantapSpectrumLaneDSP].db = read.dsp;
    outs[quantapSpectrumLaneDSP].dbCap = 4;
    QuantapSpectrumFrameScalars scalars{};
    quantap_spectrum_store_copy_present(store, presentSeq, outs, &scalars);
    read.hopSeq = scalars.hopSeq;
    return read;
}

void testDisplayPumpPublishRoundTrip() {
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    float tapDb[4] = {-12.0f, -18.0f, -24.0f, -30.0f};
    QuantapSpectrumLaneIn lanes[quantapSpectrumLaneCount]{};
    lanes[quantapSpectrumLaneTap].db = tapDb;
    lanes[quantapSpectrumLaneTap].dbCount = 4;
    lanes[quantapSpectrumLaneTap].sampleRate = kPCMRate44100;
    lanes[quantapSpectrumLaneTap].fftSize = 8;
    QuantapSpectrumPublishScalarsIn scalarsIn{};
    scalarsIn.dspLive = 1;
    scalarsIn.deltaKind = 1;
    scalarsIn.hopSeq = 42;
    scalarsIn.meters.rmsDb = -6.0;
    std::strncpy(scalarsIn.deltaTitle, "DSP − Source", sizeof(scalarsIn.deltaTitle) - 1);
    quantap_spectrum_store_display_publish(store, lanes, &scalarsIn);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_store_hop_seq(store) == 42u);
    QuantapSpectrumChrome chrome{};
    quantap_spectrum_store_snapshot_chrome(store, &chrome);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.dspLive, 1);
    QUANTAP_NATIVE_EXPECT(chrome.meters.rmsDb == -6.0);
    quantap_spectrum_store_destroy(store);
}

void testPresentBlendsAllLanesAtOneTime() {
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QuantapSpectrumPresentTick tick{};
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_spectrum_store_present_tick(store, 1.0, &tick), 0);
    QUANTAP_NATIVE_EXPECT_EQ(tick.running, 0);
    publishLevel(store, 1, -60.0f, -20.0f);
    quantap_spectrum_store_present_tick(store, 0.0, &tick);
    const double first = tick.newestSeconds;
    const double target = first + tick.latencySeconds;
    const uint64_t atFirst = quantap_spectrum_store_present_tick(store, target, &tick);
    QUANTAP_NATIVE_EXPECT_EQ(tick.running, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(tick.presentSeconds, first, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(readPresent(store, atFirst).tap[0], -60.0f, 1e-4f);
    publishLevel(store, 2, -40.0f, -40.0f);
    quantap_spectrum_store_present_tick(store, 0.0, &tick);
    const double second = tick.newestSeconds;
    QUANTAP_NATIVE_EXPECT(second > first);
    const uint64_t mid = quantap_spectrum_store_present_tick(store, target + (second - first) * 0.5, &tick);
    QUANTAP_NATIVE_EXPECT(mid > atFirst);
    QUANTAP_NATIVE_EXPECT(tick.presentSeconds > first);
    QUANTAP_NATIVE_EXPECT(tick.presentSeconds < second);
    const float weight = static_cast<float>((tick.presentSeconds - first) / (second - first));
    const PresentRead a = readPresent(store, mid);
    const PresentRead b = readPresent(store, mid);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(a.tap[0], -60.0f + 20.0f * weight, 1e-3f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(a.dsp[3], -20.0f - 20.0f * weight, 1e-3f);
    QUANTAP_NATIVE_EXPECT(a.tap[2] == b.tap[2]);
    QUANTAP_NATIVE_EXPECT(a.dsp[1] == b.dsp[1]);
    QUANTAP_NATIVE_EXPECT_EQ((int)a.hopSeq, 2);
    // Producer sequence is unchanged for numeric chrome and hop gating.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 2u);
    // The same refresh again changes nothing.
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_store_present_tick(store, 0.0, nullptr) == mid);
    // Reset restarts the clock on the silent frame; nothing slides across it.
    quantap_spectrum_store_reset(store);
    const uint64_t cleared = quantap_spectrum_store_present_tick(store, target + 1.0, &tick);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(tick.presentSeconds, tick.newestSeconds, 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ((int)readPresent(store, cleared).hopSeq, 0);
    quantap_spectrum_store_destroy(store);
}

void testLaneTotalsReportSourceCountsInOneRead() {
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    publishTapSpectrumFixture(store);
    QuantapSpectrumLaneOut outs[quantapSpectrumLaneCount]{};
    float shortDb[2] = {};
    outs[quantapSpectrumLaneTap].db = shortDb;
    outs[quantapSpectrumLaneTap].dbCap = 2;
    QuantapSpectrumFrameScalars scalars{};
    quantap_spectrum_store_copy_frame(store, outs, &scalars);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbCount, 2);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbTotal, 4);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbSecondaryCount, 4);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneTap].dbSecondaryTotal, 4);
    QUANTAP_NATIVE_EXPECT(shortDb[0] == -6.0f);
    QUANTAP_NATIVE_EXPECT(shortDb[1] == -12.0f);
    QUANTAP_NATIVE_EXPECT_EQ(outs[quantapSpectrumLaneDSP].dbTotal, 0);
    quantap_spectrum_store_reset(store);

    QuantapSpectrumPresentTick tick{};
    publishLevel(store, 1, -60.0f, -20.0f);
    quantap_spectrum_store_present_tick(store, 0.0, &tick);
    const double first = tick.newestSeconds;
    const double target = first + tick.latencySeconds;
    quantap_spectrum_store_present_tick(store, target, &tick);
    publishLevel(store, 2, -40.0f, -40.0f);
    quantap_spectrum_store_present_tick(store, 0.0, &tick);
    const double second = tick.newestSeconds;
    const uint64_t mid = quantap_spectrum_store_present_tick(store, target + (second - first) * 0.5, &tick);
    const PresentRead full = readPresent(store, mid);
    QuantapSpectrumLaneOut blend[quantapSpectrumLaneCount]{};
    float dspShort[2] = {};
    blend[quantapSpectrumLaneDSP].db = dspShort;
    blend[quantapSpectrumLaneDSP].dbCap = 2;
    quantap_spectrum_store_copy_present(store, mid, blend, &scalars);
    QUANTAP_NATIVE_EXPECT_EQ(blend[quantapSpectrumLaneDSP].dbCount, 2);
    QUANTAP_NATIVE_EXPECT_EQ(blend[quantapSpectrumLaneDSP].dbTotal, 4);
    QUANTAP_NATIVE_EXPECT_EQ(blend[quantapSpectrumLaneTap].dbTotal, 4);
    QUANTAP_NATIVE_EXPECT(dspShort[0] == full.dsp[0]);
    QUANTAP_NATIVE_EXPECT(dspShort[1] == full.dsp[1]);
    quantap_spectrum_store_destroy(store);
}

} // namespace

int runSharedMeterBufferBridgeMicroPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testDisplayPumpPublishRoundTrip();
    testPresentBlendsAllLanesAtOneTime();
    testLaneTotalsReportSourceCountsInOneRead();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSharedMeterBufferBridgeMicroPolicyTestsMore() { return more_section::runSharedMeterBufferBridgeMicroPolicyTestsMore(); }
