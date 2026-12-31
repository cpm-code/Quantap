#include "AudioDeadlinePolicy.h"
#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPump.h"
#include "HTTPIdleRearm.h"
#include "HuntPackFormat.h"
#include "OutputPolicyBridge.h"
#include "PCMRingBridge.h"

#include <cmath>
#include <vector>
#include <cstdint>

namespace {

QuantapGridHunt* openEgressFixture() {
    static QuantapGridHunt* hunt = nullptr;
    if (hunt == nullptr) {
        hunt = quantap_grid_hunt_create();
    }
    if (hunt == nullptr) {
        return nullptr;
    }
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);
    return hunt;
}

void resetHuntEgressOpen() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    QuantapGridHunt* hunt = openEgressFixture();
    if (hunt == nullptr) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
}

void testPumpScratch() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_cap(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_cap(4, -3), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_cap(4, 9), 9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_send_bytes(9, -1), 9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_send_bytes(9, 4), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_send_bytes(9, 9), 9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_scratch_send_bytes(2, 0), 0);
}

void testPumpIdleDelay() {
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pump_poll_delay_seconds() - 0.008) < 1e-12);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pump_idle_delay_seconds(0.0) - 0.008) < 1e-12);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pump_idle_delay_seconds(0.5) - 0.08) < 1e-12);
}

void testPumpDecidePaceAndRead() {
    resetHuntEgressOpen();
    QuantapHTTPPumpDecision d = {};
    const int bpf = 6;
    const int fps = kPCMIntRate48000;
    const double bps = static_cast<double>(bpf * fps);
    const double preroll = quantap_http_pace_loopback_lead_seconds();
    const int64_t spent = quantap_http_pace_allowed_bytes(0.0, bps, 0, preroll);

    quantap_http_pump_decide(&d, 0.0, bpf, fps, spent, preroll, 1.0, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.phase, quantapHTTPPumpPhaseWait);

    quantap_http_pump_decide(&d, 1.0, bpf, fps, 0, preroll, 1.0, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.phase, quantapHTTPPumpPhaseRead);
    QUANTAP_NATIVE_EXPECT(d.wantBytes > 0);
    QUANTAP_NATIVE_EXPECT(d.wantBytes <= bpf * 1024);
}

void testPumpDecideHuntGate() {
    QuantapGridHunt* hunt = openEgressFixture();
    if (hunt == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_grid_hunt_silence_egress(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    QuantapHTTPPumpDecision d = {};
    quantap_http_pump_decide(&d, 1.0, 6, kPCMRate48000, 0, 2.0, 1.0, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.phase, quantapHTTPPumpPhaseDropWait);
    quantap_grid_hunt_open_egress(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
}

void testPumpDecideLoopbackLiveCushion() {
    resetHuntEgressOpen();
    QuantapHTTPPumpDecision d = {};
    const double preroll = quantap_http_pace_loopback_lead_seconds();
    const double live = quantap_http_pump_min_live_seconds() + 0.2;
    quantap_http_pump_decide(&d, 1.0, 6, kPCMRate48000, 0, preroll, 0.01, live);
    QUANTAP_NATIVE_EXPECT_EQ(d.phase, quantapHTTPPumpPhaseWait);
}

void testPumpDecideLANChunk() {
    resetHuntEgressOpen();
    QuantapHTTPPumpDecision d = {};
    quantap_http_pump_decide(&d, 1.0, 6, kPCMRate48000, 0, 2.0, 1.0, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.phase, quantapHTTPPumpPhaseRead);
    QUANTAP_NATIVE_EXPECT_EQ(d.wantBytes, 6 * 4096);
}

void testLoopbackLeadSlack() {
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pump_loopback_lead_slack_seconds() - 0.05) < 1e-12);
}

void testIdleRearmAdvance() {
    double due = 0;
    int fire = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_advance(0, 10, &due, &fire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(due, 0);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_advance(1, 10, &due, &fire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 0);
    QUANTAP_NATIVE_EXPECT(std::fabs(due - 10.35) < 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_advance(1, 10.2, &due, &fire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_advance(1, 10.35, &due, &fire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(due - 12.85) < 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_advance(0, 13, &due, &fire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(due, 0);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 0);
}

void testStreamNeedsRearm() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(0, 0.0, 0.0, 0.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(1, 0.5, 1.0, 1.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(1, 1.0, 0.5, 1.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(1, 1.0, 0.6, 0.4, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(1, 1.0, 0.6, 0.5, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pump_stream_needs_rearm(1, 1.0, 0.6, 0.4, 1), 1);
}

struct CarrySink {
    std::vector<uint8_t> out;
};

void carryWrite(void* ctx, const void* bytes, int length) {
    auto* sink = static_cast<CarrySink*>(ctx);
    const auto* p = static_cast<const uint8_t*>(bytes);
    sink->out.insert(sink->out.end(), p, p + length);
}

void testPCMFrameCarryAlignedAnd24() {
    CarrySink sink;
    std::vector<uint8_t> carry(8, 0);
    int carryLen = 0;
    std::vector<uint8_t> chunk(65536, 0x5A);

    int w = quantap_http_pcm_frame_carry_write(
        chunk.data(), 65536, 4, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 65536);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(sink.out.size()), 65536);

    sink.out.clear();
    carryLen = 0;
    w = quantap_http_pcm_frame_carry_write(
        chunk.data(), 65536, 6, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 65532);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 4);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(sink.out.size()), 65532);

    w = quantap_http_pcm_frame_carry_write(
        chunk.data(), 65536, 6, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 65538); // 6 + 65532
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 2);
}

void testPCMFrameCarryEdges() {
    CarrySink sink;
    std::vector<uint8_t> carry = {1, 2, 0, 0, 0, 0, 0, 0};
    int carryLen = 2;
    int w = quantap_http_pcm_frame_carry_write(
        nullptr, 0, 6, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 0);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 2);

    const uint8_t one[] = {3};
    w = quantap_http_pcm_frame_carry_write(
        one, 1, 6, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 0);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 3);

    const uint8_t four[] = {4, 5, 6, 7};
    w = quantap_http_pcm_frame_carry_write(
        four, 4, 6, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 6);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 1);
    QUANTAP_NATIVE_EXPECT(sink.out == (std::vector<uint8_t>{1, 2, 3, 4, 5, 6}));

    // bpf <= 0 clamps to 1
    sink.out.clear();
    carryLen = 0;
    const uint8_t three[] = {9, 8, 7};
    w = quantap_http_pcm_frame_carry_write(
        three, 3, 0, carry.data(), &carryLen, 8, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 3);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 0);
    QUANTAP_NATIVE_EXPECT(sink.out == (std::vector<uint8_t>{9, 8, 7}));

    // stale whole frames flush first
    sink.out.clear();
    carry = {1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 0, 0};
    carryLen = 9;
    const uint8_t rest[] = {10, 11, 12, 13};
    w = quantap_http_pcm_frame_carry_write(
        rest, 4, 4, carry.data(), &carryLen, 12, carryWrite, &sink);
    QUANTAP_NATIVE_EXPECT_EQ(w, 12);
    QUANTAP_NATIVE_EXPECT_EQ(carryLen, 1);
    QUANTAP_NATIVE_EXPECT(
        sink.out == (std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
}

void testIdleRearmFacts() {
    QuantapHuntPackFormatFactsLive saved{};
    const int had = quantap_hunt_pack_format_facts_copy(&saved);
    quantap_hunt_pack_format_facts_publish(nullptr);
    quantap_http_idle_rearm_reset_facts();
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_idle_rearm_pcm_cushion_seconds() - 0.08) < 1e-12);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_http_out_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_local_dac_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_needs_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_route_open(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 0);

    quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_http_out_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_local_dac_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 1);
    quantap_http_idle_rearm_note_output(quantapOutputModeLocalRenderer, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_http_out_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_local_dac_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 0);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_http_out_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 1);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 0);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_http_out_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_renderer_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_without_local_monitor_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 0);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_renderer_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_without_local_monitor_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_uses_local_dac_now(), 1);
    quantap_http_idle_rearm_note_output(quantapOutputModeLocalRenderer, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_renderer_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_remote_without_local_monitor_now(), 0);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    quantap_http_idle_rearm_note_music(1000.0, 16, 2, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 0);
    quantap_http_idle_rearm_note_music(kPCMRate44100, 16, 2, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 0);

    QuantapHuntPackFormatFactsLive facts{};
    facts.remote.isUnknown = 1;
    quantap_hunt_pack_format_facts_publish(&facts);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 0);
    facts.remote.isUnknown = 0;
    facts.remote.noSharedModes = 1;
    quantap_hunt_pack_format_facts_publish(&facts);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_route_open(), 0);
    quantap_http_idle_rearm_note_output(quantapOutputModeLocalRenderer, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_sink_idle_now(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_route_open(), 1);
    quantap_http_idle_rearm_note_bind(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_bind_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_route_open(), 0);
    quantap_http_idle_rearm_note_bind(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_route_open(), 1);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(1 << 20);
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && meter != nullptr);
    if (ring != nullptr && meter != nullptr) {
        QuantapPCMRingFormat fmt{};
        fmt.sampleRate = kPCMRate44100;
        fmt.bitDepth = 16;
        fmt.channels = 2;
        fmt.isFloat = 0;
        quantap_pcm_ring_set_format(ring, fmt);
        quantap_pcm_ring_storage_set_capacity(ring, 65536);
        std::vector<uint8_t> quiet(256, 0);
        quantap_pcm_ring_storage_write(ring, quiet.data(), static_cast<intptr_t>(quiet.size()));
        quantap_http_idle_rearm_bind_pack(ring, meter);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 0);
        const int bpf = 4;
        const int fps = quantap_stream_frames_per_second(kPCMRate44100);
        const int cushionBytes = static_cast<int>(quantap_http_idle_rearm_pcm_cushion_seconds() * bpf * fps) + bpf;
        std::vector<uint8_t> held(static_cast<size_t>(cushionBytes), 0);
        quantap_pcm_ring_storage_write(ring, held.data(), cushionBytes);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 1);
        quantap_pcm_ring_storage_wipe(ring);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 0);
        quantap_pcm_ring_meter_note_ingest(meter, 0.001f, 0.0f);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 1);
        quantap_pcm_ring_meter_reset(meter);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 0);
        quantap_http_idle_rearm_unbind_pack(ring);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_pcm_waiting_now(), 0);
    }
    quantap_pcm_ring_meter_destroy(meter);
    quantap_pcm_ring_storage_destroy(ring);

    if (had != 0) {
        quantap_hunt_pack_format_facts_publish(&saved);
    } else {
        quantap_hunt_pack_format_facts_publish(nullptr);
    }
    quantap_http_idle_rearm_reset_facts();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HTTPStreamPumpPolicyTests) {
    resetHuntEgressOpen();
    testPumpScratch();
    testPumpIdleDelay();
    testLoopbackLeadSlack();
    testIdleRearmAdvance();
    testIdleRearmFacts();
    testStreamNeedsRearm();
    testPCMFrameCarryAlignedAnd24();
    testPCMFrameCarryEdges();
    testPumpDecidePaceAndRead();
    testPumpDecideLoopbackLiveCushion();
    testPumpDecideLANChunk();
    testPumpDecideHuntGate();
}
