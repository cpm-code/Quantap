#include "CaptureChromePresentationBridge.h"
#include "DSPExplainerPresentationInternal.hpp"
#include "FileDecodeEncodeBridge.h"
#include "HTTPServeBridge.h"
#include "HTTPServeBridgePolicyTestsSupport.hpp"
#include "LiveMeterPresentationBridge.h"
#include "NativeTestAssert.hpp"
#include "SSDPWireBridgeInternal.hpp"
#include "SpectrumParameterPresentationBridge.h"
#include "UPnPControlBridge.h"
#include "UPnPDMRRendererInternal.hpp"
#include "USBPhysicalFormatBridge.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <dispatch/dispatch.h>
#include <string>
#include <vector>

namespace {

using namespace HTTPServeBridgePolicyTestsSupport;

void drainQueueNoop(void*) {}

void testHTTPServeBridgeCrossQueueCallbacksAndDestroy() {
    dispatch_queue_t serverQ = dispatch_queue_create("com.quantap.test.httpserve.server", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t connQ = dispatch_queue_create("com.quantap.test.httpserve.conn", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* srv = quantap_pcmhttp_server_create(serverQ);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);

    LoopbackPair pair = openLoopbackPair(connQ);
    quantap_pcmhttp_server_send_stream_head(srv, pair.accepted);
    quantap_pcmhttp_server_serve_stream(srv, pair.accepted);
    quantap_pcmhttp_server_drop_live(srv);
    quantap_pcmhttp_server_destroy(srv);
    dispatch_sync_f(connQ, nullptr, drainQueueNoop);
    dispatch_sync_f(serverQ, nullptr, drainQueueNoop);
    closeLoopbackPair(pair);
    dispatch_release(connQ);
    dispatch_release(serverQ);
}

void testNetworkParsersRejectInvalidMXContentLengthAndQueryURL() {
    const char badMXNeg[] =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: -5\r\n"
        "ST: ssdp:all\r\n\r\n";
    int mx = 0;
    char st[128]{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::ssdp::parseMSearch(reinterpret_cast<const uint8_t*>(badMXNeg), static_cast<int>(sizeof(badMXNeg) - 1), &mx, st, sizeof(st)),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(mx, quantap_ssdp_clamp_mx(0, 0));

    const char hugeMX[] =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 999999999999999999\r\n"
        "ST: ssdp:all\r\n\r\n";
    mx = 0;
    const int parsed = quantap::ssdp::parseMSearch(
        reinterpret_cast<const uint8_t*>(hugeMX), static_cast<int>(sizeof(hugeMX) - 1), &mx, st, sizeof(st));
    QUANTAP_NATIVE_EXPECT(parsed == 0 || mx >= 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::headerContentLength("HTTP/1.1 200 OK\r\nContent-Length: 16\r\nContent-Length: 32\r\n"), -2);

    char resolved[256]{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_device_resolve_url("control", "http://192.168.1.5:8080?x=1", resolved, sizeof(resolved)),
        1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(resolved, "http://192.168.1.5:8080/control") == 0);
}

void testFileDecodeEncodeBoundsAndDataBeforeFmtWAV() {
    AudioConverterRef conv = nullptr;
    int32_t packed = 0;
    QUANTAP_NATIVE_EXPECT(quantap_audio_converter_new_integer_to_float(INFINITY, 2, 16, &conv, &packed) != noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_wav_parse(nullptr, 0, nullptr), quantapBitExactWAVNotWAV);

    // Valid PCM WAV with `data` chunk placed before `fmt ` chunk.
    const uint8_t wav[] = {
        'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'A', 'V', 'E',
        'd', 'a', 't', 'a', 4, 0, 0, 0, 0, 0, 0, 0,
        'f', 'm', 't', ' ', 16, 0, 0, 0,
        1, 0, 2, 0, 0x80, 0xBB, 0, 0, 0x00, 0xEE, 0x02, 0, 4, 0, 16, 0};
    QuantapBitExactWAVFmt fmt{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_wav_parse(wav, static_cast<int>(sizeof(wav)), &fmt), quantapBitExactWAVOk);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.channels, 2);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.sampleRate, 48000);

    quantap_bitexact_pattern_decide(24, 48000.0, 0.0, NAN, nullptr);
    QuantapBitExactPatternDecide dec{};
    quantap_bitexact_pattern_decide(24, 48000.0, 0.0, INFINITY, &dec);
    QUANTAP_NATIVE_EXPECT(std::isfinite(dec.seconds) && dec.seconds > 0.0 && dec.frames > 0);
}

void testBridgeNullNegativeCapAndNonFiniteGuards() {
    char canary[16];
    std::memset(canary, 0x5A, sizeof(canary));

    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_tap_trace_line_failed(0, "boom", nullptr, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_tap_trace_line_failed(0, "boom", canary, -4), 0);
    for (unsigned char b : canary) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(b), 0x5A);
    }

    double levels[64]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_metering_grid_levels(-1e308, 1e308, 1.0, levels, 64), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_metering_grid_levels(NAN, 0.0, 12.0, levels, 64), 0);

    char secBuf[32]{};
    dspExplainerFormatSeconds(secBuf, sizeof(secBuf), NAN);
    QUANTAP_NATIVE_EXPECT(std::strcmp(secBuf, "0 ms") == 0);

    QuantapLiveMeterChannel ch{};
    quantap_live_meter_ballistics_step(&ch, 0.5f, 1.0 / 60.0, 1.0);
    quantap_live_meter_ballistics_step(&ch, NAN, NAN, NAN);
    QUANTAP_NATIVE_EXPECT(std::isfinite(ch.level) && std::isfinite(ch.hold));

    double rates[4]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_rates_in_range(44000.0, 200000.0, nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT(quantap_usb_rates_in_range(44000.0, 200000.0, rates, 2) <= 2);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(NetworkParserAndBridgeGuardTests) {
    testHTTPServeBridgeCrossQueueCallbacksAndDestroy();
    testNetworkParsersRejectInvalidMXContentLengthAndQueryURL();
    testFileDecodeEncodeBoundsAndDataBeforeFmtWAV();
    testBridgeNullNegativeCapAndNonFiniteGuards();
}
