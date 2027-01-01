#pragma once

#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"

#include <arpa/inet.h>
#include <cstdint>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace quantap::native_test {

struct LoopbackTCPListener {
    int fd = -1;
    uint16_t port = 0;

    LoopbackTCPListener() = default;
    LoopbackTCPListener(int listenFd, uint16_t listenPort) : fd(listenFd), port(listenPort) {}
    LoopbackTCPListener(const LoopbackTCPListener&) = delete;
    LoopbackTCPListener& operator=(const LoopbackTCPListener&) = delete;
    LoopbackTCPListener(LoopbackTCPListener&& other) noexcept : fd(other.fd), port(other.port) {
        other.fd = -1;
        other.port = 0;
    }
    LoopbackTCPListener& operator=(LoopbackTCPListener&& other) noexcept {
        if (this != &other) {
            reset();
            fd = other.fd;
            port = other.port;
            other.fd = -1;
            other.port = 0;
        }
        return *this;
    }
    ~LoopbackTCPListener() { reset(); }

    void reset() {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    }
};

inline LoopbackTCPListener bindLoopbackTCPListener(int backlog = 4) {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) {
        return {};
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    const bool bound = bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    QUANTAP_NATIVE_EXPECT(bound);
    const bool listening = bound && listen(listenFd, backlog) == 0;
    QUANTAP_NATIVE_EXPECT(listening);
    socklen_t addrLen = sizeof(addr);
    const bool named = listening && getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0;
    QUANTAP_NATIVE_EXPECT(named);
    if (!named) {
        close(listenFd);
        return {};
    }
    return LoopbackTCPListener(listenFd, ntohs(addr.sin_port));
}

inline int acceptWithPoll(int listenFd, int timeoutMs) {
    pollfd wait{};
    wait.fd = listenFd;
    wait.events = POLLIN;
    if (poll(&wait, 1, timeoutMs) <= 0) {
        return -1;
    }
    return accept(listenFd, nullptr, nullptr);
}

inline std::string soapPost(const char* action, const std::string& body) {
    return std::string("POST /AVTransport/control HTTP/1.1\r\nHost: 127.0.0.1\r\nSOAPACTION: \"") + action +
           "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

inline std::string httpExchange(uint16_t port, const std::string& rawRequest) {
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

inline std::string extractSOAPAction(const char* headerPairs) {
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

} // namespace quantap::native_test
