#include "HTTPServeDoor.h"
#include "HTTPWireDoor.h"
#include "NativeTestAssert.hpp"
#include "UPnPControlDoor.h"
#include "UPnPDMRRendererInternal.hpp"

#include <arpa/inet.h>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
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
           const uint8_t*,
           int32_t,
           void* raw) {
            auto* server = static_cast<QuantapPCMHTTPServer*>(raw);
            const std::string soapAction = extractSOAPAction(headerPairs);
            quantap_pcmhttp_server_handle(
                server, methodKind, path, soapAction.c_str(), "http://127.0.0.1/stream.wav", "http://127.0.0.1", conn);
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

    quantap_http_tcp_server_destroy(tcp);
    quantap_pcmhttp_server_destroy(pcm);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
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

    const std::string postStop = httpExchange(
        port,
        "POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#Stop\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postStop.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postStop.find("StopResponse") != std::string::npos);

    const std::string postVol = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetVolume\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postVol.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postVol.find("GetVolumeResponse") != std::string::npos);

    const std::string postMute = httpExchange(
        port,
        "POST /RenderingControl/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetMute\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postMute.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postMute.find("GetMuteResponse") != std::string::npos);

    const std::string postCM = httpExchange(
        port,
        "POST /ConnectionManager/control HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "SOAPACTION: \"urn:schemas-upnp-org:service:ConnectionManager:1#GetProtocolInfo\"\r\n"
        "Content-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postCM.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(postCM.find("GetProtocolInfoResponse") != std::string::npos);

    const std::string postMissing = httpExchange(
        port,
        "POST /unknown HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(postMissing.find("404 Not Found") != std::string::npos);

    const std::string putBlocked = httpExchange(port, "PUT /description.xml HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QUANTAP_NATIVE_EXPECT(putBlocked.find("405 Method Not Allowed") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(putBlocked.find("Allow:") != std::string::npos);

    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(UPnPDMRAndHTTPServePolicyTests) {
    testDMRURISplitAndRendererLifecycle();
    testHTTPServeHeadersPreludesAndServerState();
    testPCMHTTPServerHandleLoopbackRoutes();
    testDMRRendererHandleLoopbackRoutes();
}
