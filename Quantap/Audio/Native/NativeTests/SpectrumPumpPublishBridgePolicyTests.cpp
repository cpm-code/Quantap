#include "NativeTestAssert.hpp"
#include "SpectrumFFTInternal.h"
#include "SourceToSink.h"
#include "SpectrumFFT.h"
#include "SpectrumPolicyBridge.h"
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpExecuteBridgeInternal.hpp"
#include "SpectrumPumpPublishBridge.h"
#include "SpectrumPumpPublishBridgeInternal.hpp"
#include "SpectrumFFTRing.h"
#include "SpectrumSharedBufferBridge.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

namespace {

using SpectrumPumpPublish::snapshotLane;

void testCombDetectRegularSpacing() {
    std::vector<float> comb(128, -80.f);
    for (int k = 10; k < 128; k += 10) {
        comb[static_cast<size_t>(k)] = -20.f;
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_comb_detect(comb.data(), static_cast<int>(comb.size()), kPCMRate48000, 256), 1);
}

void testCombDetectRejectsIrregular() {
    std::vector<float> irregular(128, -80.f);
    irregular[10] = -20.f;
    irregular[25] = -20.f;
    irregular[40] = -20.f;
    irregular[70] = -20.f;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_comb_detect(
            irregular.data(), static_cast<int>(irregular.size()), kPCMRate48000, 256),
        0);
}

void testProductionPublishSilentStore() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QuantapSpectrumPumpPublishIn tick{};
    tick.didFFT = 1;
    tick.hopSeq = 7;
    quantap_spectrum_pump_context_production_publish(ctx, store, &tick);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 8u);
    quantap_spectrum_store_destroy(store);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testProductionPublishReusesScratchWithStableOutput() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QuantapSpectrumHopState* hop = quantap_spectrum_hop_create();
    constexpr int fftN = 256;
    const int bins = fftN / 2 + 1;
    quantap_spectrum_hop_state_rebuild(hop, fftN, -120.f);
    quantap_spectrum_hop_state_reset_paint(hop, -30.f);
    if (double* mag = quantap_spectrum_hop_state_mag(hop, 0)) {
        for (int k = 0; k < bins; ++k) {
            mag[k] = 1e-6;
        }
        for (int k = 10; k < bins; k += 10) {
            mag[k] = 0.1;
        }
    }

    QuantapSpectrumPumpPublishIn tick{};
    tick.didFFT = 1;
    tick.tap.hop = hop;
    tick.tap.hasFFT = 1;
    tick.tap.sampleRate = kPCMRate48000;
    tick.tap.fftSize = fftN;
    tick.tap.secondaryNone = 1;

    auto publishCopy = [&](std::vector<float>* db, QuantapSpectrumChrome* chrome) {
        quantap_spectrum_pump_context_production_publish(ctx, store, &tick);
        quantap_spectrum_store_snapshot_chrome(store, chrome);
        db->assign(static_cast<size_t>(bins), 0.f);
        QuantapSpectrumLaneOut lanes[quantapSpectrumLaneCount]{};
        lanes[quantapSpectrumLaneTap].db = db->data();
        lanes[quantapSpectrumLaneTap].dbCap = static_cast<int>(db->size());
        QuantapSpectrumFrameScalars scalars{};
        quantap_spectrum_store_copy_frame(store, lanes, &scalars);
        db->resize(static_cast<size_t>(std::max(lanes[quantapSpectrumLaneTap].dbCount, 0)));
    };

    QuantapSpectrumChrome first{};
    QuantapSpectrumChrome second{};
    std::vector<float> dbFirst;
    std::vector<float> dbSecond;
    publishCopy(&dbFirst, &first);
    publishCopy(&dbSecond, &second);
    QUANTAP_NATIVE_EXPECT_EQ(first.hopSeq + 1, second.hopSeq);
    QUANTAP_NATIVE_EXPECT_EQ(first.combKind, second.combKind);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(dbFirst.size()), static_cast<int>(dbSecond.size()));
    QUANTAP_NATIVE_EXPECT(dbFirst == dbSecond);
    quantap_spectrum_hop_state_destroy(hop);
    quantap_spectrum_store_destroy(store);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testSnapshotLaneUsesPaintWithoutHasFFTFlag() {
    QuantapSpectrumHopState* hop = quantap_spectrum_hop_create();
    quantap_spectrum_hop_state_rebuild(hop, 8, -120.f);
    quantap_spectrum_hop_state_reset_paint(hop, -30.f);

    QuantapSpectrumPumpAnalyserIn in{};
    in.hop = hop;
    in.hasFFT = 0;
    in.sampleRate = kPCMRate44100;
    in.fftSize = 8;
    in.secondaryNone = 1;

    SpectrumPumpLaneScratch lane{};
    snapshotLane(&in, 0, &lane);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_hop_state_paint_live_count(hop, 0) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(lane.db.size()), quantap_spectrum_hop_state_paint_live_count(hop, 0));
    QUANTAP_NATIVE_EXPECT_EQ(lane.fftSize, 8);
    QUANTAP_NATIVE_EXPECT_DBL9(lane.sampleRate, kPCMRate44100);
    quantap_spectrum_hop_state_destroy(hop);
}

void testConcurrentPublishAndCopyCoherent() {
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(128, 512);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    quantap_spectrum_ring_set_armed(ring, 1);
    std::atomic<bool> readerStarted{false};
    std::atomic<bool> stop{false};
    std::atomic<int> copyFailures{0};
    std::atomic<int> copySuccesses{0};

    std::thread reader([&] {
        std::vector<float> scratch(256 * 2, 0.0f);
        readerStarted.store(true, std::memory_order_release);
        while (!stop.load(std::memory_order_acquire)) {
            double rate = 0.0;
            uint64_t seq = 0;
            const int n = quantap_spectrum_ring_copy_latest(
                ring, scratch.data(), 64, &rate, &seq);
            if (n <= 0) {
                continue;
            }
            ++copySuccesses;
            for (int i = 0; i < n; ++i) {
                const float l = scratch[static_cast<size_t>(i) * 2];
                const float r = scratch[static_cast<size_t>(i) * 2 + 1];
                if (!std::isfinite(l) || !std::isfinite(r)) {
                    copyFailures.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                if (std::fabs(l - r) > 1e-4f) {
                    copyFailures.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
            }
        }
    });

    while (!readerStarted.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::vector<float> block(32 * 2, 0.0f);
    for (int iter = 0; iter < 4000 || (copySuccesses.load(std::memory_order_acquire) == 0 && iter < 200000); ++iter) {
        const float v = static_cast<float>(iter) * 0.001f;
        for (size_t i = 0; i < block.size(); i += 2) {
            block[i] = v;
            block[i + 1] = v;
        }
        quantap_spectrum_ring_write_interleaved(
            ring, block.data(), 32, kPCMRate48000, 0, 0);
        if (iter >= 4000 && (iter & 63) == 0) {
            std::this_thread::yield();
        }
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    QUANTAP_NATIVE_EXPECT(copySuccesses.load() > 0);
    QUANTAP_NATIVE_EXPECT_EQ(copyFailures.load(), 0);
    quantap_spectrum_ring_destroy(ring);
}

void testClearThenPublishStillCoherent() {
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(32, 64);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    quantap_spectrum_ring_set_armed(ring, 1);
    std::vector<float> block(4 * 2, 1.0f);
    quantap_spectrum_ring_write_interleaved(ring, block.data(), 4, kPCMRate44100, 0, 0);
    quantap_spectrum_ring_clear(ring);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_published_count(ring), 0u);
    for (float& v : block) {
        v = 0.25f;
    }
    quantap_spectrum_ring_write_interleaved(ring, block.data(), 4, kPCMRate48000, 0, 0);
    std::vector<float> dest(8, -1.0f);
    double rate = 0.0;
    uint64_t seq = 0;
    const int got = quantap_spectrum_ring_copy_latest(ring, dest.data(), 4, &rate, &seq);
    QUANTAP_NATIVE_EXPECT_EQ(got, 4);
    QUANTAP_NATIVE_EXPECT(rate == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_FLOAT5(dest[0], 0.25f);
    quantap_spectrum_ring_destroy(ring);
}

void testTickSourceToSinkNullGuardsAndSingleHopPublish() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_context_tick_source_to_sink(nullptr, nullptr, nullptr), 0);

    const int fftN = quantap_spectrum_usage_resolve(kPCMRate44100).fftSize;

    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QuantapSpectrumStore* store = quantap_spectrum_store_create();
    QuantapSpectrumRing* tapRing = quantap_spectrum_ring_create(fftN * 2, fftN);
    quantap_spectrum_ring_set_armed(tapRing, 1);

    QuantapSpectrumPumpPushMode mode{};
    mode.fftSize = fftN;
    mode.floorDb = -120.0;
    mode.peakHoldSeconds = 1.7;
    mode.rmsTauSeconds = 0.3;
    mode.lufsOffsetDb = -0.691;
    quantap_spectrum_pump_context_set_push_mode(ctx, &mode, &mode);
    QuantapSpectrumPumpPublishChrome chrome{};
    chrome.secondaryNone = 1;
    quantap_spectrum_pump_context_set_publish_chrome(ctx, &chrome);

    QuantapSourceToSinkDSPChrome dsp{};
    QuantapSourceToSinkSourceChrome src{};
    src.rate = kPCMRate44100;
    src.payloadKind = 16;
    src.confirmWindows = 2;
    src.bits = 16;
    quantap_source_to_sink_test_set_chrome(&dsp, &src);

    QuantapSpectrumPumpSourceToSinkTickIn tickIn{};
    tickIn.runsFFT = 1;
    tickIn.now = 100.0;
    tickIn.ringTap = tapRing;

    // Idle before any samples are written.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_context_tick_source_to_sink(ctx, store, &tickIn), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 0u);

    std::vector<float> samples(static_cast<size_t>(fftN) * 2, 0.25f);
    quantap_spectrum_ring_write_interleaved(tapRing, samples.data(), fftN, kPCMRate44100, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_context_tick_source_to_sink(ctx, store, &tickIn), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(store), 1u);
    QuantapSpectrumChrome published{};
    quantap_spectrum_store_snapshot_chrome(store, &published);
    QUANTAP_NATIVE_EXPECT_EQ(published.sourceOutBits, 16);

    quantap_source_to_sink_test_set_chrome(nullptr, nullptr);
    quantap_spectrum_ring_destroy(tapRing);
    quantap_spectrum_store_destroy(store);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testRecordingFloorRingWraparoundAndGatherResetPreservesCapacity() {
    SpectrumPumpExecute::RecordingFloorAverage trough{};
    QUANTAP_NATIVE_EXPECT(!std::isfinite(trough.push(std::nullopt, 100.0, 0.0)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(trough.push(std::nan(""), 100.1, 0.0)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(trough.push(-INFINITY, 100.2, 0.0)));
    QUANTAP_NATIVE_EXPECT_EQ(trough.push(-60.0, 10.0, 0.0), -60.0);
    QUANTAP_NATIVE_EXPECT_EQ(trough.push(-80.0, 11.0, 0.0), -80.0);
    QUANTAP_NATIVE_EXPECT_EQ(trough.push(std::nullopt, 15.1, 0.0), -80.0);
    QUANTAP_NATIVE_EXPECT_EQ(trough.push(-70.0, 15.2, 0.0), -80.0);
    trough.reset();
    QUANTAP_NATIVE_EXPECT(!std::isfinite(trough.push(std::nullopt, 20.0, 0.0)));
    SpectrumPumpExecute::RecordingFloorAverage shortWin{};
    (void)shortWin.push(-40.0, 0.0, 1.0);
    (void)shortWin.push(-50.0, 0.5, 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(shortWin.push(std::nullopt, 0.6, 1.0), -50.0);
    QUANTAP_NATIVE_EXPECT_EQ(shortWin.push(std::nullopt, 1.05, 1.0), -50.0);

    SpectrumPumpExecute::RecordingFloorAverage floor{};
    QUANTAP_NATIVE_EXPECT(!std::isfinite(floor.push(std::nullopt, 1.0, 2.0)));
    for (int i = 0; i < 2500; ++i) {
        const double t = 10.0 + static_cast<double>(i) * 0.001;
        const double v = (i == 2400) ? -95.0 : -60.0;
        const double trough = floor.push(v, t, 3.0);
        QUANTAP_NATIVE_EXPECT(std::isfinite(trough));
    }
    QUANTAP_NATIVE_EXPECT(floor.ring.size() >= 4096);
    QUANTAP_NATIVE_EXPECT_EQ(floor.push(std::nullopt, 12.6, 3.0), -95.0);
    // Advance past the 1.0 s window so old samples evict via head wraparound.
    QUANTAP_NATIVE_EXPECT_EQ(floor.push(-72.0, 20.0, 1.0), -72.0);
    floor.reset();
    QUANTAP_NATIVE_EXPECT_EQ(floor.count, 0u);
    QUANTAP_NATIVE_EXPECT(!std::isfinite(floor.push(std::nullopt, 21.0, 1.0)));

    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    SpectrumPumpGatherState* g = SpectrumPumpExecute::gatherAt(ctx);
    QUANTAP_NATIVE_EXPECT(g != nullptr);
    const float* baseBefore = g->scratch[0].data();
    g->scratch[0][0] = 1.0f;
    g->lastTapSeq = 42;
    quantap_spectrum_pump_context_utility_reset(ctx);
    QUANTAP_NATIVE_EXPECT(g->scratch[0].data() == baseBefore);
    QUANTAP_NATIVE_EXPECT_EQ(g->scratch[0][0], 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(g->lastTapSeq, 0u);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testComparePipePassbandStridesAndFallbacks() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QUANTAP_NATIVE_EXPECT(ctx != nullptr);
    if (ctx == nullptr) {
        return;
    }
    SpectrumPumpGatherState* gather = SpectrumPumpExecute::gatherAt(ctx);
    SpectrumPumpExecuteState* exec = SpectrumPumpExecute::executeAt(ctx);
    QUANTAP_NATIVE_EXPECT(gather != nullptr && exec != nullptr);
    if (gather == nullptr || exec == nullptr) {
        quantap_spectrum_pump_context_destroy(ctx);
        return;
    }
    const int frames = 1024;
    float* pcm = gather->scratch[0].data();
    for (int i = 0; i < frames * 2; ++i) {
        pcm[i] = 0.2f * std::sin(0.05f * static_cast<float>(i));
    }

    for (int stride : {1, 2, 4, 8}) {
        quantap_spectrum_pump_context_utility_reset(ctx);
        QuantapSpectrumGatherHop hop{};
        hop.job = quantapSpectrumGatherJobCompare;
        hop.scratchID = 0;
        hop.frames = frames;
        hop.sampleRate = kPCMRate48000 * static_cast<double>(stride);
        hop.work = quantapSpectrumGatherPushFFTOnly;
        hop.fftSize = 512;
        hop.passbandStride = stride;
        hop.passbandRate = kPCMRate48000;
        hop.passbandFFT = 256;
        (void)SpectrumPumpExecute::executeGatherHop(ctx, &hop, 10.0);
        auto* pipe = SpectrumPumpExecute::trioAt(ctx, SpectrumPumpExecute::kTrioDSPBPipe);
        auto* band = SpectrumPumpExecute::trioAt(ctx, SpectrumPumpExecute::kTrioDSPB);
        QUANTAP_NATIVE_EXPECT(pipe != nullptr && band != nullptr);
    }

    // Fallback when passbandRate == 0 or passbandFFT == 0 clears pipe->hasFFT.
    QuantapSpectrumGatherHop fallbackHop{};
    fallbackHop.job = quantapSpectrumGatherJobCompare;
    fallbackHop.scratchID = 0;
    fallbackHop.frames = frames;
    fallbackHop.sampleRate = kPCMRate96000;
    fallbackHop.work = quantapSpectrumGatherPushFFTOnly;
    fallbackHop.fftSize = 512;
    fallbackHop.passbandStride = 2;
    fallbackHop.passbandRate = 0.0;
    fallbackHop.passbandFFT = 0;
    (void)SpectrumPumpExecute::executeGatherHop(ctx, &fallbackHop, 11.0);
    auto* pipe = SpectrumPumpExecute::trioAt(ctx, SpectrumPumpExecute::kTrioDSPBPipe);
    if (pipe != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(pipe->hasFFT, 0);
    }
    quantap_spectrum_pump_context_destroy(ctx);
}

void testAverageInfiniteNotWipedByUnrelatedModeChange() {
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    QUANTAP_NATIVE_EXPECT(ctx != nullptr);
    if (ctx == nullptr) return;

    QuantapSpectrumPumpPushMode mode{};
    mode.fftSize = 512;
    mode.window = 0;
    mode.average = 0;
    mode.averageInfinite = 1;
    mode.averageAlpha = 0.2;
    mode.floorDb = -120.0;
    quantap_spectrum_pump_context_set_push_mode(ctx, &mode, &mode);

    auto* tap = SpectrumPumpExecute::trioAt(ctx, SpectrumPumpExecute::kTrioTap);
    QUANTAP_NATIVE_EXPECT(tap != nullptr && tap->trio.hop != nullptr);
    if (tap != nullptr && tap->trio.hop != nullptr) {
        quantap_spectrum_hop_state_rebuild(tap->trio.hop, 512, -120.0f);
        double* mag = quantap_spectrum_hop_state_mag(tap->trio.hop, 0);
        QUANTAP_NATIVE_EXPECT(mag != nullptr);
        if (mag != nullptr) {
            mag[1] = 0.75;
            quantap_spectrum_hop_state_blend_average(tap->trio.hop, 0, 1, 0.2);
            mode.smooth = 0.5;
            quantap_spectrum_pump_context_set_push_mode(ctx, &mode, &mode);
            mag[1] = 0.0;
            quantap_spectrum_hop_state_blend_average(tap->trio.hop, 0, 1, 0.2);
            QUANTAP_NATIVE_EXPECT(mag[1] > 0.1);

            mode.averageInfinite = 0;
            quantap_spectrum_pump_context_set_push_mode(ctx, &mode, &mode);
            mag[1] = 0.0;
            quantap_spectrum_hop_state_blend_average(tap->trio.hop, 0, 0, 0.2);
            QUANTAP_NATIVE_EXPECT_DBL(mag[1], 0.0);
        }
    }
    quantap_spectrum_pump_context_destroy(ctx);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SpectrumPumpPublishBridgePolicyTests) {
    testCombDetectRegularSpacing();
    testCombDetectRejectsIrregular();
    testProductionPublishSilentStore();
    testProductionPublishReusesScratchWithStableOutput();
    testSnapshotLaneUsesPaintWithoutHasFFTFlag();
    testConcurrentPublishAndCopyCoherent();
    testClearThenPublishStillCoherent();
    testTickSourceToSinkNullGuardsAndSingleHopPublish();
    testRecordingFloorRingWraparoundAndGatherResetPreservesCapacity();
    testComparePipePassbandStridesAndFallbacks();
    testAverageInfiniteNotWipedByUnrelatedModeChange();
}
