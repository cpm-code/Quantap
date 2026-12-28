#include "AudioTimingBridge.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "DSPToneEQ.h"
#include "GridHuntListen.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPump.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TruePeakLimiterInternal.hpp"
#include "UPnPBridge.h"

#include <CoreAudio/CoreAudioTypes.h>
#include <atomic>
#include <climits>
#include <cstdint>
#include <thread>

namespace {

void testBoundaryMathAndNullGuards() {
    // Shift clamping in softwareVolumeWord
    (void)softwareVolumeWord(1024, 1.0, 24, -5, 0.0);
    (void)softwareVolumeWord(1024, 1.0, 24, 64, 0.0);

    // Signed overflow guard in gainAt
    const double g = gainAt(0.0, 1.0, 16, INT32_MAX);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(g, 1.0, 1e-12);

    // Safe uint64 math in quantap_dac_render_bound_frames
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 0x10000u;
    abl.mBuffers[0].mDataByteSize = 0xFFFFFFFFu;
    const int bound = quantap_dac_render_bound_frames(512, &abl, 0x10000);
    QUANTAP_NATIVE_EXPECT_EQ(bound, 0);

    // Bounded shift in stagesFor
    QUANTAP_NATIVE_EXPECT_EQ(stagesFor(INT32_MAX), 30);

    // Huge blockFrames / taps rejected safely without signed overflow
    const double ir[2] = {1.0, 0.0};
    QUANTAP_NATIVE_EXPECT(quantap_dsp_tone_graphic_fft_create(ir, 2, 1 << 29) == nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_tone_graphic_fft_create(ir, 1 << 29, 3) == nullptr);

    // Negative cursor normalized non-negatively in quantap_synthetic_fill_packed
    const int32_t cycleL[4] = {1, 2, 3, 4};
    const int32_t cycleR[4] = {5, 6, 7, 8};
    uint8_t out[64] = {};
    int cursor = -7;
    quantap_synthetic_fill_packed(cycleL, 4, cycleR, 4, 1, 16, 4, &cursor, out);
    QUANTAP_NATIVE_EXPECT(cursor >= 0 && cursor < 4);

    // Null output pointers in quantap_tap_lsb_zero_stats
    const float residual[4] = {0.f, 0.f, 0.f, 0.f};
    const int32_t fixed[4] = {0, 0, 0, 0};
    intptr_t bins[256] = {};
    quantap_tap_lsb_zero_stats(fixed, residual, 4, 0.5f, bins, nullptr, nullptr, nullptr);

    // Null output pointers in quantap_wav_consume_header & quantap_http_pump_decide
    const uint8_t wav[12] = {'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E'};
    (void)quantap_wav_consume_header(wav, 12, nullptr, nullptr, nullptr, nullptr, nullptr);
    quantap_http_pump_decide(nullptr, 1.0, 4, 48000, 0, 0.5, 0.5, 0.5);

    // Overflow clamp in quantap_http_pump_scratch_arm_bytes
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_arm_bytes(INT32_MAX), INT32_MAX);

    // Negative outCap in UPnP XML escape/unescape
    char xmlOut[16] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_escape("a<b", 3, xmlOut, -1), 7);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_unescape("a&lt;b", 6, xmlOut, -1), 7);
}

void testConcurrentAVTransportSync() {
    QuantapAVTransport* av = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(av != nullptr);
    if (av == nullptr) return;
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; i < 4000; ++i) {
            if ((i & 1) == 0) {
                quantap_av_transport_note(av, "http://127.0.0.1:1/ctl", "http://127.0.0.1:2/s", 44100.0, 16, 2, 1);
            } else {
                quantap_av_transport_note(av, "http://127.0.0.1:1/ctl", "http://127.0.0.1:2/s", 96000.0, 24, 2, 0);
            }
        }
        stop.store(true, std::memory_order_release);
    });
    while (!stop.load(std::memory_order_acquire)) {
        double rate = 0;
        int bits = 0;
        int ch = 0;
        int wav = 0;
        if (quantap_av_transport_media_shape(av, &rate, &bits, &ch, &wav) != 0) {
            QUANTAP_NATIVE_EXPECT((rate == 44100.0 && bits == 16 && wav == 1) ||
                                  (rate == 96000.0 && bits == 24 && wav == 0));
        }
    }
    writer.join();
    quantap_av_transport_destroy(av);
}

void testConcurrentLiveGraphAndAudioLockSnapshots() {
    QuantapToneEQ* tone = quantap_tone_eq_create(48000.0, 0);
    QUANTAP_NATIVE_EXPECT(tone != nullptr);
    QuantapLivePipelineKernelSnap snap{};
    snap.filterLength = 127;
    snap.multiplier = 2;
    snap.blockFrames = 256;
    QuantapDSPLiveGraph* graph = nullptr;
    const int opened = quantap_dsp_live_open(&snap, tone, 48000.0, 0, 1, -0.1, 42u, &graph);
    QUANTAP_NATIVE_EXPECT(opened != 0 && graph != nullptr);
    if (graph != nullptr) {
        std::atomic<bool> stop{false};
        std::thread writer([&] {
            for (int i = 0; i < 3000; ++i) {
                quantap_dsp_live_graph_set_bits(graph, (i & 1) == 0 ? 24 : 32);
                quantap_dsp_live_graph_set_solo(graph, i & 1);
                quantap_dsp_live_graph_set_dither(graph, i & 1);
                quantap_dsp_live_graph_note_sample_rate(graph, (i & 1) == 0 ? 48000.0 : 96000.0);
                quantap_dsp_live_graph_set_ceiling(graph, (i & 1) == 0 ? -0.1 : -0.3);
            }
            stop.store(true, std::memory_order_release);
        });
        while (!stop.load(std::memory_order_acquire)) {
            QuantapDSPLiveGraphInfo info{};
            quantap_dsp_live_graph_read(graph, &info);
            QUANTAP_NATIVE_EXPECT(info.outputBits == 24 || info.outputBits == 32);
        }
        writer.join();
        quantap_dsp_live_graph_destroy(graph);
    }
    quantap_tone_eq_destroy(tone);

    // Coherent Seqlock snapshot for gAudioLock (no torn hz/bits/channels tuples).
    std::atomic<bool> stopLock{false};
    std::thread lockWriter([&] {
        for (int i = 0; i < 5000; ++i) {
            if ((i & 1) == 0) {
                quantap_audio_publish_direct_lock(44100.0, 16, 2, 1);
            } else {
                quantap_audio_publish_direct_lock(96000.0, 24, 4, 1);
            }
        }
        quantap_audio_publish_direct_lock(0.0, 0, 0, 0);
        stopLock.store(true, std::memory_order_release);
    });
    while (!stopLock.load(std::memory_order_acquire)) {
        double hz = 0;
        int bits = 0;
        int ch = 0;
        quantap_audio_locked_seed(&hz, &bits, &ch);
        QUANTAP_NATIVE_EXPECT(
            (hz == 0.0 && bits == 0 && ch == 0) ||
            (hz == 44100.0 && bits == 16 && ch == 2) ||
            (hz == 96000.0 && bits == 24 && ch == 4));
    }
    lockWriter.join();
    quantap_audio_publish_direct_lock(0.0, 0, 0, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(BoundaryMathAndSnapshotSyncTests) {
    testBoundaryMathAndNullGuards();
    testConcurrentAVTransportSync();
    testConcurrentLiveGraphAndAudioLockSnapshots();
}
