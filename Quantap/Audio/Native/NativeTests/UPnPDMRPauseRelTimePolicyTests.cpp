#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"
#include "UPnPControlBridge.h"
#include "UPnPDMRRendererInternal.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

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

void appendU16(std::vector<uint8_t>* out, uint16_t value) {
    out->push_back(static_cast<uint8_t>(value));
    out->push_back(static_cast<uint8_t>(value >> 8));
}

void appendU32(std::vector<uint8_t>* out, uint32_t value) {
    out->push_back(static_cast<uint8_t>(value));
    out->push_back(static_cast<uint8_t>(value >> 8));
    out->push_back(static_cast<uint8_t>(value >> 16));
    out->push_back(static_cast<uint8_t>(value >> 24));
}

std::vector<uint8_t> wav48kStereo16OneSecond() {
    constexpr uint32_t kFrames = 48000;
    constexpr uint32_t kDataBytes = kFrames * 4;
    std::vector<uint8_t> wav;
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    appendU32(&wav, 36 + kDataBytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    appendU32(&wav, 16);
    appendU16(&wav, 1);
    appendU16(&wav, 2);
    appendU32(&wav, 48000);
    appendU32(&wav, 48000 * 4);
    appendU16(&wav, 4);
    appendU16(&wav, 16);
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    appendU32(&wav, kDataBytes);
    wav.resize(wav.size() + kDataBytes, 0);
    return wav;
}

void testDMRPauseResumeKeepsPullAndReportsRelTime() {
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
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 2) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::atomic<int> stopPeer{0};
    std::atomic<int> accepts{0};
    std::thread peer([listenFd, &stopPeer, &accepts]() {
        const std::vector<uint8_t> wav = wav48kStereo16OneSecond();
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            pollfd wait{};
            wait.fd = listenFd;
            wait.events = POLLIN;
            if (poll(&wait, 1, 100) <= 0) {
                continue;
            }
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            accepts.fetch_add(1, std::memory_order_acq_rel);
            char req[1024];
            std::string head;
            while (head.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = recv(client, req, sizeof(req), 0);
                if (n <= 0) {
                    break;
                }
                head.append(req, static_cast<size_t>(n));
            }
            const char kHead[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\n\r\n";
            (void)send(client, kHead, sizeof(kHead) - 1, 0);
            size_t sent = 0;
            while (sent < wav.size()) {
                const ssize_t n = send(client, wav.data() + sent, wav.size() - sent, 0);
                if (n <= 0) {
                    break;
                }
                sent += static_cast<size_t>(n);
            }
            while (stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            close(client);
        }
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pause", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            if (kind == quantapDMREventReset) {
                return 4;
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    quantap_dmr_renderer_set_format_hint(dmr, 48000.0, 16, 2);
    quantap_dmr_renderer_set_frame(dmr, 4, 1);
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
                "uuid:dmr-pause", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI = "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" +
                               std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int gotBytes = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_bytes_received(dmr) >= 192000) {
            gotBytes = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(gotBytes, 1);
    const std::string postPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postPosition.find("<RelTime>00:00:01</RelTime>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Pause", "<InstanceID>0</InstanceID>"))
            .find("200 OK") != std::string::npos);
    const std::string paused = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(paused.find("PAUSED_PLAYBACK") != std::string::npos);
    const std::string pausedPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(pausedPosition.find("<RelTime>00:00:01</RelTime>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    const std::string resumed = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(resumed.find("PLAYING") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(accepts.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Stop", "<InstanceID>0</InstanceID>"))
            .find("200 OK") != std::string::npos);
    const std::string stopped = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(stopped.find("STOPPED") != std::string::npos);
    stopPeer.store(1, std::memory_order_release);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

} // namespace

void testDMRPauseHoldsLaterPCMUntilPlay() {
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
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 2) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::atomic<int> stopPeer{0};
    std::atomic<int> sendSecond{0};
    std::atomic<int> accepts{0};
    std::thread peer([listenFd, &stopPeer, &sendSecond, &accepts]() {
        const std::vector<uint8_t> wav = wav48kStereo16OneSecond();
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            pollfd wait{};
            wait.fd = listenFd;
            wait.events = POLLIN;
            if (poll(&wait, 1, 100) <= 0) {
                continue;
            }
            const int client = accept(listenFd, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            accepts.fetch_add(1, std::memory_order_acq_rel);
            char req[1024];
            std::string head;
            while (head.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = recv(client, req, sizeof(req), 0);
                if (n <= 0) {
                    break;
                }
                head.append(req, static_cast<size_t>(n));
            }
            const char kHead[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\n\r\n";
            (void)send(client, kHead, sizeof(kHead) - 1, 0);
            size_t sent = 0;
            while (sent < wav.size()) {
                const ssize_t n = send(client, wav.data() + sent, wav.size() - sent, 0);
                if (n <= 0) {
                    break;
                }
                sent += static_cast<size_t>(n);
            }
            while (sendSecond.load(std::memory_order_acquire) == 0 &&
                   stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            const uint8_t* pcm = wav.data() + 44;
            const size_t pcmLen = wav.size() - 44;
            sent = 0;
            while (sent < pcmLen && stopPeer.load(std::memory_order_acquire) == 0) {
                const ssize_t n = send(client, pcm + sent, pcmLen - sent, 0);
                if (n <= 0) {
                    break;
                }
                sent += static_cast<size_t>(n);
            }
            while (stopPeer.load(std::memory_order_acquire) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            close(client);
        }
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pause-hold", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            if (kind == quantapDMREventReset) {
                return 4;
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    quantap_dmr_renderer_set_format_hint(dmr, 48000.0, 16, 2);
    quantap_dmr_renderer_set_frame(dmr, 4, 1);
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
                "uuid:dmr-pause-hold", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI = "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" +
                               std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int gotBytes = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_bytes_received(dmr) >= 192000) {
            gotBytes = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(gotBytes, 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Pause", "<InstanceID>0</InstanceID>"))
            .find("200 OK") != std::string::npos);
    sendSecond.store(1, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const std::string pausedPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(pausedPosition.find("<RelTime>00:00:01</RelTime>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int resumedBytes = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_bytes_received(dmr) >= 384000) {
            resumedBytes = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(resumedBytes, 1);
    const std::string resumedPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(resumedPosition.find("<RelTime>00:00:02</RelTime>") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(accepts.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI))
            .find("200 OK") != std::string::npos);
    const std::string afterURI = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(afterURI.find("STOPPED") != std::string::npos);
    const std::string afterURIPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(afterURIPosition.find("<RelTime>00:00:00</RelTime>") != std::string::npos);
    stopPeer.store(1, std::memory_order_release);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

void testDMRLPCMContentTypeRateOverridesHint() {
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
    std::atomic<int> stopPeer{0};
    std::thread peer([listenFd, &stopPeer]() {
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        if (poll(&wait, 1, 2000) <= 0) {
            return;
        }
        const int client = accept(listenFd, nullptr, nullptr);
        if (client < 0) {
            return;
        }
        char req[1024];
        std::string head;
        while (head.find("\r\n\r\n") == std::string::npos) {
            const ssize_t n = recv(client, req, sizeof(req), 0);
            if (n <= 0) {
                break;
            }
            head.append(req, static_cast<size_t>(n));
        }
        const char kHead[] =
            "HTTP/1.1 200 OK\r\nContent-Type: audio/L16;rate=48000;channels=2\r\nConnection: close\r\n\r\n";
        (void)send(client, kHead, sizeof(kHead) - 1, 0);
        std::vector<uint8_t> pcm(192000, 0);
        size_t sent = 0;
        while (sent < pcm.size()) {
            const ssize_t n = send(client, pcm.data() + sent, pcm.size() - sent, 0);
            if (n <= 0) {
                break;
            }
            sent += static_cast<size_t>(n);
        }
        while (stopPeer.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        close(client);
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-lpcm", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            if (kind == quantapDMREventReset) {
                return 4;
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    quantap_dmr_renderer_set_format_hint(dmr, 96000.0, 16, 2);
    quantap_dmr_renderer_set_frame(dmr, 4, 1);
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
                "uuid:dmr-lpcm", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI = "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" +
                               std::to_string(streamPort) + "/stream.lpcm</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int gotBytes = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_bytes_received(dmr) >= 192000) {
            gotBytes = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(gotBytes, 1);
    const std::string postPosition = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetPositionInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(postPosition.find("<RelTime>00:00:01</RelTime>") != std::string::npos);
    stopPeer.store(1, std::memory_order_release);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

void testDMRChunkedTerminatorStopsCleanly() {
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
        if (client < 0) {
            return;
        }
        char req[1024];
        std::string head;
        while (head.find("\r\n\r\n") == std::string::npos) {
            const ssize_t n = recv(client, req, sizeof(req), 0);
            if (n <= 0) {
                break;
            }
            head.append(req, static_cast<size_t>(n));
        }
        const std::vector<uint8_t> wav = wav48kStereo16OneSecond();
        const char kHead[] =
            "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
        (void)send(client, kHead, sizeof(kHead) - 1, 0);
        char sizeLine[32];
        const int sizeLen = std::snprintf(sizeLine, sizeof(sizeLine), "%zx\r\n", wav.size());
        (void)send(client, sizeLine, static_cast<size_t>(sizeLen), 0);
        size_t sent = 0;
        while (sent < wav.size()) {
            const ssize_t n = send(client, wav.data() + sent, wav.size() - sent, 0);
            if (n <= 0) {
                break;
            }
            sent += static_cast<size_t>(n);
        }
        const char kEnd[] = "\r\n0\r\n\r\n";
        (void)send(client, kEnd, sizeof(kEnd) - 1, 0);
        close(client);
    });

    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-chunked", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* ctx) -> int32_t {
            if (kind == quantapDMREventStreamPort) {
                return *static_cast<int32_t*>(ctx);
            }
            if (kind == quantapDMREventReset) {
                return 4;
            }
            return 0;
        },
        &streamPort);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    quantap_dmr_renderer_set_format_hint(dmr, 48000.0, 16, 2);
    quantap_dmr_renderer_set_frame(dmr, 4, 1);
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
                "uuid:dmr-chunked", conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        dmr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    const std::string setURI = "<InstanceID>0</InstanceID><CurrentURI>http://127.0.0.1:" +
                               std::to_string(streamPort) + "/stream.wav</CurrentURI>";
    QUANTAP_NATIVE_EXPECT(
        httpExchange(port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI", setURI))
            .find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        httpExchange(
            port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#Play", "<InstanceID>0</InstanceID><Speed>1</Speed>"))
            .find("200 OK") != std::string::npos);
    int stopped = 0;
    for (int i = 0; i < 80; ++i) {
        if (quantap_dmr_renderer_state(dmr, 1) == quantapDMRStateStopped &&
            quantap_dmr_renderer_bytes_received(dmr) >= 192000) {
            stopped = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    QUANTAP_NATIVE_EXPECT_EQ(stopped, 1);
    const std::string transport = httpExchange(
        port, soapPost("urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo", "<InstanceID>0</InstanceID>"));
    QUANTAP_NATIVE_EXPECT(transport.find("STOPPED") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(transport.find("CurrentTransportStatus>OK<") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(transport.find("ERROR_OCCURRED") == std::string::npos);
    quantap_http_tcp_server_destroy(tcp);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
}

QUANTAP_NATIVE_TEST_VOID(UPnPDMRPauseRelTimePolicyTests) {
    testDMRPauseResumeKeepsPullAndReportsRelTime();
    testDMRPauseHoldsLaterPCMUntilPlay();
    testDMRLPCMContentTypeRateOverridesHint();
    testDMRChunkedTerminatorStopsCleanly();
}
