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
    char udn[128] = {};
    const int ok = quantap_upnp_device_parse_renderer(
        xml, static_cast<int>(std::strlen(xml)), nullptr, name, control, cm, udn, 128);
    QUANTAP_NATIVE_EXPECT_EQ(ok, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(name, "Living & Room") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(control, "/ctrl?a=1&b=2") == 0);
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

} // namespace

int runUPnPDoorXMLPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testNumericReferencesDecodeToUTF8();
    testMalformedNumericReferencesStayLiteral();
    testDeviceParseRendererUnescapesEntities();
    testSSDPBrowserStopPreservesReuse();
    return quantap::native_test::failureCount() - start;
}
