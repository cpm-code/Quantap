#include "NativeTestAssert.hpp"
#include "RendererCapabilitiesBridge.h"
#include "TapDepthBridge.h"

#include <cmath>
#include <cstring>

namespace {

void testUSBWord() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(32, 4), quantapHopWidthInt32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(24, 4), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(16, 4), quantapHopWidthInt16in32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(24, 3), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(16, 2), quantapHopWidthInt16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_usb_word(8, 1), -1);
}

void testMaxBitDepthAndGrid() {
    const double rates[] = {kPCMRate44100, kPCMRate96000};
    const int depths[] = {16, 24};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_max_bit_depth(kPCMRate44100, nullptr, nullptr, 0, depths, 2), 24);

    const double modeRates[] = {kPCMRate44100, kPCMRate88200, kPCMRate176400};
    const int modeDepths[] = {16, 24, 16};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_max_bit_depth(88200.0, modeRates, modeDepths, 3, depths, 2), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_max_bit_depth(176400.0, modeRates, modeDepths, 3, depths, 2), 16);

    QuantapStreamMode out[16];
    const int n = quantap_renderer_advertised_grid(
        0, 2, rates, 2, depths, 2, nullptr, nullptr, 0, out, 16);
    QUANTAP_NATIVE_EXPECT_EQ(n, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_renderer_advertised_grid(1, 2, rates, 2, depths, 2, nullptr, nullptr, 0, out, 16), 0);
}

void testCapAndAccepts() {
    const double rates[] = {kPCMRate44100, kPCMRate48000, kPCMRate96000};
    const int depths[] = {16, 24};
    double outRate = 0;
    int outDepth = 0;
    int outCh = 0;
    quantap_renderer_cap(96000.0, 24, 2, 0, 2, rates, 3, depths, 2, nullptr, nullptr, 0, &outRate, &outDepth, &outCh);
    QUANTAP_NATIVE_EXPECT_NEAR(outRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(outDepth, 24);
    QUANTAP_NATIVE_EXPECT_EQ(outCh, 2);

    quantap_renderer_cap(192000.0, 24, 2, 0, 2, rates, 3, depths, 2, nullptr, nullptr, 0, &outRate, &outDepth, &outCh);
    QUANTAP_NATIVE_EXPECT_NEAR(outRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(outDepth, 24);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_accepts(
            kPCMRate44100, 24, 2, 0, 0, 0, 0, rates, 3, depths, 2, nullptr, nullptr, 0),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_accepts(
            kPCMRate44100, 32, 2, 0, 0, 0, 0, rates, 3, depths, 2, nullptr, nullptr, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_accepts(
            kPCMRate44100, 24, 2, 0, 1, 0, 0, rates, 3, depths, 2, nullptr, nullptr, 0),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_accepts(
            kPCMRate44100, 24, 2, 0, 0, 0, 1, rates, 3, depths, 2, nullptr, nullptr, 0),
        0);
}

void testIntersect() {
    const double aRates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000, kPCMRate352800,
                             384000.0};
    const int aDepths[] = {16, 24};
    const double bRates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    const int bDepths[] = {16, 24};
    double outRates[16];
    int outDepths[8];
    QuantapStreamMode outModes[64];
    int outCh = 0, outRC = 0, outDC = 0, outMC = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_intersect(
            0, 0, 0, 2, aRates, 8, aDepths, 2, nullptr, nullptr, 0, 0, 0, 0, 2, bRates, 6, bDepths,
            2, nullptr, nullptr, 0, &outCh, outRates, 16, &outRC, outDepths, 8, &outDC, outModes,
            64, &outMC),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(outRC, 6);
    QUANTAP_NATIVE_EXPECT(outMC >= 6);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_intersect(
            0, 1, 0, 2, aRates, 8, aDepths, 2, nullptr, nullptr, 0, 0, 0, 0, 2, bRates, 6, bDepths,
            2, nullptr, nullptr, 0, &outCh, outRates, 16, &outRC, outDepths, 8, &outDC, outModes,
            64, &outMC),
        0);
}

void testParseAndUSBGrid() {
    double rates[16];
    int depths[8];
    QuantapStreamMode modes[32];
    int rc = 0, dc = 0, mc = 0, ch = 0, open = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_parse_sink_protocol_info(
            "http-get:*:audio/L32;rate=44100;channels=2:*", rates, 16, &rc, depths, 8, &dc, modes,
            32, &mc, &ch, &open),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(dc, 1);
    QUANTAP_NATIVE_EXPECT_EQ(depths[0], 32);
    QUANTAP_NATIVE_EXPECT_EQ(open, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_renderer_parse_sink_protocol_info(
            "http-get:*:audio/wav:*", rates, 16, &rc, depths, 8, &dc, modes, 32, &mc, &ch, &open),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(open, 1);
    QUANTAP_NATIVE_EXPECT_EQ(mc, 0);
    QUANTAP_NATIVE_EXPECT(dc >= 2);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_renderer_usb_grid(192000.0, 24, rates, 16, &rc, depths, 8, &dc, modes, 32, &mc), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dc, 2);
    QUANTAP_NATIVE_EXPECT_EQ(depths[0], 16);
    QUANTAP_NATIVE_EXPECT_EQ(depths[1], 24);
    QUANTAP_NATIVE_EXPECT(rc >= 6);
    QUANTAP_NATIVE_EXPECT_EQ(mc, rc * dc);
}

void testPackedCheap() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_native_bits(24, 16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_native_bits(16, 24), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_native_bits(24, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_always24_rebuilds(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_always24_rebuilds(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_always32_allowed(24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_always32_allowed(32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_handoff_widened(16, 24, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_handoff_widened(16, 24, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_native_matches_pipe(kPCMRate44100, 16, 2, kPCMRate44100, 24, 2, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_native_matches_pipe(kPCMRate44100, 16, 2, kPCMRate44100, 24, 2, 0), 0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_packed_play_rate(kPCMRate44100, 4), kPCMRate176400);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_play_rate_matches_capture(kPCMRate176400, kPCMRate44100, kPCMRate44100, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_play_rate_matches_capture(kPCMRate176400, kPCMRate44100, kPCMRate48000, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_mix_hal_writes_local_dac(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_mix_hal_writes_local_dac(1, 1), 0);

    const double rates[] = {kPCMRate44100, kPCMRate48000};
    const int depths[] = {16, 24};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_dac_match(
            1, kPCMRate44100, 24, 2, kPCMRate44100, 0, 0, 0, 2, rates, 2, depths, 2, nullptr, nullptr, 0),
        quantapDACMatchMatch);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_dac_match(
            1, kPCMRate44100, 32, 2, kPCMRate44100, 0, 0, 0, 2, rates, 2, depths, 2, nullptr, nullptr, 0),
        quantapDACMatchSrc);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_dac_match(
            1, kPCMRate44100, 24, 2, kPCMRate44100, 0, 1, 0, 2, rates, 2, depths, 2, nullptr, nullptr, 0),
        quantapDACMatchMismatch);
}

void testFormatFacade() {
    // hopNativeBits Software copy
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadInt16, 0, 0, 16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadInt24, 0, 0, 16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadInt24, 1, 0, 16), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadInt16, 1, 1, 16), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadUnknown, 0, 0, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_hop_native_bits(quantapTapPayloadUnknown, 1, 0, 16), 16);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_width_native(16), quantapHopWidthInt16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_width_native(24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_width_native(32), quantapHopWidthInt32);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(16, 24), quantapHopWidthInt16in24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(24, 24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(16, 32), quantapHopWidthInt16in32);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(24, 32), quantapHopWidthInt24in32);
    // tapWidth(32) is 24 (TAP grid); 32×32 handoff → 24-in-int32 Software copy.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(32, 32), quantapHopWidthInt24in32);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(32, 24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_packed_container(24, 16), quantapHopWidthInt16);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_tap_identified(1, 16), quantapHopWidthUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_tap_identified(0, 16), quantapHopWidthInt16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_width_tap_identified(0, 24), quantapHopWidthInt24);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_packed(16), quantapHopWidthInt16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_packed(24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_auhal(16, 32), quantapHopWidthInt16in32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_auhal(24, 32), quantapHopWidthInt24in32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_auhal(32, 32), quantapHopWidthInt32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_auhal(24, 24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_auhal(16, 16), quantapHopWidthInt16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_device_hop(32), quantapHopWidthInt32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_device_hop(24), quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_matrix_device_hop(16), quantapHopWidthInt16);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_pack_widened_music_bits(16, quantapTapPayloadInt24, 1, 0, 1), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_pack_widened_music_bits(16, quantapTapPayloadInt16, 1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_pack_widened_music_bits(16, quantapTapPayloadInt24, 0, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_pack_widened_music_bits(24, quantapTapPayloadInt24, 1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_pack_widened_music_bits(16, quantapTapPayloadInt24, 1, 0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_needs_packed_pipe_rebuild(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_needs_packed_pipe_rebuild(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_needs_packed_pipe_rebuild(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_needs_packed_pipe_rebuild(0, 0, 1), 1);
}

void testSinkProtocolInfo() {
    const double rates[] = {kPCMRate44100, kPCMRate48000};
    const int depths[] = {16, 24};
    char buf[1024];
    const int n = quantap_renderer_sink_protocol_info(
        2, nullptr, nullptr, 0, rates, 2, depths, 2, buf, 1024);
    QUANTAP_NATIVE_EXPECT(n > 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "http-get:*:audio/wav:*") == buf);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "audio/L16;rate=44100;channels=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "audio/L24;rate=48000;channels=2") != nullptr);
}

} // namespace

void testEndpointLimitsTapRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_endpoint_limits_tap_rate(1, 0, 192000.0, 96000.0, 44100.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_endpoint_limits_tap_rate(0, 1, 192000.0, 96000.0, 44100.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_endpoint_limits_tap_rate(0, 0, 8000.0, 8000.0, 44100.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_endpoint_limits_tap_rate(0, 0, 192000.0, 96000.0, 44100.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_endpoint_limits_tap_rate(0, 0, 96000.0, 96000.0, 44100.0), 0);
}

QUANTAP_NATIVE_TEST_VOID(RendererCapabilitiesBridgePolicyTests) {
    testUSBWord();
    testMaxBitDepthAndGrid();
    testCapAndAccepts();
    testEndpointLimitsTapRate();
    testIntersect();
    testParseAndUSBGrid();
    testPackedCheap();
    testFormatFacade();
    testSinkProtocolInfo();
}
