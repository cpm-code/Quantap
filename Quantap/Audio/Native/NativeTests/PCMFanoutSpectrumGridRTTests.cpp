#include "GridHuntListen.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "SpectrumFFTRing.h"

#include <cstdint>

namespace {

void testPCMFanoutRTEntrypoints() {
    LockFreePCMRingBuffer src(4096);
    LockFreePCMRingBuffer dst(4096);
    QuantapFanout* fan = quantap_fanout_create(&src, &dst);
    QUANTAP_NATIVE_EXPECT(fan != nullptr);
    if (fan == nullptr) return;

    int32_t inWords[16] = {1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6, 7, -7, 8, -8};
    int32_t outWords[16] = {};
    int dropped = 0;
    float pL = 0.0f;
    float pR = 0.0f;

    quantap_fanout_set_lead_frames(fan, 64);
    quantap_fanout_set_format(fan, 8, 256, 0.002);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fanout_is_running(fan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pcm_ring_write(&src, inWords, static_cast<int>(sizeof(inWords)), 8, 2, 32, 0, &dropped, &pL, &pR),
        static_cast<int>(sizeof(inWords)));
    QUANTAP_NATIVE_EXPECT_EQ(dropped, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pcm_ring_read(&src, outWords, static_cast<int>(sizeof(outWords)), 8, 2, 32, 0, &pL, &pR),
        static_cast<int>(sizeof(outWords)));
    quantap_fanout_destroy(fan);
}

void testSpectrumRingRTEntrypoints() {
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(256, 128);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    if (ring == nullptr) return;

    QUANTAP_NATIVE_EXPECT(quantap_spectrum_ring_armed_word(ring) != nullptr);
    quantap_spectrum_ring_set_armed(ring, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_is_armed(ring), 1);

    float interleaved[32] = {};
    double left[16] = {};
    double right[16] = {};
    float copyOut[32] = {};
    float decOut[16] = {};
    for (int i = 0; i < 16; ++i) {
        interleaved[i * 2] = 0.25f;
        interleaved[i * 2 + 1] = -0.25f;
        left[i] = 0.25;
        right[i] = -0.25;
    }

    quantap_spectrum_ring_write_interleaved(ring, interleaved, 16, 48000.0, 1, 16);
    quantap_spectrum_ring_write_planar_double(ring, left, right, 16, 48000.0, 1, 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_published_count(ring), uint64_t{32});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_published_source_cursor(ring), uint64_t{32});
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_spectrum_ring_published_sample_rate(ring), 48000.0);

    double outRate = 0.0;
    uint64_t outSeq = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_copy_latest(ring, copyOut, 16, &outRate, &outSeq), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_ring_copy_ending(ring, outSeq, copyOut, 16, 1, 0, &outRate, &outSeq), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_source_cursor(ring, 32), uint64_t{32});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_block_average_decimate(copyOut, 16, 2, decOut, 8), 8);

    quantap_spectrum_ring_clear(ring);
    quantap_spectrum_ring_set_armed(ring, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_is_armed(ring), 0);
    quantap_spectrum_ring_destroy(ring);
}

void testGridHuntListenRTCallbacks() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    if (hunt == nullptr) return;

    const double prevHz = quantap_audio_locked_hz();
    const int prevBits = quantap_audio_locked_bits();
    const int prevCh = quantap_audio_locked_channels();
    const int prevGated = quantap_audio_hunt_egress_gated();

    quantap_audio_publish_direct_lock(48000.0, 24, 2, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_audio_locked_hz(), 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    double hz = 0.0;
    int bits = 0;
    int ch = 0;
    quantap_audio_locked_seed(&hz, &bits, &ch);
    QUANTAP_NATIVE_EXPECT_NEAR(hz, 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(ch, 2);

    double fmtHz = 0.0;
    int fmtBits = 0;
    quantap_audio_locked_format(&fmtHz, &fmtBits);
    QUANTAP_NATIVE_EXPECT_NEAR(fmtHz, 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(fmtBits, 24);

    quantap_grid_hunt_set_session_phase(hunt, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_session_phase(hunt), 2);
    quantap_grid_hunt_set_session_phase(hunt, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_session_phase(hunt), 0);

    const uint64_t cadenceWord = 0;
    (void)quantap_grid_hunt_on_tap(hunt, nullptr, 128, 24, 48000.0, &cadenceWord);
    QuantapGridHuntSensors sensors{};
    sensors.measuredHz = 48000.0;
    sensors.nowNs = 1000000;
    (void)quantap_grid_hunt_on_window(hunt, sensors);

    quantap_audio_publish_direct_lock(prevHz, prevBits, prevCh, prevGated == 0 ? 1 : 0);
    quantap_grid_hunt_destroy(hunt);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PCMFanoutSpectrumGridRTTests) {
    testPCMFanoutRTEntrypoints();
    testSpectrumRingRTEntrypoints();
    testGridHuntListenRTCallbacks();
}
