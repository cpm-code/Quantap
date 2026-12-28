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

void testReceiveWaitsForBytesInsteadOfFailingEmpty() {
    uint16_t port = 0;
    const int listenFd = makeLoopbackListener(&port);
    if (listenFd < 0) return;

    WaitBox box;
    box.ready = dispatch_semaphore_create(0);
    box.got = dispatch_semaphore_create(0);
    dispatch_queue_t queue = dispatch_queue_create("quantap.http.receive-wait", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTcpConnection* conn = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        queue,
        [](int32_t ok, void* ctx) {
            static_cast<WaitBox*>(ctx)->connected = ok;
            dispatch_semaphore_signal(static_cast<WaitBox*>(ctx)->ready);
        },
        &box);
    const int64_t waitNs = 2000000000LL;
    QUANTAP_NATIVE_EXPECT(conn != nullptr);
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.ready, dispatch_time(DISPATCH_TIME_NOW, waitNs)) == 0);
    QUANTAP_NATIVE_EXPECT(box.connected != 0);
    if (box.connected == 0) {
        quantap_http_tcp_connection_release(conn);
        close(listenFd);
        dispatch_release(box.ready);
        dispatch_release(box.got);
        dispatch_release(queue);
        return;
    }
    quantap_http_tcp_connection_receive(
        conn,
        4,
        8,
        [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx) {
            auto* box = static_cast<WaitBox*>(ctx);
            box->error = error;
            box->len = len;
            if (data != nullptr && len > 0 && len <= 8) {
                std::memcpy(box->bytes, data, static_cast<size_t>(len));
            }
            (void)complete;
            dispatch_semaphore_signal(box->got);
        },
        &box);
    usleep(50000);
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.got, DISPATCH_TIME_NOW) != 0);
    const int accepted = accept(listenFd, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(accepted >= 0);
    if (accepted >= 0) {
        const char msg[] = "wave";
        QUANTAP_NATIVE_EXPECT(send(accepted, msg, 4, 0) == 4);
    }
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.got, dispatch_time(DISPATCH_TIME_NOW, waitNs)) == 0);
    QUANTAP_NATIVE_EXPECT_EQ(box.error, 0);
    QUANTAP_NATIVE_EXPECT_EQ(box.len, 4);
    QUANTAP_NATIVE_EXPECT(std::memcmp(box.bytes, "wave", 4) == 0);
    if (accepted >= 0) close(accepted);
    close(listenFd);
    if (box.connected != 0) {
        quantap_http_tcp_connection_cancel(conn);
        quantap_http_tcp_connection_release(conn);
    }
    dispatch_release(box.ready);
    dispatch_release(box.got);
    dispatch_release(queue);
}

void testReceiveWaitsUntilCancel() {
    uint16_t port = 0;
    const int listenFd = makeLoopbackListener(&port);
    if (listenFd < 0) return;

    WaitBox box;
    box.ready = dispatch_semaphore_create(0);
    box.got = dispatch_semaphore_create(0);
    dispatch_queue_t queue = dispatch_queue_create("quantap.http.receive-cancel", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTcpConnection* conn = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        queue,
        [](int32_t ok, void* ctx) {
            static_cast<WaitBox*>(ctx)->connected = ok;
            dispatch_semaphore_signal(static_cast<WaitBox*>(ctx)->ready);
        },
        &box);
    const int64_t waitNs = 2000000000LL;
    QUANTAP_NATIVE_EXPECT(conn != nullptr);
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.ready, dispatch_time(DISPATCH_TIME_NOW, waitNs)) == 0);
    QUANTAP_NATIVE_EXPECT(box.connected != 0);
    if (box.connected == 0) {
        quantap_http_tcp_connection_release(conn);
        close(listenFd);
        dispatch_release(box.ready);
        dispatch_release(box.got);
        dispatch_release(queue);
        return;
    }
    const int accepted = accept(listenFd, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(accepted >= 0);
    quantap_http_tcp_connection_receive(
        conn,
        4,
        8,
        [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx) {
            auto* box = static_cast<WaitBox*>(ctx);
            box->error = error;
            box->len = len;
            (void)data;
            (void)complete;
            dispatch_semaphore_signal(box->got);
        },
        &box);
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.got, DISPATCH_TIME_NOW) != 0);
    quantap_http_tcp_connection_cancel(conn);
    QUANTAP_NATIVE_EXPECT(dispatch_semaphore_wait(box.got, dispatch_time(DISPATCH_TIME_NOW, waitNs)) == 0);
    QUANTAP_NATIVE_EXPECT(box.error != 0);
    if (accepted >= 0) close(accepted);
    close(listenFd);
    quantap_http_tcp_connection_release(conn);
    dispatch_release(box.ready);
    dispatch_release(box.got);
    dispatch_release(queue);
}

struct FailedConnectReleaseBox {
    QuantapHTTPTcpConnection* conn = nullptr;
    dispatch_semaphore_t sem = nullptr;
    int32_t stateCount = 0;
    int32_t lastOk = -1;
};

uint16_t closedLoopbackPort() {
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return 0;
    sockaddr_in addr{};
    addr.sin_len = sizeof addr;
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        close(fd);
        return 0;
    }
    const uint16_t port = ntohs(addr.sin_port);
    close(fd);
    return port;
}

void testFailedConnectCallbackReleaseAndImmediateCancelDoNotDoubleFree() {
    const uint16_t port = closedLoopbackPort();
    QUANTAP_NATIVE_EXPECT(port != 0);
    if (port == 0) return;
    dispatch_queue_t queue = dispatch_queue_create("quantap.http.connect-fail", DISPATCH_QUEUE_SERIAL);

    FailedConnectReleaseBox box;
    box.sem = dispatch_semaphore_create(0);
    dispatch_suspend(queue);
    box.conn = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        queue,
        [](int32_t ok, void* ctx) {
            auto* b = static_cast<FailedConnectReleaseBox*>(ctx);
            b->lastOk = ok;
            ++b->stateCount;
            if (ok == 0 && b->conn != nullptr) {
                auto* c = b->conn;
                b->conn = nullptr;
                quantap_http_tcp_connection_release(c);
            }
            dispatch_semaphore_signal(b->sem);
        },
        &box);
    QUANTAP_NATIVE_EXPECT(box.conn != nullptr);
    dispatch_resume(queue);
    QUANTAP_NATIVE_EXPECT(
        dispatch_semaphore_wait(box.sem, dispatch_time(DISPATCH_TIME_NOW, 2000000000LL)) == 0);
    dispatch_sync_f(queue, nullptr, [](void*) {});
    QUANTAP_NATIVE_EXPECT_EQ(box.stateCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(box.lastOk, 0);
    QUANTAP_NATIVE_EXPECT(box.conn == nullptr);

    // Immediate cancel + caller release before the queued connect job executes.
    dispatch_suspend(queue);
    QuantapHTTPTcpConnection* cancelled = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        queue,
        [](int32_t, void*) {},
        nullptr);
    QUANTAP_NATIVE_EXPECT(cancelled != nullptr);
    quantap_http_tcp_connection_cancel(cancelled);
    quantap_http_tcp_connection_release(cancelled);
    dispatch_resume(queue);
    dispatch_sync_f(queue, nullptr, [](void*) {});

    dispatch_release(box.sem);
    dispatch_release(queue);
}

} // namespace

int runHTTPWireConnectionPolicyTests();

QUANTAP_NATIVE_TEST(HTTPWireReceiveWaitPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testReceiveWaitsForBytesInsteadOfFailingEmpty();
    testReceiveWaitsUntilCancel();
    testFailedConnectCallbackReleaseAndImmediateCancelDoNotDoubleFree();
    if (runHTTPWireConnectionPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}
