#include <net/if.h>
#include "FixedText.hpp"
#include "NativeTestAssert.hpp"
#include "UPnPBridge.h"

#include <arpa/inet.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>

namespace {

uint32_t ip(const char* text) { return inet_addr(text); }

void testSSDPCapsAndDescription() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_max_description_bytes(), 64 * 1024);
    QUANTAP_NATIVE_EXPECT(quantap_ssdp_description_resource_seconds() == 8.0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_datagram_text_ok(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_datagram_text_ok(4096), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_datagram_text_ok(4095), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_should_fetch_description(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_should_fetch_description(0, 31), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_should_fetch_description(0, 32), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 200, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 299, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(1, 200, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 404, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 199, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 300, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 200, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_fetch_keeps_claim(0, 200, -1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_keeps_slot(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_description_keeps_slot(0), 0);
}

void testHostsMatchAndMX() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_hosts_match("10.0.0.5", "10.0.0.5"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_hosts_match("10.0.0.5", "10.0.0.6"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_hosts_match("[Fe80::1]", "fe80::1"), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_clamp_mx(0, 99), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_clamp_mx(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_clamp_mx(1, 9), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_clamp_mx(1, 3), 3);

    QUANTAP_NATIVE_EXPECT(quantap_ssdp_reply_delay(5, 0.5) == 2.5);
    QUANTAP_NATIVE_EXPECT(quantap_ssdp_reply_delay(5, 1.0) == 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_max_age_seconds(), 1800);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_alive_interval_seconds(), 900);
}

void testReplyThrottle() {
    for (const char* lan : {"10.0.0.1", "127.0.0.1", "172.16.0.1", "172.31.255.254",
                            "192.168.1.20", "169.254.3.4"}) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_is_lan_source(ip(lan)), 1);
    }
    for (const char* off : {"8.8.8.8", "172.15.0.1", "172.32.0.1", "192.169.0.1",
                            "169.253.0.1", "100.64.0.1", "0.0.0.0", "255.255.255.255"}) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_is_lan_source(ip(off)), 0);
    }

    QuantapSSDPReplyAdmit d{};
    quantap_ssdp_reply_admit_decide(&d, ip("8.8.8.8"), 0, 0, 0.0, -1e300);
    QUANTAP_NATIVE_EXPECT_EQ(d.admit, 0);

    const uint32_t peer = ip("192.168.1.20");
    double window = 1.0;
    int seen = 0;
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        quantap_ssdp_reply_admit_decide(&d, peer, seen, total, 1.0, window);
        QUANTAP_NATIVE_EXPECT_EQ(d.admit, 1);
        if (d.resetWindow) {
            window = 1.0;
            seen = 0;
            total = 0;
        }
        seen = d.nextSeen;
        total = d.nextTotal;
    }
    quantap_ssdp_reply_admit_decide(&d, peer, seen, total, 1.0, window);
    QUANTAP_NATIVE_EXPECT_EQ(d.admit, 0);

    quantap_ssdp_reply_admit_decide(&d, peer, seen, total, 1.0 + 5.0, window);
    QUANTAP_NATIVE_EXPECT_EQ(d.resetWindow, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.admit, 1);
}

void testSearchTarget() {
    char other[64];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_target_parse("ssdp:all", other, 64), quantapSSDPTargetAll);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_target_parse("  upnp:rootdevice  ", other, 64), quantapSSDPTargetRoot);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_target_parse("uuid:abc", other, 64), quantapSSDPTargetOther);
    QUANTAP_NATIVE_EXPECT(std::strcmp(other, "uuid:abc") == 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ssdp_target_matches(quantapSSDPTargetAll, nullptr, "x", "y"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_target_matches(quantapSSDPTargetRoot, nullptr, "upnp:rootdevice", "x"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_target_matches(quantapSSDPTargetOther, "uuid:abc", "uuid:abc::urn", "abc"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_target_matches(quantapSSDPTargetOther, "uuid:abc", "uuid:abc::urn", "xyz"), 0);
}

void testSOAPActionAndError() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_soap_action_parse(""), quantapSOAPActionNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_soap_action_parse("Play"), quantapSOAPActionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_soap_action_parse("X_GetFeatureList"), quantapSOAPActionOther);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_soap_action_wire(quantapSOAPActionPlay), "Play") == 0);
    QUANTAP_NATIVE_EXPECT(quantap_soap_action_wire(quantapSOAPActionNone) == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_soap_action_parse("GetCurrentTransportActions"), quantapSOAPActionGetCurrentTransportActions);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_soap_action_is_content_directory_query(quantapSOAPActionBrowse), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_code(quantapUPnPErrorInvalidAction), 401);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_code(quantapUPnPErrorInvalidInstanceID), 718);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_code(quantapUPnPErrorNoSuchObject), 701);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_upnp_error_description(quantapUPnPErrorNoSuchObject), "No such object") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_http_status(), 500);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_for_unknown(1), quantapUPnPErrorInvalidArgs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_error_for_unknown(0), quantapUPnPErrorInvalidAction);
    QUANTAP_NATIVE_EXPECT(quantap_upnp_soap_default_timeout() == 4.0);
    QUANTAP_NATIVE_EXPECT(quantap_upnp_soap_protocol_info_timeout() == 2.0);
}

void testXMLAndInstanceID() {
    const char* raw = "A & B <c>";
    char esc[64];
    const int need = quantap_upnp_xml_escape(raw, (int)std::strlen(raw), esc, 64);
    QUANTAP_NATIVE_EXPECT(need > 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(esc, "&amp;") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(esc, "&lt;") != nullptr);

    char un[64];
    quantap_upnp_xml_unescape(esc, (int)std::strlen(esc), un, 64);
    QUANTAP_NATIVE_EXPECT(std::strcmp(un, raw) == 0);

    char val[64];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(
            "<a><u:Name>x</u:Name></a>", (int)std::strlen("<a><u:Name>x</u:Name></a>"), "Name", val, 64),
        1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(val, "x") == 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_tag_prefix("<s:Body><u:Play xmlns:u=\"urn\">", 30, "u:", val, 64), 4);
    QUANTAP_NATIVE_EXPECT(std::strcmp(val, "Play") == 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_instance_id_error("<u:Play></u:Play>", 16), quantapDMRArgOk);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_instance_id_error("<InstanceID>0</InstanceID>", 26), quantapDMRArgOk);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_instance_id_error("<InstanceID>1</InstanceID>", 26), quantapDMRArgInvalidInstanceID);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_instance_id_error("<InstanceID>x</InstanceID>", 26), quantapDMRArgInvalidArgs);
    const std::string longDigits = "<InstanceID>" + std::string(64, '0') + "</InstanceID>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_instance_id_error(longDigits.c_str(), static_cast<int>(longDigits.size())),
        quantapDMRArgInvalidArgs);
    const std::string longAlpha = "<InstanceID>" + std::string(64, 'x') + "</InstanceID>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_instance_id_error(longAlpha.c_str(), static_cast<int>(longAlpha.size())),
        quantapDMRArgInvalidArgs);
    char smallOut[4] = {'A', 'B', 'C', 'D'};
    const int needLen = copyBytesNeed("hello", 5, smallOut, static_cast<int>(sizeof(smallOut)));
    QUANTAP_NATIVE_EXPECT_EQ(needLen, 5);
    QUANTAP_NATIVE_EXPECT_EQ(smallOut[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_connection_id_error("<ConnectionID>0</ConnectionID>", 30), quantapDMRArgOk);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_connection_id_error("<ConnectionID>1</ConnectionID>", 30), quantapDMRArgInvalidArgs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_connection_id_error("<u:GetCurrentConnectionInfo/>", 29), quantapDMRArgInvalidArgs);
}

void testXMLSOAPResponseAndFault() {
    char buf[1024];
    const int n = quantap_upnp_xml_soap_response(
        "urn:schemas-upnp-org:service:AVTransport:1",
        "GetTransportInfo",
        "<CurrentTransportState>PLAYING</CurrentTransportState>",
        buf,
        (int)sizeof(buf));
    QUANTAP_NATIVE_EXPECT(n > 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "<u:GetTransportInfoResponse") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "PLAYING") != nullptr);
    const int f = quantap_upnp_xml_soap_fault(quantapUPnPErrorTransitionNotAvailable, buf, (int)sizeof(buf));
    QUANTAP_NATIVE_EXPECT(f > 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "<errorCode>701</errorCode>") != nullptr);
    const char act[] = "Play\0";
    const char st[] = "SinkProtocolInfo\0string\0";
    const int s = quantap_upnp_xml_scpd(act, (int)sizeof(act), st, (int)sizeof(st), buf, (int)sizeof(buf));
    QUANTAP_NATIVE_EXPECT(s > 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "<name>Play</name>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "<name>A_ARG_TYPE_InstanceID</name>") != nullptr);
    const char svc[] = "urn:av\0AV&T\0/scpd\0/ctrl?a=1&b=2\0";
    char desc[2048];
    const int d = quantap_upnp_xml_device_description(
        "urn:device", "A & B", "abc", "http://127.0.0.1/?x=1&y=2", "Q < R",
        svc, (int)sizeof(svc), desc, (int)sizeof(desc));
    QUANTAP_NATIVE_EXPECT(d > 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<friendlyName>A &amp; B</friendlyName>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<manufacturer>Q &lt; R</manufacturer>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<URLBase>http://127.0.0.1/?x=1&amp;y=2</URLBase>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<serviceId>urn:upnp-org:serviceId:AV&amp;T</serviceId>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<controlURL>/ctrl?a=1&amp;b=2</controlURL>") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "Q < R") == nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(desc, "<UDN>uuid:abc</UDN>") != nullptr);
}

void testAVPostRefusesUnboundedRate() {
    QuantapAVTransport* av = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(av != nullptr);
    quantap_av_transport_note(
        av, "http://127.0.0.1/av", "http://127.0.0.1/stream.wav", 1e300, 24, 2, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_post(av, 0), 0);
    quantap_av_transport_note(
        av, "http://127.0.0.1/av", "http://127.0.0.1/stream.wav", INFINITY, 24, 2, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_post(av, 0), 0);
    quantap_av_transport_destroy(av);
    quantap_av_transport_destroy(nullptr);
}

void testAVNoteDropsAURLThatDoesNotFit() {
    QuantapAVTransport* av = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(av != nullptr);
    const std::string huge(800, 'a');
    quantap_av_transport_note(av, ("http://127.0.0.1/" + huge).c_str(), "http://127.0.0.1/stream.wav", kPCMRate44100, 16, 2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_post(av, 0), 0);
    quantap_av_transport_note(av, "http://127.0.0.1/av", ("http://127.0.0.1/" + huge).c_str(), kPCMRate44100, 16, 2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_post(av, 0), 0);
    quantap_av_transport_note(av, "http://127.0.0.1/av", "http://127.0.0.1/stream.wav", kPCMRate44100, 16, 2, 1);
    quantap_av_transport_note(av, ("http://127.0.0.1/" + huge).c_str(), "http://127.0.0.1/other.wav", kPCMRate44100, 24, 2, 0);
    double keptRate = 0;
    int keptBits = 0;
    int keptChannels = 0;
    int keptWAV = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_av_transport_media_shape(av, &keptRate, &keptBits, &keptChannels, &keptWAV), 1);
    QUANTAP_NATIVE_EXPECT_EQ(keptBits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(keptWAV, 1);
    quantap_av_transport_destroy(av);
}

void testAVHandlesStayIsolatedAndNullSafe() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_post(nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_stop(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_media_shape(nullptr, nullptr, nullptr, nullptr, nullptr), 0);
    quantap_av_transport_note(nullptr, "http://127.0.0.1/av", "http://127.0.0.1/s", kPCMRate48000, 24, 2, 0);

    QuantapAVTransport* a = quantap_av_transport_create();
    QuantapAVTransport* b = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(a != nullptr && b != nullptr);
    quantap_av_transport_note(a, "http://127.0.0.1/a", "http://127.0.0.1/a.wav", kPCMRate48000, 24, 2, 1);
    quantap_av_transport_note(b, "http://127.0.0.1/b", "http://127.0.0.1/b.pcm", 96000.0, 32, 2, 0);
    double rateA = 0;
    int bitsA = 0;
    int chA = 0;
    int wavA = 0;
    double rateB = 0;
    int bitsB = 0;
    int chB = 0;
    int wavB = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_media_shape(a, &rateA, &bitsA, &chA, &wavA), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_media_shape(b, &rateB, &bitsB, &chB, &wavB), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(rateA), kPCMIntRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(bitsA, 24);
    QUANTAP_NATIVE_EXPECT_EQ(wavA, 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(rateB), 96000);
    QUANTAP_NATIVE_EXPECT_EQ(bitsB, 32);
    QUANTAP_NATIVE_EXPECT_EQ(wavB, 0);
    quantap_av_transport_destroy(b);
    quantap_av_transport_destroy(a);
}

} // namespace

int runUPnPBridgePolicyTestsMore();
int runUPnPBridgeXMLPolicyTests();

QUANTAP_NATIVE_TEST(UPnPBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testSSDPCapsAndDescription();
    testHostsMatchAndMX();
    testReplyThrottle();
    testSearchTarget();
    testSOAPActionAndError();
    testXMLAndInstanceID();
    testXMLSOAPResponseAndFault();
    testAVPostRefusesUnboundedRate();
    testAVNoteDropsAURLThatDoesNotFit();
    testAVHandlesStayIsolatedAndNullSafe();
    if (runUPnPBridgePolicyTestsMore() != 0) return 1;
    if (runUPnPBridgeXMLPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testDMRStreamURIandLAN() {
    struct URICase {
        const char* scheme;
        const char* host;
        int portValid;
        int port;
        const char* lan;
        int streamPort;
        int want;
    };
    const URICase cases[] = {
        {"http", "127.0.0.1", 1, 8080, "192.168.1.2", 8080, 1},
        {"http", "localhost", 1, 8080, "192.168.1.2", 8080, 1},
        {"http", "::1", 1, 8080, "192.168.1.2", 8080, 1},
        {"http", "[::1]", 1, 8080, "192.168.1.2", 8080, 1},
        {"http", "192.168.1.2", 1, 8080, "192.168.1.2", 8080, 1},
        {"http", "evil.example", 1, 8080, "192.168.1.2", 8080, 0},
        {"http", "192.168.1.3", 1, 8080, "192.168.1.2", 8080, 0},
        {"https", "127.0.0.1", 1, 8080, "", 8080, 0},
        {"http", "127.0.0.1", 1, 9, "", 8080, 0},
        {"http", "127.0.0.1", 0, 8080, "", 8080, 0},
        {"http", "127.0.0.1", 1, 8080, "", 0, 0},
        {"http", "127.0.0.1\nbad", 1, 8080, "", 8080, 0},
        {"http", "", 1, 8080, "192.168.1.2", 8080, 0},
        {"http", "192.168.1.2", 1, 8080, "", 8080, 0},
        {nullptr, "127.0.0.1", 1, 8080, "192.168.1.2", 8080, 0},
        {"http", nullptr, 1, 8080, "192.168.1.2", 8080, 0},
    };
    for (const URICase& c : cases) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr_stream_uri_allows(c.scheme, c.host, c.portValid, c.port, c.lan, c.streamPort),
            c.want);
    }
    char localHost[256];
    if (gethostname(localHost, sizeof(localHost)) == 0 && localHost[0] != '\0') {
        localHost[sizeof(localHost) - 1] = '\0';
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr_stream_uri_allows("http", localHost, 1, 8080, "192.168.1.2", 8080), 1);
        const std::size_t n = std::strlen(localHost);
        const bool alreadyLocal = n > 6 && std::strcmp(localHost + n - 6, ".local") == 0;
        char alias[280];
        char upper[280];
        if (alreadyLocal) {
            std::snprintf(alias, sizeof(alias), "%.*s", static_cast<int>(n - 6), localHost);
        } else {
            std::snprintf(alias, sizeof(alias), "%s.local", localHost);
        }
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr_stream_uri_allows("http", alias, 1, 8080, "192.168.1.2", 8080), 1);
        std::snprintf(upper, sizeof(upper), "%s", localHost);
        for (char* p = upper; *p != '\0'; ++p) {
            if (*p >= 'a' && *p <= 'z') *p = static_cast<char>(*p - 'a' + 'A');
        }
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr_stream_uri_allows("http", upper, 1, 8080, "192.168.1.2", 8080), 1);
    }

    char path[64];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_stream_uri_request_path("", "/stream.wav", path, 64), 1);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(path, "/stream.wav") == 0 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_stream_uri_request_path("/ok", "/ok", path, 64), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_stream_uri_request_path("/x%0d", "/x%0d", path, 64), 0);

    int port = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_stream_uri_endpoint_port(0, 0, &port), 1);
    QUANTAP_NATIVE_EXPECT_EQ(port, 80);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_stream_uri_endpoint_port(1, 8080, &port), 1);
    QUANTAP_NATIVE_EXPECT_EQ(port, 8080);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_stream_uri_endpoint_port(1, 0, &port), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_stream_uri_endpoint_port(1, 70000, &port), 0);

    const int32_t good = static_cast<int32_t>(IFF_UP | IFF_MULTICAST);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_lan_interface_eligible("en0", good), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_lan_interface_eligible("lo0", good), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_lan_interface_eligible("utun2", good), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_lan_interface_eligible("lom0", good), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_lan_interface_eligible("en0", static_cast<int32_t>(IFF_UP | IFF_LOOPBACK | IFF_MULTICAST)),
        0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_parse("PLAYING"), quantapDMRStatePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_parse(""), quantapDMRStateStopped);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_parse("weird"), quantapDMRStateOther);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_is_playing(quantapDMRStatePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_is_idle_stopped(quantapDMRStateStopped, nullptr), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_transport_state_is_idle_stopped(quantapDMRStateOther, "  "), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_http_in_is_playing(0, quantapDMRStatePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_http_in_is_playing(501, quantapDMRStateStopped), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_http_in_is_playing(10, quantapDMRStateStopped), 0);

    char soap[64];
    QUANTAP_NATIVE_EXPECT(quantap_dmr_transport_state_soap(quantapDMRStatePlaying, nullptr, soap, 64) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(soap, "PLAYING") == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dmr_transport_state_soap_wire(quantapDMRStateOther, "RECORDING", soap, 64) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(soap, "STOPPED") == 0);
    char row[64];
    QUANTAP_NATIVE_EXPECT(quantap_dmr_transport_chrome_soap_row(quantapDMRStateOther, "  ", row, 64) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(row, "\xE2\x80\x94") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_http_in_status(0, 0, quantapDMRStateStopped, nullptr, soap, 64),
        quantapDMRHTTPInIdle);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr_http_in_status(0, 1, quantapDMRStateStopped, nullptr, soap, 64),
        quantapDMRHTTPInWaitingPCM);
    char label[64];
    QUANTAP_NATIVE_EXPECT(quantap_dlna_transport_status_label(quantapDLNATransportFailed, "  ", label, 64) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "Play failed") == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dlna_transport_status_label(quantapDLNATransportPlaying, nullptr, label, 64) > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "Playing") == 0);
}

} // namespace

int runUPnPBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testDMRStreamURIandLAN();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runUPnPBridgePolicyTestsMore() { return more_section::runUPnPBridgePolicyTestsMore(); }
