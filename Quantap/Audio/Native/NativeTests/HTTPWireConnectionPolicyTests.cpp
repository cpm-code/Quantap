#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <vector>
#include "HTTPWireReceiveWaitPolicyTestsSupport.hpp"

namespace {
using namespace HTTPWireReceiveWaitPolicyTestsSupport;

struct SendDoneBox {
    dispatch_semaphore_t sem = nullptr;
    int32_t status = -999;
};

void testServerDestroyWithInFlightIncompleteHeaderDoesNotCrash() {
    dispatch_queue_t queue = dispatch_queue_create("quantap.http.server-destroy", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTcpServer* srv = quantap_http_tcp_server_create(queue);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);
    if (srv == nullptr) {
        dispatch_release(queue);
        return;
    }
    const uint16_t port = quantap_http_tcp_server_start(
        srv,
        0,
        [](QuantapHTTPTcpConnection* conn,
           int32_t,
           const char*,
           const char*,
           const char*,
           const uint8_t*,
           int32_t,
           void*) {
            quantap_http_tcp_connection_cancel(conn);
            quantap_http_tcp_connection_release(conn);
        },
        nullptr,
        nullptr);
    QUANTAP_NATIVE_EXPECT(port != 0);
    if (port == 0) {
        quantap_http_tcp_server_destroy(srv);
        dispatch_release(queue);
        return;
    }

    const int clientFd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    QUANTAP_NATIVE_EXPECT(clientFd >= 0);
    if (clientFd >= 0) {
        sockaddr_in addr{};
        addr.sin_len = sizeof addr;
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        const int connected = connect(clientFd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
        QUANTAP_NATIVE_EXPECT_EQ(connected, 0);
        if (connected == 0) {
            const char partial[] = "GET /stream.wav HTTP/1.1\r\nHost: 127.0.0.1";
            (void)send(clientFd, partial, sizeof(partial) - 1, 0);
            usleep(30000);
        }
        quantap_http_tcp_server_destroy(srv);
        if (connected == 0) {
            const char rest[] = "\r\n\r\n";
            (void)send(clientFd, rest, sizeof(rest) - 1, 0);
        }
        dispatch_sync_f(queue, nullptr, [](void*) {});
        close(clientFd);
    } else {
        quantap_http_tcp_server_destroy(srv);
    }
    dispatch_release(queue);
}

void testLargeNonBlockingSendSurvivesSocketBackpressure() {
    uint16_t port = 0;
    const int listenFd = makeLoopbackListener(&port);
    if (listenFd < 0) return;

    WaitBox connectBox;
    connectBox.ready = dispatch_semaphore_create(0);
    dispatch_queue_t queue = dispatch_queue_create("quantap.http.large-send", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTcpConnection* conn = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        queue,
        [](int32_t ok, void* ctx) {
            static_cast<WaitBox*>(ctx)->connected = ok;
            dispatch_semaphore_signal(static_cast<WaitBox*>(ctx)->ready);
        },
        &connectBox);
    const int accepted = accept(listenFd, nullptr, nullptr);
    close(listenFd);
    QUANTAP_NATIVE_EXPECT(accepted >= 0);
    const int rcvBuf = 16 * 1024;
    if (accepted >= 0) {
        setsockopt(accepted, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof rcvBuf);
    }
    QUANTAP_NATIVE_EXPECT(
        dispatch_semaphore_wait(connectBox.ready, dispatch_time(DISPATCH_TIME_NOW, 2000000000LL)) == 0);
    QUANTAP_NATIVE_EXPECT(connectBox.connected != 0);
    if (accepted < 0 || connectBox.connected == 0) {
        quantap_http_tcp_connection_release(conn);
        if (accepted >= 0) close(accepted);
        dispatch_release(connectBox.ready);
        dispatch_release(queue);
        return;
    }

    constexpr size_t kTotalBytes = 2 * 1024 * 1024;
    std::vector<uint8_t> payload(kTotalBytes);
    for (size_t i = 0; i < kTotalBytes; ++i) {
        payload[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xFFu);
    }

    SendDoneBox sendBox;
    sendBox.sem = dispatch_semaphore_create(0);
    quantap_http_tcp_connection_send(
        conn,
        payload.data(),
        static_cast<int32_t>(payload.size()),
        [](int32_t status, void* ctx) {
            auto* b = static_cast<SendDoneBox*>(ctx);
            b->status = status;
            dispatch_semaphore_signal(b->sem);
        },
        &sendBox);

    usleep(40000);
    std::vector<uint8_t> received(kTotalBytes, 0);
    size_t got = 0;
    while (got < kTotalBytes) {
        const ssize_t n = recv(accepted, received.data() + got, std::min<size_t>(32768, kTotalBytes - got), 0);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }

    QUANTAP_NATIVE_EXPECT(
        dispatch_semaphore_wait(sendBox.sem, dispatch_time(DISPATCH_TIME_NOW, 5000000000LL)) == 0);
    QUANTAP_NATIVE_EXPECT_EQ(sendBox.status, 0);
    QUANTAP_NATIVE_EXPECT_EQ(got, kTotalBytes);
    QUANTAP_NATIVE_EXPECT(received == payload);

    quantap_http_tcp_connection_cancel(conn);
    quantap_http_tcp_connection_release(conn);
    close(accepted);
    dispatch_release(sendBox.sem);
    dispatch_release(connectBox.ready);
    dispatch_release(queue);
}

} // namespace

int runHTTPWireConnectionPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testServerDestroyWithInFlightIncompleteHeaderDoesNotCrash();
    testLargeNonBlockingSendSurvivesSocketBackpressure();
    return quantap::native_test::failureCount() - start;
}
