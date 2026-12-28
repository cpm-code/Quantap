#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"
#include "UPnPControlBridge.h"
#include "UPnPBridge.h"
#include "UPnPDMRRendererInternal.hpp"
#include "QuantapPCMWord.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace {

void testDMRURISplitAndRendererLifecycle() {
    quantap_dmr::URIParts parts{};
    QUANTAP_NATIVE_EXPECT(quantap_dmr::splitURI("http://192.168.1.10:8080/stream.wav", &parts));
    QUANTAP_NATIVE_EXPECT(parts.host == "192.168.1.10");
    QUANTAP_NATIVE_EXPECT_EQ(parts.hasPort, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parts.port, 8080);
    QUANTAP_NATIVE_EXPECT(parts.path == "/stream.wav");

    quantap_dmr::URIParts noPort{};
    QUANTAP_NATIVE_EXPECT(quantap_dmr::splitURI("http://example.local/audio", &noPort));
    QUANTAP_NATIVE_EXPECT_EQ(noPort.hasPort, 0);
    quantap_dmr::URIParts httpsParts{};
    QUANTAP_NATIVE_EXPECT(quantap_dmr::splitURI("https://192.168.1.10/stream.wav", &httpsParts));
    QUANTAP_NATIVE_EXPECT(httpsParts.scheme == "https");
    QUANTAP_NATIVE_EXPECT(!quantap_dmr::splitURI("not-a-uri", &parts));

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* r = quantap_dmr_renderer_create(
        q, [](int32_t, const QuantapDMREvent*, void*) -> int32_t { return 0; }, nullptr);
    dispatch_release(q);
    QUANTAP_NATIVE_EXPECT(r != nullptr);
    if (r == nullptr) {
        return;
    }

    quantap_dmr_renderer_set_frame(r, 6, 1);
    quantap_dmr_renderer_set_output_device(r, 77);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_output_device(r), 77u);
    quantap_dmr_renderer_set_format_hint(r, 96000.0, 24, 2);
    double rate = 0;
    int32_t bits = 0;
    int32_t ch = 0;
    quantap_dmr_renderer_format_hint(r, &rate, &bits, &ch);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(ch, 2);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_bytes_received(r), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_state(r, 1), quantapDMRStateStopped);

    char uriBuf[16] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(r, uriBuf, sizeof(uriBuf)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(r, uriBuf, 0), 0);

    quantap_dmr_renderer_halt(r);
    quantap_dmr_renderer_destroy(r);
    quantap_dmr_renderer_destroy(nullptr);
}

void testHTTPServeHeadersPreludesAndServerState() {
    char buf[512] = {};
    const int32_t hLen = quantap_http_serve_header_write(
        buf,
        sizeof(buf),
        200,
        quantap_http_serve_reason(200),
        quantap_http_serve_xml_content_type(),
        12,
        1,
        "EXT: \r\n");
    QUANTAP_NATIVE_EXPECT(hLen > 0);
    std::string headerStr(buf, static_cast<size_t>(hLen));
    QUANTAP_NATIVE_EXPECT(headerStr.find("HTTP/1.1 200 OK\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(headerStr.find("Content-Length: 12\r\n") != std::string::npos);

    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(404), "Not Found") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(405), "Method Not Allowed") == 0);
    QUANTAP_NATIVE_EXPECT(std::strlen(quantap_http_serve_allow_header()) > 0);

    const int32_t p1 = quantap_http_serve_stream_prelude_write(buf, sizeof(buf), "audio/wav");
    QUANTAP_NATIVE_EXPECT(p1 > 0);
    const int32_t p2 = quantap_http_serve_stream_prelude_write_chunked(buf, sizeof(buf), "audio/L24");
    QUANTAP_NATIVE_EXPECT(p2 > 0);
    const int32_t ch = quantap_http_chunk_header_write(buf, sizeof(buf), 256);
    QUANTAP_NATIVE_EXPECT(ch > 0);
    QUANTAP_NATIVE_EXPECT(std::string(buf, static_cast<size_t>(ch)) == "100\r\n");

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.http", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* srv = quantap_pcmhttp_server_create(q);
    dispatch_release(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);
    quantap_pcmhttp_server_push_state(
        srv, 96000.0, 24, 2, 6, 8, 0, 1, 1, 0.25, "Track", "Artist", "http-get:*:audio/wav:*", "uuid:1", "Quantap", "CPM", 9123);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_connected_clients(srv), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_bytes_sent(srv), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_has_live(srv), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_needs_rearm(srv, 10.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_needs_rearm(srv, 10.0, 0), 1);
    char urlBuf[128] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(srv, "127.0.0.1", 0, urlBuf, sizeof(urlBuf)), 0);
    QUANTAP_NATIVE_EXPECT(std::string(urlBuf).find("9123") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(srv, "127.0.0.1", 1, urlBuf, sizeof(urlBuf)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(srv, "127.0.0.1", 2, urlBuf, sizeof(urlBuf)), 0);
    QUANTAP_NATIVE_EXPECT(std::string(urlBuf).find("description.xml") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(srv, "127.0.0.1", 0, urlBuf, 0), -1);
    quantap_pcmhttp_server_drop_live(srv);
    quantap_pcmhttp_server_destroy(srv);
    quantap_pcmhttp_server_destroy(nullptr);
}

std::string soapPost(const char* action, const std::string& body) {
    return std::string("POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"") + action +
           "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

std::string httpExchange(uint16_t port, const std::string& rawRequest) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    if (fd < 0) {
        return {};
    }
    timeval tv{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int rc = connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    QUANTAP_NATIVE_EXPECT_EQ(rc, 0);
    if (rc != 0) {
        close(fd);
        return {};
    }
    size_t sent = 0;
    while (sent < rawRequest.size()) {
        const ssize_t n = send(fd, rawRequest.data() + sent, rawRequest.size() - sent, 0);
        if (n <= 0) {
            break;
        }
        sent += static_cast<size_t>(n);
    }
    QUANTAP_NATIVE_EXPECT_EQ(sent, rawRequest.size());
    std::string response;
    char buf[4096];
    for (;;) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        response.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return response;
}

std::string httpResponseBody(const std::string& response) {
    const size_t sep = response.find("\r\n\r\n");
    return sep == std::string::npos ? std::string() : response.substr(sep + 4);
}

std::string extractSOAPAction(const char* headerPairs) {
    const char* raw = quantap_http_header_pairs_find(headerPairs, "soapaction");
    if (raw == nullptr) {
        return {};
    }
    std::string s(raw);
    if (const size_t hash = s.rfind('#'); hash != std::string::npos) {
        s = s.substr(hash + 1);
    }
    if (!s.empty() && s.back() == '"') {
        s.pop_back();
    }
    return s;
}

void testPCMHTTPServerHandleLoopbackRoutes() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.http-loopback", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* pcm = quantap_pcmhttp_server_create(q);
    QUANTAP_NATIVE_EXPECT(pcm != nullptr);
    quantap_pcmhttp_server_push_state(
        pcm, 96000.0, 24, 2, 6, 8, 0, 1, 1, 0.25, "Track", "Artist", "http-get:*:audio/wav:*", "uuid:1", "Quantap", "CPM", 0);

    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(tcp != nullptr);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t methodKind,
           const char*,
           const char* path,
           const char* headerPairs,
           const uint8_t* body,
           int32_t bodyLen,
           void* raw) {
            auto* server = static_cast<QuantapPCMHTTPServer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_pcmhttp_server_handle(
                server, methodKind, path, soapAction.c_str(), body, bodyLen, "http://127.0.0.1/stream.wav", "http://127.0.0.1", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        pcm);
    QUANTAP_NATIVE_EXPECT(port > 0);

    const std::string getDesc = httpExchange(port, "GET /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getDesc.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getDesc.find("<root") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getDesc.find("Quantap") != std::string::npos);

    const std::string headDesc = httpExchange(port, "HEAD /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(headDesc.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(httpResponseBody(headDesc).empty());

    const std::string getCD = httpExchange(port, "GET /ContentDirectory.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getCD.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getCD.find("Browse") != std::string::npos);

    const std::string getCM = httpExchange(port, "GET /ConnectionManager.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getCM.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getCM.find("GetProtocolInfo") != std::string::npos);

    const std::string postBrowse = httpExchange(
        port,
        "POST /ContentDirectory/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postBrowse.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("BrowseResponse") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("dc:title") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("Track") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("stream.wav") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("<NumberReturned>1</NumberReturned>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("id=&quot;1&quot;") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowse.find("parentID=&quot;0&quot;") != std::string::npos);

    const std::string browseMissing = "<ObjectID>9</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag>";
    const std::string postBrowseMissing = httpExchange(
        port, "POST /ContentDirectory/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\nContent-Length: " + std::to_string(browseMissing.size()) + "\r\n\r\n" + browseMissing);
    QUANTAP_NATIVE_EXPECT(postBrowseMissing.find("No such object") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowseMissing.find("stream.wav") == std::string::npos);
    const std::string browseMeta = "<ObjectID>0</ObjectID><BrowseFlag>BrowseMetadata</BrowseFlag>";
    const std::string postBrowseMeta = httpExchange(
        port, "POST /ContentDirectory/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\nContent-Length: " + std::to_string(browseMeta.size()) + "\r\n\r\n" + browseMeta);
    QUANTAP_NATIVE_EXPECT(postBrowseMeta.find("object.container") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postBrowseMeta.find("stream.wav") == std::string::npos);
    const std::string cmInfoMissing = httpExchange(port, "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetCurrentConnectionInfo\"\r\nContent-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(cmInfoMissing.find("500") != std::string::npos);
    const std::string cmInfoBody = "<ConnectionID>0</ConnectionID>";
    const std::string cmInfoOk = httpExchange(port, "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetCurrentConnectionInfo\"\r\nContent-Length: " + std::to_string(cmInfoBody.size()) + "\r\n\r\n" + cmInfoBody);
    QUANTAP_NATIVE_EXPECT(cmInfoOk.find("GetCurrentConnectionInfoResponse") != std::string::npos);

    const std::string postProto = httpExchange(
        port,
        "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetProtocolInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postProto.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postProto.find("GetProtocolInfoResponse") != std::string::npos);

    const std::string getMissing = httpExchange(port, "GET /unknown-route HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getMissing.find("404 Not Found") != std::string::npos);

    const std::string putBlocked = httpExchange(port, "PUT /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(putBlocked.find("405 Method Not Allowed") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(putBlocked.find("Allow:") != std::string::npos);

    const std::string postCDSCPD = httpExchange(
        port,
        "POST /ContentDirectory.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postCDSCPD.find("405 Method Not Allowed") != std::string::npos);

    QuantapHTTPTcpServer* emptyTcp = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(emptyTcp != nullptr);
    const uint16_t emptyPort = quantap_http_tcp_server_start(
        emptyTcp,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t methodKind,
           const char*,
           const char* path,
           const char* headerPairs,
           const uint8_t* body,
           int32_t bodyLen,
           void* raw) {
            auto* server = static_cast<QuantapPCMHTTPServer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_pcmhttp_server_handle(
                server, methodKind, path, soapAction.c_str(), body, bodyLen, "", "http://127.0.0.1", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        pcm);
    QUANTAP_NATIVE_EXPECT(emptyPort > 0);
    const std::string emptyBrowse = httpExchange(
        emptyPort,
        "POST /ContentDirectory/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(emptyBrowse.find("500") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptyBrowse.find("Action Failed") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptyBrowse.find("errorCode>501<") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptyBrowse.find("Invalid Action") == std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptyBrowse.find("127.0.0.1/stream.wav") == std::string::npos);
    const std::string emptySearch = httpExchange(
        emptyPort,
        "POST /ContentDirectory/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Search\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(emptySearch.find("500") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptySearch.find("errorCode>501<") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(emptySearch.find("Invalid Action") == std::string::npos);
    quantap_http_tcp_server_destroy(emptyTcp);

    quantap_http_tcp_server_destroy(tcp);
    quantap_pcmhttp_server_destroy(pcm);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

void testDMRPlayStopsWhenPullConnectFails() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pull-fail", DISPATCH_QUEUE_SERIAL);
    int32_t streamPort = 9;
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(tcp != nullptr);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t methodKind,
           const char*,
           const char* path,
           const char* headerPairs,
           const uint8_t* body,
           int32_t bodyLen,
           void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, soapAction.c_str(), body, bodyLen, "127.0.0.1", "http://127.0.0.1",
                "uuid:dmr-fail", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI =
        "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:9/stream.wav</CurrentURI>";
    const std::string postURI = httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI));
    QUANTAP_NATIVE_EXPECT(postURI.find("200 OK") != std::string::npos);
    const std::string postPlay = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"));
    QUANTAP_NATIVE_EXPECT(postPlay.find("200 OK") != std::string::npos);
    int stopped = 0;
    int sawPlaying = 0;
    for (int i = 0; i < 40; ++i) {
        const int state = quantap_dmr_renderer_state(dmr, 1);
        if (state == quantapDMRStatePlaying) {
            sawPlaying = 1;
        }
        if (state == quantapDMRStateStopped) {
            stopped = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(sawPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(stopped, 1);
    const std::string postTransport = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postTransport.find("STOPPED") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postTransport.find("ERROR_OCCURRED") != std::string::npos);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

void testDMRVolumeApplyUnityMuteAndHalf() {
    uint8_t unity[4] = {0x00, 0x40, 0x00, 0xC0};
    quantap_dmr::applyVolume(unity, sizeof(unity), 2, 100, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(unity, 2), 16384);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(unity + 2, 2), -16384);

    uint8_t half[4] = {0x00, 0x40, 0x00, 0xC0};
    quantap_dmr::applyVolume(half, sizeof(half), 2, 50, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(half, 2), 8192);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(half + 2, 2), -8192);

    uint8_t muted[4] = {0x00, 0x40, 0x00, 0xC0};
    quantap_dmr::applyVolume(muted, sizeof(muted), 2, 80, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(muted, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(muted + 2, 2), 0);

    uint8_t silent[2] = {0x00, 0x40};
    quantap_dmr::applyVolume(silent, sizeof(silent), 2, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(silent, 2), 0);

    uint8_t packed24[3] = {0x00, 0x00, 0x40};
    quantap_dmr::applyVolume(packed24, sizeof(packed24), 3, 50, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(packed24, 3), 0x200000);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::pcmBytesPerSample(24, 6, 2), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::pcmBytesPerSample(0, 8, 2), 4);
}

void testDMRPlayStopsWhenPullPeerCloses() {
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
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::thread peer([listenFd]() {
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        if (poll(&wait, 1, 2000) <= 0) {
            return;
        }
        const int client = accept(listenFd, nullptr, nullptr);
        if (client >= 0) {
            linger lingerOn{};
            lingerOn.l_onoff = 1;
            lingerOn.l_linger = 0;
            setsockopt(client, SOL_SOCKET, SO_LINGER, &lingerOn, sizeof(lingerOn));
            close(client);
        }
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-peer-close", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(tcp != nullptr);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t methodKind,
           const char*,
           const char* path,
           const char* headerPairs,
           const uint8_t* body,
           int32_t bodyLen,
           void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, soapAction.c_str(), body, bodyLen, "127.0.0.1", "http://127.0.0.1",
                "uuid:dmr-peer", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI = "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" +
                               std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    const std::string postURI =
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI));
    QUANTAP_NATIVE_EXPECT(postURI.find("200 OK") != std::string::npos);
    const std::string postPlay = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"));
    QUANTAP_NATIVE_EXPECT(postPlay.find("200 OK") != std::string::npos);
    int stopped = 0;
    for (int i = 0; i < 40; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStateStopped) {
            stopped = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(stopped, 1);
    const std::string postTransport = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postTransport.find("STOPPED") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postTransport.find("ERROR_OCCURRED") != std::string::npos);
    const std::string postPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postPosition.find("<RelTime>00:00:00</RelTime>") != std::string::npos);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

void testDMRRendererHandleLoopbackRoutes() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-loopback", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q, [](int32_t, const QuantapDMREvent*, void*) -> int32_t { return 0; }, nullptr);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);

    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(tcp != nullptr);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t methodKind,
           const char*,
           const char* path,
           const char* headerPairs,
           const uint8_t* body,
           int32_t bodyLen,
           void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, soapAction.c_str(), body, bodyLen, "127.0.0.1", "http://127.0.0.1", "uuid:dmr-1", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);

    const std::string getDesc = httpExchange(port, "GET /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getDesc.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getDesc.find("MediaRenderer") != std::string::npos);

    const std::string headDesc = httpExchange(port, "HEAD /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(headDesc.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(httpResponseBody(headDesc).empty());

    const std::string getAVT = httpExchange(port, "GET /AVTransport.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(getAVT.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(getAVT.find("SetAVTransportURI") != std::string::npos);

    const std::string postTransport = httpExchange(
        port,
        "POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postTransport.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postTransport.find("GetTransportInfoResponse") != std::string::npos);

    const std::string postPosition = httpExchange(
        port,
        "POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postPosition.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postPosition.find("GetPositionInfoResponse") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postPosition.find("<RelTime>00:00:00</RelTime>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postPosition.find("<Track>0</Track>") != std::string::npos);

    const std::string postStop = httpExchange(
        port,
        "POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#Stop\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postStop.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postStop.find("StopResponse") != std::string::npos);
    const std::string postTransportAfterStop = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postTransportAfterStop.find("STOPPED") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postTransportAfterStop.find("CurrentTransportStatus>OK<") != std::string::npos);

    const std::string postVol = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetVolume\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postVol.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postVol.find("GetVolumeResponse") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postVol.find("<CurrentVolume>100</CurrentVolume>") != std::string::npos);

    const std::string setVolBody =
        "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>40</DesiredVolume>";
    const std::string postSetVol = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#SetVolume\"\r\n"
        "Content-Length: " +
            std::to_string(setVolBody.size()) + "\r\n\r\n" + setVolBody);
    QUANTAP_NATIVE_EXPECT(postSetVol.find("200 OK") != std::string::npos);
    const std::string postVolAfter = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetVolume\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postVolAfter.find("<CurrentVolume>40</CurrentVolume>") != std::string::npos);

    const std::string badVolBody =
        "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>140</DesiredVolume>";
    const std::string postBadVol = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#SetVolume\"\r\n"
        "Content-Length: " +
            std::to_string(badVolBody.size()) + "\r\n\r\n" + badVolBody);
    QUANTAP_NATIVE_EXPECT(postBadVol.find("500") != std::string::npos);
    const std::string postVolKept = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetVolume\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postVolKept.find("<CurrentVolume>40</CurrentVolume>") != std::string::npos);

    const std::string badChannelBody =
        "<InstanceID>0</InstanceID><Channel>RF</Channel><DesiredVolume>10</DesiredVolume>";
    const std::string postBadChannel = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#SetVolume\"\r\n"
        "Content-Length: " +
            std::to_string(badChannelBody.size()) + "\r\n\r\n" + badChannelBody);
    QUANTAP_NATIVE_EXPECT(postBadChannel.find("500") != std::string::npos);
    const std::string postVolAfterChannel = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetVolume\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postVolAfterChannel.find("<CurrentVolume>40</CurrentVolume>") != std::string::npos);

    const std::string postSCPD = httpExchange(
        port,
        "POST /AVTransport.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postSCPD.find("405 Method Not Allowed") != std::string::npos);

    const std::string postMute = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetMute\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postMute.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postMute.find("GetMuteResponse") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postMute.find("<CurrentMute>0</CurrentMute>") != std::string::npos);

    const std::string setMuteBody =
        "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>1</DesiredMute>";
    const std::string postSetMute = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#SetMute\"\r\n"
        "Content-Length: " +
            std::to_string(setMuteBody.size()) + "\r\n\r\n" + setMuteBody);
    QUANTAP_NATIVE_EXPECT(postSetMute.find("200 OK") != std::string::npos);
    const std::string postMuteAfter = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetMute\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postMuteAfter.find("<CurrentMute>1</CurrentMute>") != std::string::npos);

    const std::string postMedia = httpExchange(
        port,
        soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetMediaInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postMedia.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postMedia.find("GetMediaInfoResponse") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postMedia.find("<NrTracks>0</NrTracks>") != std::string::npos);

    const std::string postSeek = httpExchange(
        port,
        soapPost(
            "urn:schemas-upnp-org:service:AVTransport:1#Seek",
            "<InstanceID>0</InstanceID><Unit>REL_TIME</Unit><Target>00:00:01</Target>"));
    QUANTAP_NATIVE_EXPECT(postSeek.find("500") != std::string::npos);

    const std::string postPauseStopped = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Pause", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postPauseStopped.find("500") != std::string::npos);
    const std::string postNext = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Next", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postNext.find("500") != std::string::npos);
    const std::string postPrev = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Previous", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postPrev.find("500") != std::string::npos);
    const std::string postCaps = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetDeviceCapabilities", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postCaps.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postCaps.find("<PlayMedia>NETWORK</PlayMedia>") != std::string::npos);
    const std::string postSettings = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportSettings", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postSettings.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postSettings.find("<PlayMode>NORMAL</PlayMode>") != std::string::npos);
    const std::string postActions = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetCurrentTransportActions", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postActions.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postActions.find("<Actions>Play,Stop</Actions>") != std::string::npos);

    const std::string postCM = httpExchange(
        port,
        "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetProtocolInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postCM.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postCM.find("GetProtocolInfoResponse") != std::string::npos);

    const std::string postCMInfo = httpExchange(
        port,
        "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetCurrentConnectionInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postCMInfo.find("500") != std::string::npos);
    const std::string cmInfoBody = "<ConnectionID>0</ConnectionID>";
    const std::string postCMInfoOk = httpExchange(
        port,
        "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetCurrentConnectionInfo\"\r\n"
        "Content-Length: " +
            std::to_string(cmInfoBody.size()) + "\r\n\r\n" + cmInfoBody);
    QUANTAP_NATIVE_EXPECT(postCMInfoOk.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postCMInfoOk.find("GetCurrentConnectionInfoResponse") != std::string::npos);

    const std::string postMissing = httpExchange(
        port,
        "POST /unknown HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postMissing.find("404 Not Found") != std::string::npos);

    const std::string putBlocked = httpExchange(port, "PUT /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(putBlocked.find("405 Method Not Allowed") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(putBlocked.find("Allow:") != std::string::npos);

    QuantapAVTransport* av = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(av != nullptr);
    const std::string control = "http://127.0.0.1:" + std::to_string(port) + "/AVTransport/control";
    quantap_av_transport_note(av, control.c_str(), "http://127.0.0.1/stream.wav", 44100.0, 16, 2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_av_transport_stop(av), 1);
    const std::string postAfterStop = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postAfterStop.find("STOPPED") != std::string::npos);
    quantap_av_transport_destroy(av);

    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(UPnPDMRAndHTTPServePolicyTests) {
    testDMRURISplitAndRendererLifecycle();
    testHTTPServeHeadersPreludesAndServerState();
    testPCMHTTPServerHandleLoopbackRoutes();
    testDMRRendererHandleLoopbackRoutes();
    testDMRVolumeApplyUnityMuteAndHalf();
    testDMRPlayStopsWhenPullConnectFails();
    testDMRPlayStopsWhenPullPeerCloses();
}
