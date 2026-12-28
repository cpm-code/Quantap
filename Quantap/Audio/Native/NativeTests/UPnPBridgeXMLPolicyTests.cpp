#include "NativeTestAssert.hpp"
#include "SSDPWireBridge.h"
#include "UPnPControlBridge.h"
#include "UPnPBridge.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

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
                            "&#99999999999999999999;",
                            "&#1;", "&#x08;", "&#11;", "&#12;", "&#x0E;", "&#x1F;", "&#xFFFE;", "&#xFFFF;"}) {
        QUANTAP_NATIVE_EXPECT(unescape(raw) == raw);
    }
    QUANTAP_NATIVE_EXPECT(unescape("&#9;") == "\t");
    QUANTAP_NATIVE_EXPECT(unescape("&#10;") == "\n");
    QUANTAP_NATIVE_EXPECT(unescape("&#13;") == "\r");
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

    const char* hostnameServices =
        "<root><device>"
        "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
        "<friendlyName>Box</friendlyName>"
        "<serviceList>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
        "<controlURL>http://livingroom.local:9000/AVTransport/ctrl</controlURL>"
        "</service>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType>"
        "<controlURL>http://livingroom.local:9000/ConnectionManager/ctrl</controlURL>"
        "</service>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>"
        "<controlURL>http://livingroom.local:9000/RenderingControl/ctrl</controlURL>"
        "</service>"
        "</serviceList>"
        "</device></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_device_renderer(
            hostnameServices,
            static_cast<int>(std::strlen(hostnameServices)),
            location,
            nullptr,
            name,
            control,
            cm,
            resolved,
            udn,
            128),
        1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(cm, "http://192.168.1.9:9000/ConnectionManager/ctrl") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(resolved, "http://192.168.1.9:9000/RenderingControl/ctrl") == 0);

    const char* hostnameAVT =
        "<root><device>"
        "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
        "<friendlyName>Box</friendlyName>"
        "<serviceList>"
        "<service>"
        "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
        "<controlURL>http://livingroom.local:9000/AVTransport/ctrl</controlURL>"
        "</service>"
        "</serviceList>"
        "</device></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_device_renderer(
            hostnameAVT,
            static_cast<int>(std::strlen(hostnameAVT)),
            location,
            nullptr,
            name,
            control,
            cm,
            resolved,
            udn,
            128),
        1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(control, "http://192.168.1.9:9000/AVTransport/ctrl") == 0);
    QUANTAP_NATIVE_EXPECT(resolved[0] == '\0');

    struct URLCase {
        const char* avt;
        const char* cm;
        const char* rc;
        const char* wantControl;
        const char* wantCM;
        const char* wantRC;
        int accepted;
    };
    const URLCase urlCases[] = {
        {"/AVTransport/ctrl", "/ConnectionManager/ctrl", "/RenderingControl/ctrl",
         "http://192.168.1.9:9000/AVTransport/ctrl",
         "http://192.168.1.9:9000/ConnectionManager/ctrl",
         "http://192.168.1.9:9000/RenderingControl/ctrl", 1},
        {"http://livingroom.local:9000/AVTransport/ctrl",
         "http://livingroom.local:9000/ConnectionManager/ctrl",
         "http://livingroom.local:9000/RenderingControl/ctrl",
         "http://192.168.1.9:9000/AVTransport/ctrl",
         "http://192.168.1.9:9000/ConnectionManager/ctrl",
         "http://192.168.1.9:9000/RenderingControl/ctrl", 1},
        {"/AVTransport/ctrl", "http://10.0.0.9/ConnectionManager/ctrl",
         "http://10.0.0.9/RenderingControl/ctrl",
         "http://192.168.1.9:9000/AVTransport/ctrl", "", "", 1},
        {"http://10.0.0.9/AVTransport/ctrl", "", "",
         "http://192.168.1.9/AVTransport/ctrl", "", "", 1},
        {"/AVTransport/ctrl", "http://livingroom.local:9000/ConnectionManager/ctrl",
         "http://10.0.0.9/RenderingControl/ctrl",
         "http://192.168.1.9:9000/AVTransport/ctrl",
         "http://192.168.1.9:9000/ConnectionManager/ctrl", "", 1},
    };
    for (const URLCase& c : urlCases) {
        std::string xml =
            "<root><device>"
            "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
            "<friendlyName>Box</friendlyName><serviceList><service>"
            "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>";
        xml += c.avt;
        xml += "</controlURL></service>";
        if (c.cm[0] != '\0') {
            xml += "<service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>";
            xml += c.cm;
            xml += "</controlURL></service>";
        }
        if (c.rc[0] != '\0') {
            xml += "<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><controlURL>";
            xml += c.rc;
            xml += "</controlURL></service>";
        }
        xml += "</serviceList></device></root>";
        char gotControl[128] = {};
        char gotCM[128] = {};
        char gotRC[128] = {};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_upnp_device_renderer(
                xml.c_str(), static_cast<int>(xml.size()), location, nullptr,
                name, gotControl, gotCM, gotRC, udn, 128),
            c.accepted);
        QUANTAP_NATIVE_EXPECT(std::strcmp(gotControl, c.wantControl) == 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(gotCM, c.wantCM) == 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(gotRC, c.wantRC) == 0);
    }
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

void testSSDPBrowserKeepsNotifyListenAfterSearch() {
    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(browser != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_browser_notify_listening(browser), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_browser_notify_listening(nullptr), 0);
    quantap_ssdp_browser_search(browser, nullptr);
    const int listening = quantap_ssdp_browser_notify_listening(browser);
    QuantapLANIPv4 nics[8];
    const int n = quantap_lan_multicast_ipv4_interfaces(nics, 8);
    if (n > 0) {
        QUANTAP_NATIVE_EXPECT_EQ(listening, 1);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(listening, 0);
    }
    quantap_ssdp_browser_stop(browser);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_browser_notify_listening(browser), 0);
    quantap_ssdp_browser_destroy(browser);
}

void testSSDPCopyUDNOrUSNFallsBackWhenDescriptionOmitsUDN() {
    char out[64] = {};
    quantap_ssdp_copy_udn_or_usn("uuid:from-desc", "uuid:from-usn::upnp:rootdevice", out, 64);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out, "uuid:from-desc") == 0);
    quantap_ssdp_copy_udn_or_usn("", "uuid:from-usn::urn:schemas-upnp-org:device:MediaRenderer:1", out, 64);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out, "uuid:from-usn") == 0);
    quantap_ssdp_copy_udn_or_usn(nullptr, nullptr, out, 64);
    QUANTAP_NATIVE_EXPECT(out[0] == 0);
}

void testSSDPBrowserByeByeInvokesCallback() {
    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(browser != nullptr);
    char seen[128] = {};
    quantap_ssdp_browser_set_on_byebye(
        browser,
        [](const char* usn, void* ctx) {
            auto* out = static_cast<char*>(ctx);
            std::strncpy(out, usn, 127);
            out[127] = 0;
        },
        seen);
    const char* packet =
        "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
        "NT: uuid:abcd\r\nNTS: ssdp:byebye\r\nUSN: uuid:abcd::upnp:rootdevice\r\n\r\n";
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(packet), static_cast<int>(std::strlen(packet)), "127.0.0.1");
    quantap_ssdp_browser_stop(browser);
    QUANTAP_NATIVE_EXPECT(seen[0] == 0);
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(packet), static_cast<int>(std::strlen(packet)), nullptr);
    quantap_ssdp_browser_stop(browser);
    QUANTAP_NATIVE_EXPECT(std::strcmp(seen, "uuid:abcd::upnp:rootdevice") == 0);
    quantap_ssdp_browser_destroy(browser);
}

void testSSDPHostnameLocationFetchesFromSource() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    const uint16_t descPort = ntohs(addr.sin_port);
    std::atomic<int> stopPeer{0};
    std::thread peer([listenFd, &stopPeer]() {
        const char* xml =
            "<root><device>"
            "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
            "<friendlyName>Named</friendlyName>"
            "<UDN>uuid:named-box</UDN>"
            "<serviceList><service>"
            "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
            "<controlURL>/AVTransport/ctrl</controlURL>"
            "</service></serviceList>"
            "</device></root>";
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(listenFd, &fds);
            timeval tv{0, 50000};
            if (select(listenFd + 1, &fds, nullptr, nullptr, &tv) <= 0) continue;
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) continue;
            char req[512];
            (void)recv(client, req, sizeof(req), 0);
            const std::string body(xml);
            const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)send(client, resp.data(), resp.size(), 0);
            close(client);
        }
    });

    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(browser != nullptr);
    std::atomic<int> found{0};
    quantap_ssdp_browser_set_on_renderer(
        browser,
        nullptr,
        [](const char*, const char*, const char*, const char*, const char*, const char*, void* ctx) {
            static_cast<std::atomic<int>*>(ctx)->store(1, std::memory_order_release);
        },
        &found);
    const std::string named = "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                              "LOCATION: http://named-box.local:" +
                              std::to_string(descPort) +
                              "/desc.xml\r\nNTS: ssdp:alive\r\nUSN: uuid:named-box::upnp:rootdevice\r\n\r\n";
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(named.data()), static_cast<int>(named.size()), "127.0.0.1");
    int got = 0;
    for (int i = 0; i < 80; ++i) {
        if (found.load(std::memory_order_acquire) != 0) {
            got = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(got, 1);

    struct LocationCase {
        const char* locationHost;
        const char* sourceHost;
        const char* usn;
        int wantFound;
    };
    const LocationCase locationCases[] = {
        {"127.0.0.1", "127.0.0.1", "uuid:ip-box::upnp:rootdevice", 1},
        {"named-box.local", "127.0.0.1", "uuid:named-again::upnp:rootdevice", 1},
        {"127.0.0.2", "127.0.0.1", "uuid:spoof-box::upnp:rootdevice", 0},
        {"user@named-box.local", "127.0.0.1", "uuid:userinfo-box::upnp:rootdevice", 0},
    };
    int pathSlot = 0;
    for (const LocationCase& c : locationCases) {
        found.store(0, std::memory_order_release);
        ++pathSlot;
        const std::string packet = std::string("NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nLOCATION: http://") +
                                   c.locationHost + ":" + std::to_string(descPort) +
                                   "/desc-" + std::to_string(pathSlot) +
                                   ".xml\r\nNTS: ssdp:alive\r\nUSN: " + c.usn + "\r\n\r\n";
        quantap_ssdp_browser_ingest(
            browser, reinterpret_cast<const uint8_t*>(packet.data()), static_cast<int>(packet.size()), c.sourceHost);
        int hit = 0;
        for (int i = 0; i < (c.wantFound != 0 ? 80 : 6); ++i) {
            if (found.load(std::memory_order_acquire) != 0) {
                hit = 1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        QUANTAP_NATIVE_EXPECT_EQ(hit, c.wantFound);
    }
    quantap_ssdp_browser_stop(browser);
    stopPeer.store(1, std::memory_order_release);
    peer.join();
    close(listenFd);
    quantap_ssdp_browser_destroy(browser);
}

void testSSDPAliveNotifyRetargetsByeByeHost() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) {
        return;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    const uint16_t descPort = ntohs(addr.sin_port);
    std::atomic<int> stopPeer{0};
    std::thread peer([listenFd, &stopPeer]() {
        const char* xml =
            "<root><device>"
            "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
            "<friendlyName>Moved</friendlyName>"
            "<UDN>uuid:moved-box</UDN>"
            "<serviceList><service>"
            "<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>"
            "<controlURL>/AVTransport/ctrl</controlURL>"
            "</service></serviceList>"
            "</device></root>";
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(listenFd, &fds);
            timeval tv{0, 50000};
            if (select(listenFd + 1, &fds, nullptr, nullptr, &tv) <= 0) {
                continue;
            }
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            char req[512];
            (void)recv(client, req, sizeof(req), 0);
            const std::string body(xml);
            const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)send(client, resp.data(), resp.size(), 0);
            close(client);
        }
    });

    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(browser != nullptr);
    std::atomic<int> found{0};
    quantap_ssdp_browser_set_on_renderer(
        browser,
        nullptr,
        [](const char*, const char*, const char*, const char*, const char*, const char*, void* ctx) {
            static_cast<std::atomic<int>*>(ctx)->store(1, std::memory_order_release);
        },
        &found);
    char seen[128] = {};
    quantap_ssdp_browser_set_on_byebye(
        browser,
        [](const char* usn, void* ctx) {
            auto* out = static_cast<char*>(ctx);
            std::strncpy(out, usn, 127);
            out[127] = 0;
        },
        seen);
    const std::string alive1 = "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                               "LOCATION: http://127.0.0.1:" +
                               std::to_string(descPort) +
                               "/desc.xml\r\nNTS: ssdp:alive\r\nUSN: uuid:moved-box::upnp:rootdevice\r\n\r\n";
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(alive1.data()), static_cast<int>(alive1.size()), "127.0.0.1");
    int got = 0;
    for (int i = 0; i < 80; ++i) {
        if (found.load(std::memory_order_acquire) != 0) {
            got = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(got, 1);
    const char* alive2 =
        "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
        "LOCATION: http://127.0.0.2:9/desc.xml\r\nNTS: ssdp:alive\r\nUSN: uuid:moved-box::upnp:rootdevice\r\n\r\n";
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(alive2), static_cast<int>(std::strlen(alive2)), "127.0.0.2");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const char* bye =
        "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
        "NT: uuid:moved-box\r\nNTS: ssdp:byebye\r\nUSN: uuid:moved-box::upnp:rootdevice\r\n\r\n";
    quantap_ssdp_browser_ingest(
        browser, reinterpret_cast<const uint8_t*>(bye), static_cast<int>(std::strlen(bye)), "127.0.0.2");
    quantap_ssdp_browser_stop(browser);
    QUANTAP_NATIVE_EXPECT(seen[0] == '\0');
    stopPeer.store(1, std::memory_order_release);
    peer.join();
    close(listenFd);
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

    const std::string longTag(128 + 16, 'a');
    const std::string overMaxXML = "<" + longTag + ">val</" + longTag + ">";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(overMaxXML.c_str(), static_cast<int>(overMaxXML.size()), longTag.c_str(), elemBuf, sizeof(elemBuf)),
        -1);

    const char* fault =
        "<s:Envelope><s:Body><s:Fault><faultcode>s:Client</faultcode>"
        "<detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_body_is_fault(fault, static_cast<int>(std::strlen(fault))), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_body_is_fault(soap, soapLen), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_body_is_fault(nullptr, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_body_is_fault(fault, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_fault_error_code(fault, static_cast<int>(std::strlen(fault))), 701);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_fault_error_code(soap, soapLen), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_fault_error_code(nullptr, 4), 0);
}

void testXMLHardeningCommentsQuotedGtCDATANestingAndLinearScan() {
    char buf[128] = {};
    const char* withComment = "<root><!-- <Track>fake</Track> --><Track>real</Track></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(withComment, static_cast<int>(std::strlen(withComment)), "Track", buf, sizeof(buf)), 4);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "real") == 0);

    const char* withQuotedGt = "<root><Track attr=\"a>b\" alt='c>d'>ok</Track></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(withQuotedGt, static_cast<int>(std::strlen(withQuotedGt)), "Track", buf, sizeof(buf)), 2);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "ok") == 0);

    const char* withCDATA = "<root><Track><![CDATA[a < b & <Track>c</Track>]]></Track></root>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(withCDATA, static_cast<int>(std::strlen(withCDATA)), "Track", buf, sizeof(buf)), 24);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "a < b & <Track>c</Track>") == 0);

    std::string deep;
    for (int i = 0; i < 65; ++i) deep += "<a>";
    deep += "<Track>x</Track>";
    for (int i = 0; i < 65; ++i) deep += "</a>";
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(deep.c_str(), static_cast<int>(deep.size()), "Track", buf, sizeof(buf)), -1);

    std::string unmatched;
    unmatched.reserve(60000);
    for (int i = 0; i < 4000; ++i) unmatched += "<z></z>";
    unmatched += "<Target>done</Target>";
    const auto t0 = std::chrono::steady_clock::now();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_upnp_xml_element(unmatched.c_str(), static_cast<int>(unmatched.size()), "Target", buf, sizeof(buf)), 4);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "done") == 0);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    QUANTAP_NATIVE_EXPECT(elapsedMs < 200);
}

} // namespace

int runUPnPBridgeXMLPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testNumericReferencesDecodeToUTF8();
    testMalformedNumericReferencesStayLiteral();
    testDeviceParseRendererUnescapesEntities();
    testDeviceParseRendererReadsRenderingControl();
    testSSDPBrowserStopPreservesReuse();
    testSSDPBrowserKeepsNotifyListenAfterSearch();
    testSSDPCopyUDNOrUSNFallsBackWhenDescriptionOmitsUDN();
    testSSDPBrowserByeByeInvokesCallback();
    testSSDPHostnameLocationFetchesFromSource();
    testSSDPAliveNotifyRetargetsByeByeHost();
    testXMLEscapeElementAndTagPrefixBoundaries();
    testXMLHardeningCommentsQuotedGtCDATANestingAndLinearScan();
    return quantap::native_test::failureCount() - start;
}
