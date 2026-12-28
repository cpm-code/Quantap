#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"
#include "UPnPControlBridge.h"
#include "UPnPDMRRendererInternal.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <dispatch/dispatch.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

int admittedPort(const char* uri) {
    quantap_dmr::URIParts parts;
    QUANTAP_NATIVE_EXPECT(quantap_dmr::splitURI(uri, &parts));
    int port = 0;
    if (quantap_dmr_stream_uri_endpoint_port(parts.hasPort, static_cast<int>(parts.port), &port) == 0) return -1;
    return port;
}

void testRendererURIReportsWrittenBytesAndOverflow() {
    QuantapDMRRenderer* renderer = quantap_dmr_renderer_create(nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(renderer != nullptr);
    if (renderer == nullptr) return;
    char empty[8]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(renderer, empty, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(empty[0], '\0');
    renderer->state->hasURI = true;
    renderer->state->uri = "http://10.0.0.8/stream.wav";
    char fit[64]{};
    const int32_t wrote = quantap_dmr_renderer_uri(renderer, fit, static_cast<int32_t>(sizeof fit));
    QUANTAP_NATIVE_EXPECT_EQ(wrote, static_cast<int32_t>(renderer->state->uri.size()));
    QUANTAP_NATIVE_EXPECT(std::strcmp(fit, renderer->state->uri.c_str()) == 0);
    char shortBuf[4]{};
    shortBuf[0] = 'x';
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(renderer, shortBuf, 4), -1);
    QUANTAP_NATIVE_EXPECT_EQ(shortBuf[3], '\0');
    QUANTAP_NATIVE_EXPECT(std::strncmp(shortBuf, "htt", 3) == 0);
    quantap_dmr_renderer_destroy(renderer);
}

void testPortMustBeWholeDecimalToken() {
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://192.168.1.5:8080/stream.wav"), 8080);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://[fe80::1]:8080/stream.wav"), 8080);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://u:p@10.0.0.1:65535/stream.wav"), 65535);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://192.168.1.5/stream.wav"), 80);
    for (const char* uri : {
             "http://192.168.1.5:4294975488/stream.wav",
             "http://[fe80::1]:4294975488/stream.wav",
             "http://192.168.1.5:80abc/stream.wav",
             "http://192.168.1.5:-80/stream.wav",
             "http://192.168.1.5:+80/stream.wav",
             "http://192.168.1.5:65536/stream.wav",
         }) {
        QUANTAP_NATIVE_EXPECT_EQ(admittedPort(uri), -1);
    }
}

std::string soapPost(const char* action, const std::string& body) {
    return std::string("POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"") + action +
           "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

std::string httpExchange(uint16_t port, const std::string& rawRequest) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    if (fd < 0) return {};
    timeval tv{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return {};
    }
    size_t sent = 0;
    while (sent < rawRequest.size()) {
        const ssize_t n = send(fd, rawRequest.data() + sent, rawRequest.size() - sent, 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
    std::string response;
    char buf[4096];
    for (;;) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        response.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    return response;
}

std::string extractSOAPAction(const char* headerPairs) {
    const char* raw = quantap_http_header_pairs_find(headerPairs, "soapaction");
    if (raw == nullptr) return {};
    std::string s(raw);
    if (const size_t hash = s.rfind('#'); hash != std::string::npos) s = s.substr(hash + 1);
    if (!s.empty() && s.back() == '"') s.pop_back();
    return s;
}

std::vector<uint8_t> shortWAV() {
    std::vector<uint8_t> wav = {
        'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
        16, 0, 0, 0, 1, 0, 2, 0, 0x80, 0xbb, 0, 0, 0, 0xee, 0x02, 0,
        4, 0, 16, 0, 'd', 'a', 't', 'a', 4, 0, 0, 0, 0, 0, 0, 0};
    return wav;
}

void testDMRPauseAndPlayDuringTransitioningKeepsOnePull() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 4) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::atomic<int> stopPeer{0};
    std::atomic<int> sendBody{0};
    std::atomic<int> accepts{0};
    std::thread peer([listenFd, &stopPeer, &sendBody, &accepts]() {
        const std::vector<uint8_t> wav = shortWAV();
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            pollfd wait{};
            wait.fd = listenFd;
            wait.events = POLLIN;
            if (poll(&wait, 1, 100) <= 0) continue;
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) continue;
            accepts.fetch_add(1, std::memory_order_acq_rel);
            char req[1024];
            std::string head;
            while (head.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = recv(client, req, sizeof(req), 0);
                if (n <= 0) break;
                head.append(req, static_cast<size_t>(n));
            }
            const char kHead[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\n\r\n";
            (void)send(client, kHead, sizeof(kHead) - 1, 0);
            while (sendBody.load(std::memory_order_acquire) == 0 && stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            (void)send(client, wav.data(), wav.size(), 0);
            while (stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            close(client);
        }
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-transition", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) return *static_cast<int32_t*>(ctx);
            if (kind == quantapDMREventReset) return 4;
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp, 0,
        [](QuantapHTTPTcpConnection* conn, int32_t methodKind, const char*, const char* path, const char* headerPairs,
           const uint8_t* body, int32_t bodyLen, void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, extractSOAPAction(headerPairs).c_str(), body, bodyLen, "127.0.0.1",
                "http://127.0.0.1", "uuid:dmr-transition", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr, dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI =
        "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI)).find("200 OK") !=
        std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int transitioning = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStateTransitioning &&
            accepts.load(std::memory_order_acquire) == 1) {
            transitioning = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(transitioning, 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetCurrentTransportActions", "<InstanceID>0</InstanceID>"))
            .find("<Actions>Pause,Stop</Actions>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(accepts.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Pause", "<InstanceID>0</InstanceID>"))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"))
            .find("PAUSED_PLAYBACK") != std::string::npos);
    sendBody.store(1, std::memory_order_release);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int playing = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStatePlaying) {
            playing = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(playing, 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(accepts.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Stop", "<InstanceID>0</InstanceID>"))
            .find("200 OK") != std::string::npos);
    stopPeer.store(1, std::memory_order_release);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

void testDMRSetURIDuringTransitioningEmitsStop() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 2) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::atomic<int> stopPeer{0};
    std::atomic<int> accepts{0};
    std::thread peer([listenFd, &stopPeer, &accepts]() {
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            pollfd wait{};
            wait.fd = listenFd;
            wait.events = POLLIN;
            if (poll(&wait, 1, 100) <= 0) continue;
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) continue;
            accepts.fetch_add(1, std::memory_order_acq_rel);
            char req[1024];
            std::string head;
            while (head.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = recv(client, req, sizeof(req), 0);
                if (n <= 0) break;
                head.append(req, static_cast<size_t>(n));
            }
            const char kHead[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\n\r\n";
            (void)send(client, kHead, sizeof(kHead) - 1, 0);
            while (stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            close(client);
        }
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-seturi-stop", DISPATCH_QUEUE_SERIAL);
    struct StopCtx {
        int32_t streamPort = 0;
        std::atomic<int> stops{0};
    } ctx;
    ctx.streamPort = streamPort;
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* raw) -> int32_t {
            auto* ctx = static_cast<StopCtx*>(raw);
            if (kind == quantapDMREventStreamPort) return ctx->streamPort;
            if (kind == quantapDMREventReset) return 4;
            if (kind == quantapDMREventStop) ctx->stops.fetch_add(1, std::memory_order_acq_rel);
            return 0;
        },
        &ctx);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp, 0,
        [](QuantapHTTPTcpConnection* conn, int32_t methodKind, const char*, const char* path, const char* headerPairs,
           const uint8_t* body, int32_t bodyLen, void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, extractSOAPAction(headerPairs).c_str(), body, bodyLen, "127.0.0.1",
                "http://127.0.0.1", "uuid:dmr-seturi-stop", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr, dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI =
        "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI)).find("200 OK") !=
        std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int transitioning = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStateTransitioning &&
            accepts.load(std::memory_order_acquire) == 1) {
            transitioning = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(transitioning, 1);
    const int stopsBefore = ctx.stops.load(std::memory_order_acquire);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI)).find("200 OK") !=
        std::string::npos);
    dispatch_sync_f(q, nullptr, [](void*) {});
    QUANTAP_NATIVE_EXPECT(ctx.stops.load(std::memory_order_acquire) > stopsBefore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_state(dmr, 1), quantapDMRStateStopped);
    stopPeer.store(1, std::memory_order_release);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

struct PullEndCase {
    const char* name;
    const char* extraHeaders;
    int bodyBytes;
    int wantOk;
    const char* contentType;
};

void testDMRPullEndStatus(const PullEndCase& c) {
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
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::thread peer([listenFd, c]() {
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        if (poll(&wait, 1, 2000) <= 0) return;
        const int client = accept(listenFd, nullptr, nullptr);
        if (client < 0) return;
        char req[1024];
        std::string head;
        while (head.find("\r\n\r\n") == std::string::npos) {
            const ssize_t n = recv(client, req, sizeof(req), 0);
            if (n <= 0) break;
            head.append(req, static_cast<size_t>(n));
        }
        std::string reply = "HTTP/1.1 200 OK\r\n";
        if (c.contentType != nullptr) {
            reply += "Content-Type: ";
            reply += c.contentType;
            reply += "\r\n";
        }
        reply += c.extraHeaders;
        reply += "Connection: close\r\n\r\n";
        (void)send(client, reply.data(), reply.size(), 0);
        if (c.bodyBytes > 0) {
            std::vector<uint8_t> body(static_cast<size_t>(c.bodyBytes), 0);
            (void)send(client, body.data(), body.size(), 0);
        }
        close(client);
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pull-end", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) return *static_cast<int32_t*>(ctx);
            if (kind == quantapDMREventReset) return 4;
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
    const uint16_t port = quantap_http_tcp_server_start(
        tcp, 0,
        [](QuantapHTTPTcpConnection* conn, int32_t methodKind, const char*, const char* path, const char* headerPairs,
           const uint8_t* body, int32_t bodyLen, void* raw) {
            auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
            quantap_dmr_renderer_handle(
                renderer, methodKind, path, extractSOAPAction(headerPairs).c_str(), body, bodyLen, "127.0.0.1",
                "http://127.0.0.1", "uuid:dmr-pull-end", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr, dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI =
        "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI)).find("200 OK") !=
        std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int stopped = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStateStopped) {
            stopped = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(stopped, 1);
    const std::string transport = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(transport.find("STOPPED") != std::string::npos);
    if (c.wantOk != 0) {
        QUANTAP_NATIVE_EXPECT(transport.find("CurrentTransportStatus>OK<") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(transport.find("ERROR_OCCURRED") == std::string::npos);
    } else {
        QUANTAP_NATIVE_EXPECT(transport.find("ERROR_OCCURRED") != std::string::npos);
    }
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

void testDMRNonChunkedPullEndIsCleanWhenTheBodyFinished() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::headerContentLength("HTTP/1.1 200 OK\r\nContent-Length: 16\r\n"), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::headerContentLength("HTTP/1.1 200 OK\r\n"), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::headerContentLength("HTTP/1.1 200 OK\r\nContent-Length: 16x\r\n"), -2);
    const PullEndCase cases[] = {
        {"live-close", "", 32, 1, "audio/wav"},
        {"length-complete", "Content-Length: 32\r\n", 32, 1, "audio/wav"},
        {"length-short", "Content-Length: 32\r\n", 8, 0, "audio/wav"},
        {"headers-only", "", 0, 0, "audio/wav"},
        {"bad-length", "Content-Length: 32x\r\n", 32, 0, "audio/wav"},
        {"missing-type-raw", "", 32, 1, nullptr},
        {"lpcm-type", "", 32, 1, "audio/L16;rate=48000;channels=2"},
        {"html-type", "", 32, 0, "text/html"},
        {"xml-type", "", 32, 0, "application/xml"},
    };
    for (const PullEndCase& c : cases) {
        testDMRPullEndStatus(c);
    }
}

void testDMRStopPullCancelsInFlightConnectImmediately() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 4) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pull-cancel", DISPATCH_QUEUE_SERIAL);
    auto state = std::make_shared<QuantapDMRState>();
    dispatch_retain(q);
    state->queue = q;
    state->eventFn = [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
        if (kind == quantapDMREventStreamPort) return *static_cast<int32_t*>(ctx);
        if (kind == quantapDMREventReset) return 4;
        return 0;
    };
    state->ctx = &streamPort;

    const std::string uri = "http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::startPull(state, uri, "127.0.0.1"), 0);
    {
        std::lock_guard<std::mutex> guard(state->lock);
        QUANTAP_NATIVE_EXPECT(state->pull != nullptr);
    }
    quantap_dmr::stopPull(state.get());
    {
        std::lock_guard<std::mutex> guard(state->lock);
        QUANTAP_NATIVE_EXPECT(state->pull == nullptr);
    }
    // Rapid overlap of startPull + stopPull must never leave a stale pull registered.
    for (int i = 0; i < 6; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::startPull(state, uri, "127.0.0.1"), 0);
        quantap_dmr::stopPull(state.get());
    }
    dispatch_sync_f(q, nullptr, [](void*) {});
    {
        std::lock_guard<std::mutex> guard(state->lock);
        QUANTAP_NATIVE_EXPECT(state->pull == nullptr);
    }
    state->alive.store(false, std::memory_order_release);
    quantap_dmr::stopPull(state.get());
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    close(listenFd);
}

void testDMRURICanonicalizesLoopbackAndRejectsNonIPv4Hosts() {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 4) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-uri-canon", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) return *static_cast<int32_t*>(ctx);
            if (kind == quantapDMREventReset) return 4;
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);

    quantap_dmr::URIParts parts;
    std::string path;
    int checkedPort = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr::uriCheck(
            dmr->state.get(), "http://localhost:" + std::to_string(streamPort) + "/stream.wav", "192.168.1.2", &parts,
            &path, &checkedPort),
        0);
    QUANTAP_NATIVE_EXPECT(parts.host == "127.0.0.1");
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dmr::uriCheck(
            dmr->state.get(), "http://[::1]:" + std::to_string(streamPort) + "/stream.wav", "192.168.1.2", &parts,
            &path, &checkedPort),
        0);
    QUANTAP_NATIVE_EXPECT(parts.host == "127.0.0.1");

    char localHost[256]{};
    if (gethostname(localHost, sizeof(localHost)) == 0 && localHost[0] != '\0') {
        localHost[sizeof(localHost) - 1] = '\0';
        const std::string hostURI =
            "http://" + std::string(localHost) + ":" + std::to_string(streamPort) + "/stream.wav";
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr::uriCheck(dmr->state.get(), hostURI, "192.168.1.2", &parts, &path, &checkedPort), 0);
        QUANTAP_NATIVE_EXPECT(parts.host == "127.0.0.1");

        const std::string foreignURI =
            "http://other-host.local:" + std::to_string(streamPort) + "/stream.wav";
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dmr::uriCheck(dmr->state.get(), foreignURI, "192.168.1.2", &parts, &path, &checkedPort), 1);

        QuantapHTTPTcpServer* tcp = quantap_http_tcp_server_create(q);
        const uint16_t port = quantap_http_tcp_server_start(
            tcp, 0,
            [](QuantapHTTPTcpConnection* conn, int32_t methodKind, const char*, const char* reqPath,
               const char* headerPairs, const uint8_t* body, int32_t bodyLen, void* raw) {
                auto* renderer = static_cast<QuantapDMRRenderer*>(raw);
                quantap_dmr_renderer_handle(
                    renderer, methodKind, reqPath, extractSOAPAction(headerPairs).c_str(), body, bodyLen, "192.168.1.2",
                    "http://192.168.1.2", "uuid:dmr-uri-canon", conn);
                quantap_http_tcp_connection_release(conn);
            },
            nullptr, dmr);
        QUANTAP_NATIVE_EXPECT(port > 0);
        const std::string badSetURI = "<InstanceID>0</InstanceID><CurrentURI>" + foreignURI + "</CurrentURI>";
        const std::string badResp = httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", badSetURI));
        QUANTAP_NATIVE_EXPECT(badResp.find("200 OK") == std::string::npos);
        QUANTAP_NATIVE_EXPECT(badResp.find("716") != std::string::npos);

        const std::string localHostSetURI = "<InstanceID>0</InstanceID><CurrentURI>" + hostURI + "</CurrentURI>";
        QUANTAP_NATIVE_EXPECT(
            httpExchange(
                port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", localHostSetURI))
                .find("200 OK") != std::string::npos);

        const std::string localhostSetURI = "<InstanceID>0</InstanceID><CurrentURI>http://localhost:" +
                                            std::to_string(streamPort) + "/stream.wav</CurrentURI>";
        QUANTAP_NATIVE_EXPECT(
            httpExchange(
                port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", localhostSetURI))
                .find("200 OK") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(
            httpExchange(
                port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play",
                               "<InstanceID>0</InstanceID><Speed>1</Speed>"))
                .find("200 OK") != std::string::npos);
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        QUANTAP_NATIVE_EXPECT(poll(&wait, 1, 2000) > 0);
        const int accepted = accept(listenFd, nullptr, nullptr);
        if (accepted >= 0) close(accepted);
        QUANTAP_NATIVE_EXPECT(
            httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Stop", "<InstanceID>0</InstanceID>"))
                .find("200 OK") != std::string::npos);
        quantap_http_tcp_server_destroy(tcp);
    }

    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    close(listenFd);
}

void testDMRStaleFailPullDoesNotTearDownActivePull() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-stale-fail", DISPATCH_QUEUE_SERIAL);
    std::atomic<int> stops{0};
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* raw) -> int32_t {
            if (kind == quantapDMREventStop) static_cast<std::atomic<int>*>(raw)->fetch_add(1, std::memory_order_acq_rel);
            return 0;
        },
        &stops);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    if (dmr == nullptr) {
        dispatch_release(q);
        return;
    }
    QuantapDMRState* r = dmr->state.get();
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->generation = 5;
        r->state = quantapDMRStatePlaying;
        r->publishedState.store(quantapDMRStatePlaying, std::memory_order_release);
        r->transportOk.store(1, std::memory_order_release);
        r->headerReady = true;
        r->bytesReceived = 128;
        r->publishedBytes.store(128, std::memory_order_release);
    }

    quantap_dmr::failPull(r, 4, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(r->publishedState.load(std::memory_order_acquire), quantapDMRStatePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(r->transportOk.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(r->publishedBytes.load(std::memory_order_acquire), static_cast<int64_t>(128));
    QUANTAP_NATIVE_EXPECT_EQ(stops.load(std::memory_order_acquire), 0);

    quantap_dmr::failPull(r, 5, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(r->publishedState.load(std::memory_order_acquire), quantapDMRStateStopped);
    QUANTAP_NATIVE_EXPECT_EQ(r->transportOk.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(r->publishedBytes.load(std::memory_order_acquire), static_cast<int64_t>(0));
    QUANTAP_NATIVE_EXPECT_EQ(stops.load(std::memory_order_acquire), 1);

    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

void testDMRHeaderTimeoutCallsFailPull() {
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
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::atomic<int> stopPeer{0};
    std::thread peer([listenFd, &stopPeer]() {
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        if (poll(&wait, 1, 2000) <= 0) return;
        const int client = accept(listenFd, nullptr, nullptr);
        if (client < 0) return;
        char req[1024];
        (void)recv(client, req, sizeof(req), 0);
        // Hold the socket open without sending response headers.
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        close(client);
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-header-timeout", DISPATCH_QUEUE_SERIAL);
    struct TimeoutCtx {
        int32_t streamPort = 0;
        std::atomic<int> stops{0};
    } ctx;
    ctx.streamPort = streamPort;
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* raw) -> int32_t {
            auto* c = static_cast<TimeoutCtx*>(raw);
            if (kind == quantapDMREventStreamPort) return c->streamPort;
            if (kind == quantapDMREventReset) return 4;
            if (kind == quantapDMREventStop) c->stops.fetch_add(1, std::memory_order_acq_rel);
            return 0;
        },
        &ctx);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    dmr->state->headerTimeoutNs.store(150LL * 1000 * 1000, std::memory_order_release);

    const std::string uri = "http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::startPull(dmr->state, uri, "127.0.0.1"), 0);

    bool timedOut = false;
    for (int i = 0; i < 80; ++i) {
        if (ctx.stops.load(std::memory_order_acquire) > 0 &&
            dmr->state->publishedState.load(std::memory_order_acquire) == quantapDMRStateStopped &&
            dmr->state->transportOk.load(std::memory_order_acquire) == 0) {
            timedOut = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT(timedOut);

    stopPeer.store(1, std::memory_order_release);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(UPnPDMRRendererURIPolicyTests) {
    testRendererURIReportsWrittenBytesAndOverflow();
    testPortMustBeWholeDecimalToken();
    testDMRPauseAndPlayDuringTransitioningKeepsOnePull();
    testDMRSetURIDuringTransitioningEmitsStop();
    testDMRNonChunkedPullEndIsCleanWhenTheBodyFinished();
    testDMRStopPullCancelsInFlightConnectImmediately();
    testDMRURICanonicalizesLoopbackAndRejectsNonIPv4Hosts();
    testDMRStaleFailPullDoesNotTearDownActivePull();
    testDMRHeaderTimeoutCallsFailPull();
}
