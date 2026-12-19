#include "NativeTestAssert.hpp"
#include "SSDPWireDoor.h"
#include "UPnPControlDoor.h"
#include "UPnPDoor.h"

#include <cstring>
#include <string>

namespace {

std::string unescape(const char* in) {
    const int len = static_cast<int>(std::strlen(in));
    const int need = quantap_upnp_xml_unescape(in, len, nullptr, 0);
    QUANTAP_NATIVE_EXPECT_EQ(need, len + 1);
    std::string out(static_cast<size_t>(need), '\0');
    quantap_upnp_xml_unescape(in, len, out.data(), need);
    out.resize(std::strlen(out.c_str()));
    return out;
}

void testNumericReferencesDecodeToUTF8() {
    QUANTAP_NATIVE_EXPECT(unescape("a&#38;b") == "a&b");
    QUANTAP_NATIVE_EXPECT(unescape("a&#x26;b&#X3C;") == "a&b<");
    QUANTAP_NATIVE_EXPECT(unescape("&#xE9;") == "\xC3\xA9");
    QUANTAP_NATIVE_EXPECT(unescape("&#8364;") == "\xE2\x82\xAC");
    QUANTAP_NATIVE_EXPECT(unescape("&#x1F3B5;") == "\xF0\x9F\x8E\xB5");
    QUANTAP_NATIVE_EXPECT(unescape("&#x10FFFF;") == "\xF4\x8F\xBF\xBF");
    QUANTAP_NATIVE_EXPECT(unescape("http://h/s?a=1&amp;b=2&#38;c=3") == "http://h/s?a=1&b=2&c=3");
}

void testMalformedNumericReferencesStayLiteral() {
    for (const char* raw : {"&#x110000;", "&#xD800;", "&#0;", "&#;", "&#x;", "&#12", "&#1a;", "&#", "&",
                            "&#99999999999999999999;"}) {
        QUANTAP_NATIVE_EXPECT(unescape(raw) == raw);
    }
}

void testDeviceParseRendererUnescapesEntities() {
    const char* xml =
        "<root><device>"
        "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
        "<friendlyName>Living &amp; Room</friendlyName>"
        "<UDN>uuid:test-renderer</UDN>"
        "<serviceList><service>"
        "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
        "<controlURL>/ctrl?a=1&amp;b=2</controlURL>"
        "</service></serviceList>"
        "</device></root>";
    char name[128] = {};
    char control[128] = {};
    char cm[128] = {};
    char rc[128] = {};
    char udn[128] = {};
    const int ok = quantap_upnp_device_parse_renderer(
        xml, static_cast<int>(std::strlen(xml)), nullptr, name, control, cm, rc, udn, 128);
    QUANTAP_NATIVE_EXPECT_EQ(ok, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(name, "Living & Room") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(control, "/ctrl?a=1&b=2") == 0);
    QUANTAP_NATIVE_EXPECT(rc[0] == '\0');
}

void testDeviceParseRendererReadsRenderingControl() {
    const char* xml =
        "<root><device>"
        "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
        "<friendlyName>Box</friendlyName>"
        "<UDN>uuid:rc-box</UDN>"
        "<serviceList>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
        "<controlURL>/AVTransport/ctrl</controlURL>"
        "</service>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>"
        "<controlURL>/RenderingControl/ctrl?x=1&amp;y=2</controlURL>"
        "</service>"
        "</serviceList>"
        "</device></root>";
    char name[128] = {};
    char control[128] = {};
    char cm[128] = {};
    char rc[128] = {};
    char udn[128] = {};
    const int ok = quantap_upnp_device_parse_renderer(
        xml, static_cast<int>(std::strlen(xml)), nullptr, name, control, cm, rc, udn, 128);
    QUANTAP_NATIVE_EXPECT_EQ(ok, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(control, "/AVTransport/ctrl") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rc, "/RenderingControl/ctrl?x=1&y=2") == 0);

    const char* location = "http://192.168.1.9:9000/desc.xml";
    char resolved[128] = {};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_device_renderer(
            xml, static_cast<int>(std::strlen(xml)), location, nullptr, name, control, cm, resolved, udn, 128),
        1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(resolved, "http://192.168.1.9:9000/RenderingControl/ctrl?x=1&y=2") == 0);

    const char* foreign =
        "<root><device>"
        "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
        "<friendlyName>Box</friendlyName>"
        "<serviceList>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
        "<controlURL>/AVTransport/ctrl</controlURL>"
        "</service>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>"
        "<controlURL>http://10.0.0.9/RenderingControl/ctrl</controlURL>"
        "</service>"
        "</serviceList>"
        "</device></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_device_renderer(
            foreign,
            static_cast<int>(std::strlen(foreign)),
            location,
            nullptr,
            name,
            control,
            cm,
            resolved,
            udn,
            128),
        1);
    QUANTAP_NATIVE_EXPECT(resolved[0] == '\0');
}

void testSSDPBrowserStopPreservesReuse() {
    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(browser != nullptr);
    int searchCalls = 0;
    quantap_ssdp_browser_set_on_search(
        browser,
        [](const char*, void* ctx) { *static_cast<int*>(ctx) += 1; },
        &searchCalls);
    quantap_ssdp_browser_stop(browser);
    quantap_ssdp_browser_search(browser, "nonexistent-if0");
    // Drain browser serial queue via stop before reading searchCalls.
    quantap_ssdp_browser_stop(browser);
    QUANTAP_NATIVE_EXPECT(searchCalls >= 1);
    quantap_ssdp_browser_destroy(browser);
}

void testXMLEscapeElementAndTagPrefixBoundaries() {
    const char* raw = "A & B < C > \"D\" 'E'";
    const int rawLen = static_cast<int>(std::strlen(raw));
    const int need = quantap_upnp_xml_escape(raw, rawLen, nullptr, 0);
    QUANTAP_NATIVE_EXPECT(need > rawLen);
    std::string escaped(static_cast<size_t>(need), '\0');
    const int written = quantap_upnp_xml_escape(raw, rawLen, escaped.data(), need);
    QUANTAP_NATIVE_EXPECT_EQ(written, need);
    QUANTAP_NATIVE_EXPECT(std::strcmp(escaped.c_str(), "A &amp; B &lt; C &gt; &quot;D&quot; &apos;E&apos;") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_escape(nullptr, 1, escaped.data(), need), 0);
    char tiny[4] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_escape(raw, rawLen, tiny, 4), need);

    const char* soap =
        "<s:Envelope><s:Body><u:SetAVTransportURIResponse><Track>Hi</Track></u:SetAVTransportURIResponse></s:Body></s:Envelope>";
    const int soapLen = static_cast<int>(std::strlen(soap));
    char tagBuf[64] = {};
    const int tagLen = quantap_upnp_xml_tag_prefix(soap, soapLen, "u:", tagBuf, sizeof(tagBuf));
    QUANTAP_NATIVE_EXPECT(tagLen > 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(tagBuf, "SetAVTransportURIResponse") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_tag_prefix(soap, soapLen, "z:", tagBuf, sizeof(tagBuf)), -1);

    char elemBuf[16] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_element(soap, soapLen, "Track", nullptr, 0), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_element(soap, soapLen, "Track", elemBuf, sizeof(elemBuf)), 2);
    QUANTAP_NATIVE_EXPECT(std::strncmp(elemBuf, "Hi", 2) == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_element(soap, soapLen, "Missing", elemBuf, sizeof(elemBuf)), -1);

    const int maxClose = quantap_upnp_xml_max_close_name();
    QUANTAP_NATIVE_EXPECT(maxClose >= 64);
    const std::string longTag(static_cast<size_t>(maxClose) + 16, 'a');
    const std::string overMaxXML = "<" + longTag + ">val</" + longTag + ">";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(overMaxXML.c_str(), static_cast<int>(overMaxXML.size()), longTag.c_str(), elemBuf, sizeof(elemBuf)),
        -1);
}

} // namespace

int runUPnPDoorXMLPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testNumericReferencesDecodeToUTF8();
    testMalformedNumericReferencesStayLiteral();
    testDeviceParseRendererUnescapesEntities();
    testDeviceParseRendererReadsRenderingControl();
    testSSDPBrowserStopPreservesReuse();
    testXMLEscapeElementAndTagPrefixBoundaries();
    return quantap::native_test::failureCount() - start;
}
