#include "NativeTestAssert.hpp"
#include "HTTPIdleRearm.h"
#include "HTTPServeBridge.h"
#include "HTTPStreamMath.h"
#include "QuantapNow.h"
#include "HTTPStreamPresentationBridge.h"
#include "QuantapPCMWord.hpp"
#include "UniqueHostTableBridge.h"
#include "FormatCoordinatorBridge.h"

#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>

namespace {

using quantap::pcm::kFourCCData;
using quantap::pcm::kFourCCRiff;
using quantap::pcm::kFourCCWave;
using quantap::pcm::loadU32;

void testWAVSizeFields() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_finite_data_size(), 0x7FFF'FFF0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_data_size(0), quantap_wav_finite_data_size());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_riff_size(0), 36u + quantap_wav_finite_data_size());
    QUANTAP_NATIVE_EXPECT(quantap_wav_riff_size(0) != 35u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_data_size(1), 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_riff_size(1), 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT(quantap_wav_riff_size(1) != 36u + 0xFFFF'FFFFu);
}

void testWAVHeaderWriteFiniteAndUnknown() {
    uint8_t buf[64] = {};
    const int n = quantap_wav_header_write(buf, 64, 2, kPCMIntRate352800, 6, 24, 0);
    QUANTAP_NATIVE_EXPECT_EQ(n, quantapWAVHeaderBytes);
    QUANTAP_NATIVE_EXPECT(loadU32(buf) == kFourCCRiff);
    QUANTAP_NATIVE_EXPECT(loadU32(buf + 8) == kFourCCWave);
    QUANTAP_NATIVE_EXPECT(loadU32(buf + 36) == kFourCCData);
    QUANTAP_NATIVE_EXPECT_EQ(loadU32(buf + 40), quantap_wav_finite_data_size());
    QUANTAP_NATIVE_EXPECT_EQ(loadU32(buf + 4), quantap_wav_riff_size(0));

    std::memset(buf, 0, sizeof(buf));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write(buf, 64, 2, kPCMIntRate48000, 6, 24, 1), quantapWAVHeaderBytes);
    QUANTAP_NATIVE_EXPECT_EQ(loadU32(buf + 4), 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT_EQ(loadU32(buf + 40), 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT(loadU32(buf + 4) != 36u + 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write(nullptr, 64, 2, kPCMIntRate44100, 4, 16, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write(buf, 8, 2, kPCMIntRate44100, 4, 16, 0), 0);

    std::memset(buf, 0, sizeof(buf));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_wav_header_write_ieee_float(buf, 64, 2, kPCMIntRate48000, 8, 32, 0), quantapWAVHeaderBytes);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(buf + 20), 3u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(buf + 34), 32u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write(buf, 64, 2, kPCMIntRate48000, 8, 32, 0), quantapWAVHeaderBytes);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(buf + 20), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write_ieee_float(nullptr, 64, 2, kPCMIntRate44100, 8, 32, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_header_write_ieee_float(buf, 8, 2, kPCMIntRate44100, 8, 32, 0), 0);
}

void testPullContentTypeAllowsAudio() {
    struct Case {
        const char* head;
        int want;
    };
    const Case cases[] = {
        {nullptr, 1},
        {"HTTP/1.1 200 OK\r\n\r\n", 1},
        {"HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\n\r\n", 1},
        {"HTTP/1.1 200 OK\r\nContent-Type: AUDIO/L16;rate=48000;channels=2\r\n\r\n", 1},
        {"HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n", 1},
        {"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n", 0},
        {"HTTP/1.1 200 OK\r\nContent-Type: application/xml\r\n\r\n", 0},
        {"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n", 0},
    };
    for (const Case& c : cases) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pull_content_type_allows_audio(c.head), c.want);
    }
}

void testHTTPStreamPaceGuards() {
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pace_lan_lead_seconds() - 2.0) < 1e-12);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_http_pace_loopback_lead_seconds() - 0.16) < 1e-12);
    QUANTAP_NATIVE_EXPECT(quantap_http_pace_lan_lead_seconds() > quantap_http_pace_loopback_lead_seconds());
    const double bps = 176400.0;
    const double loopLead = quantap_http_pace_loopback_lead_seconds();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(0, bps, 0, loopLead), (int64_t)std::floor(bps * loopLead));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(-4, bps, 0, 1), (int64_t)bps);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(NAN, bps, 0, 1), (int64_t)bps);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, -8, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(0, bps, 0, -2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, bps, (int64_t)bps + 8, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, bps, -4, 0), (int64_t)bps);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, INFINITY, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, NAN, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(INFINITY, bps, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(0, bps, 0, INFINITY), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(-INFINITY, bps, 0, 1), (int64_t)bps);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(1, DBL_MAX, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(0, bps, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pace_allowed_bytes(0.5, bps, 0, 0.5), (int64_t)bps);
}

void testHTTPStreamBodyTables() {
    QUANTAP_NATIVE_EXPECT(quantap_http_stream_body_sends_wav_header(quantapHTTPStreamBodyWAV) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_http_stream_body_sends_wav_header(quantapHTTPStreamBodyLPCM) == 0);
    char path[32];
    QUANTAP_NATIVE_EXPECT(quantap_http_stream_body_stream_path(quantapHTTPStreamBodyWAV, path, 32) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(path, "stream.wav") == 0);
    quantap_http_stream_body_stream_path(quantapHTTPStreamBodyLPCM, path, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(path, "stream.lpcm") == 0);
    char type[64];
    quantap_http_stream_body_content_type(quantapHTTPStreamBodyWAV, "audio/L16;rate=44100;channels=2", type, 64);
    QUANTAP_NATIVE_EXPECT(std::strcmp(type, "audio/wav") == 0);
    quantap_http_stream_body_content_type(quantapHTTPStreamBodyLPCM, "audio/L24;rate=88200;channels=2", type, 64);
    QUANTAP_NATIVE_EXPECT(std::strcmp(type, "audio/L24;rate=88200;channels=2") == 0);
    int lpcmBps = 0;
    double lpcmRate = 0;
    int lpcmChannels = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_lpcm_content_type_parse(
            "HTTP/1.1 200 OK\r\nContent-Type: audio/L16;rate=48000;channels=2\r\n\r\n",
            &lpcmBps,
            &lpcmRate,
            &lpcmChannels),
        2);
    QUANTAP_NATIVE_EXPECT_EQ(lpcmBps, 2);
    QUANTAP_NATIVE_EXPECT(lpcmRate == 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(lpcmChannels, 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_lpcm_content_type_parse("Content-Type: audio/wav\r\n", &lpcmBps, &lpcmRate, &lpcmChannels), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_lpcm_content_type_parse(
            "Content-Type: audio/L16;bitrate=128000;rate=44100;channels=2\r\n",
            &lpcmBps,
            &lpcmRate,
            &lpcmChannels),
        2);
    QUANTAP_NATIVE_EXPECT(lpcmRate == 44100.0);
    QUANTAP_NATIVE_EXPECT_EQ(lpcmChannels, 2);
    char proto[128];
    quantap_http_stream_body_protocol_info(quantapHTTPStreamBodyWAV, "", proto, 128);
    QUANTAP_NATIVE_EXPECT(std::strstr(proto, "DLNA.ORG_PN=WAV") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(proto, "DLNA.ORG_OP=00") != nullptr);
    quantap_http_stream_body_protocol_info(
        quantapHTTPStreamBodyLPCM, "audio/L24;rate=88200;channels=2", proto, 128);
    QUANTAP_NATIVE_EXPECT(std::strstr(proto, "PN=LPCM") != nullptr);
    char didl[2048];
    quantap_http_stream_body_didl_lite(
        quantapHTTPStreamBodyWAV,
        "http://127.0.0.1/stream.wav?x=1&y=2",
        "",
        "A & B <live>",
        "Someone",
        didl,
        2048);
    QUANTAP_NATIVE_EXPECT(std::strstr(didl, "<dc:title>A &amp; B &lt;live&gt;</dc:title>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(didl, "<upnp:artist>Someone</upnp:artist>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(didl, "stream.wav?x=1&amp;y=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(didl, "id=\"1\"") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(didl, "parentID=\"0\"") != nullptr);
    char tiny[32];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_stream_body_didl_lite(
            quantapHTTPStreamBodyWAV, "http://127.0.0.1/stream.wav", "", "Title", "", tiny, 32),
        0);
    QUANTAP_NATIVE_EXPECT(tiny[0] == 0);
    const int didlNeed = quantap_http_stream_body_didl_lite(
        quantapHTTPStreamBodyWAV, "http://127.0.0.1/stream.wav", "", "Title", "", nullptr, 0);
    QUANTAP_NATIVE_EXPECT(didlNeed > 0);
    std::string quotes(120, '"');
    char overflow[2048];
    quantap_http_stream_body_didl_lite(
        quantapHTTPStreamBodyWAV, "http://127.0.0.1/stream.wav", "", quotes.c_str(), quotes.c_str(), overflow, 2048);
    QUANTAP_NATIVE_EXPECT(std::strstr(overflow, "<dc:title>Quantap</dc:title>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(overflow, "<upnp:artist>") == nullptr);
    char info[512];
    const int serverInfo = quantap_upnp_connection_info_soap(0, info, 512);
    QUANTAP_NATIVE_EXPECT(serverInfo > 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(info, "<Direction>Output</Direction>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(info, "<Status>OK</Status>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(info, "<RcsID>0</RcsID>") != nullptr);
    const int rendererInfo = quantap_upnp_connection_info_soap(1, info, 512);
    QUANTAP_NATIVE_EXPECT(rendererInfo > 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(info, "<Direction>Input</Direction>") != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_connection_info_soap(0, info, 8), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_http_post_service(quantapUPnPHTTPRouteConnectionManagerControl),
        quantapUPnPHTTPRouteConnectionManagerControl);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_http_post_service(quantapUPnPHTTPRouteConnectionManagerSCPD),
        quantapUPnPHTTPRouteOther);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_http_post_service(quantapUPnPHTTPRouteContentDirectorySCPD),
        quantapUPnPHTTPRouteOther);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_http_post_service(quantapUPnPHTTPRouteContentDirectoryControl),
        quantapUPnPHTTPRouteContentDirectoryControl);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_post_service(quantapUPnPHTTPRouteStream), quantapUPnPHTTPRouteOther);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_post_service(quantapUPnPHTTPRouteDescription), quantapUPnPHTTPRouteOther);
}

void testFormatCoordinatorBridge() {
    QuantapFormatCoordinator* c = quantap_format_coordinator_create();
    QUANTAP_NATIVE_EXPECT(c != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_is_playing(c), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_notified_playing(c), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_chrome_playing(c, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_chrome_playing(c, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_apply_playback(c, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_notified_playing(c), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_chrome_playing(c, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_apply_playback(c, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_apply_playback(c, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_is_playing(c), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_chrome_playing(c, 0), 1);
    quantap_format_coordinator_destroy(c);

    const char packed[] = {'P', 'e', 'r', 's', 'i', 's', 't', 'e', 'n', 't', 'I', 'D', 0, '4', '2', 0, 0};
    QuantapMusicPlayerInfo info{};
    quantap_music_player_info_fill_from_packed(packed, static_cast<int>(sizeof(packed)), &info);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasPersistentID, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(info.persistentIDBuf, "42") == 0);
}

void testUPnPRouteReadsWholePath() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_route_parse("/Stream.WAV"), quantapUPnPHTTPRouteStream);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_route_parse("/"), quantapUPnPHTTPRouteDescription);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_route_parse(nullptr), quantapUPnPHTTPRouteOther);
    const std::string deep = "/" + std::string(300, 'a') + "/stream.wav";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_route_parse(deep.c_str()), quantapUPnPHTTPRouteStream);
    const std::string deepSCPD = "/" + std::string(300, 'a') + "/AVTransport.xml";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_http_route_parse(deepSCPD.c_str()), quantapUPnPHTTPRouteAVTransportSCPD);
}

void testHTTPIdleRearmUsesUptimeClockDomain() {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http.rearm", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* server = quantap_pcmhttp_server_create(q);
    QUANTAP_NATIVE_EXPECT(server != nullptr);
    quantap_http_idle_rearm_reset_facts();
    quantap_pcmhttp_server_register_live(server);
    // Server has no live GET yet, so needs_now() reports 1; after destroy, unregistered server reports 0.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_needs_now(), 1);
    quantap_pcmhttp_server_destroy(server);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_idle_rearm_needs_now(), 0);

    // Verify quantap_http_idle_rearm_delay_ns() uses the same CLOCK_UPTIME_RAW domain as quantap_now_ns().
    double due = 0;
    int fire = 0;
    const double now = static_cast<double>(quantap_now_ns()) * 1e-9;
    quantap_http_idle_rearm_advance(1, now, &due, &fire);
    QUANTAP_NATIVE_EXPECT_EQ(fire, 0);
    QUANTAP_NATIVE_EXPECT(due > now);
    dispatch_release(q);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HTTPStreamMathPolicyTests) {
    testWAVSizeFields();
    testWAVHeaderWriteFiniteAndUnknown();
    testPullContentTypeAllowsAudio();
    testHTTPStreamPaceGuards();
    testHTTPStreamBodyTables();
    testFormatCoordinatorBridge();
    testUPnPRouteReadsWholePath();
    testHTTPIdleRearmUsesUptimeClockDomain();
}
