#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "HTTPWireInternal.hpp"

#include "NativeTestAssert.hpp"

#include <cstring>
#include <string>
#include <thread>
#include "HTTPServeBridgePolicyTestsSupport.hpp"

namespace {
using namespace HTTPServeBridgePolicyTestsSupport;

void testHTTPListenerStackRestoresOuterOnInnerDestroy() {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-stack", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTCPRequestCallback reqNoop =
        [](QuantapHTTPTcpConnection* conn,
           int32_t,
           const char*,
           const char*,
           const char*,
           const uint8_t*,
           int32_t,
           void*) { quantap_http_tcp_connection_release(conn); };
    QuantapHTTPTcpServer* outer = quantap_http_listener_create(q, reqNoop, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(outer != nullptr);
    const uint16_t outerPort = quantap_http_tcp_server_ensure(outer, 0);
    QUANTAP_NATIVE_EXPECT(outerPort > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_ensure(outer, 0), outerPort);

    QuantapHTTPTcpServer* inner = quantap_http_listener_create(q, reqNoop, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(inner != nullptr);
    const uint16_t innerPort = quantap_http_tcp_server_ensure(inner, 0);
    QUANTAP_NATIVE_EXPECT(innerPort > 0);
    QUANTAP_NATIVE_EXPECT(innerPort != outerPort);

    quantap_http_tcp_server_destroy(inner);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_ensure(outer, 0), outerPort);

    quantap_http_tcp_server_destroy(outer);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_ensure(nullptr, 0), 0);
    dispatch_release(q);
}

void testHTTPServerHeaderDeadlineRejectsOnceWithoutDoubleFree() {
    quantap::httpWire::server::setHeaderDeadlineSecondsForTesting(0.03);
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-deadline", DISPATCH_QUEUE_SERIAL);
    dispatch_semaphore_t rejectedSem = dispatch_semaphore_create(0);
    dispatch_semaphore_t connectedSem = dispatch_semaphore_create(0);
    struct RejectCtx {
        int32_t reason = -1;
        int32_t count = 0;
        dispatch_semaphore_t sem;
    } rejectCtx{-1, 0, rejectedSem};

    QuantapHTTPTcpServer* srv = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);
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
           void*) { quantap_http_tcp_connection_release(conn); },
        [](int32_t rejectReason, void* raw) {
            auto* ctx = static_cast<RejectCtx*>(raw);
            ctx->reason = rejectReason;
            ctx->count += 1;
            dispatch_semaphore_signal(ctx->sem);
        },
        &rejectCtx);
    QUANTAP_NATIVE_EXPECT(port > 0);

    int32_t clientReady = 0;
    struct ConnectCtx {
        int32_t* ready;
        dispatch_semaphore_t sem;
    } connectCtx{&clientReady, connectedSem};
    QuantapHTTPTcpConnection* client = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        q,
        [](int32_t ready, void* raw) {
            auto* ctx = static_cast<ConnectCtx*>(raw);
            *ctx->ready = ready;
            dispatch_semaphore_signal(ctx->sem);
        },
        &connectCtx);
    QUANTAP_NATIVE_EXPECT(client != nullptr);
    dispatch_semaphore_wait(connectedSem, DISPATCH_TIME_FOREVER);
    QUANTAP_NATIVE_EXPECT_EQ(clientReady, 1);

    const long waitRc = dispatch_semaphore_wait(
        rejectedSem, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0);
    // Drain the serial queue so the one-shot cancel handler runs before teardown.
    dispatch_sync_f(q, nullptr, [](void*) {});
    QUANTAP_NATIVE_EXPECT_EQ(rejectCtx.reason, quantapHTTPReadRejectDeadline);
    QUANTAP_NATIVE_EXPECT_EQ(rejectCtx.count, 1);

    quantap_http_tcp_connection_cancel(client);
    quantap_http_tcp_connection_release(client);
    quantap_http_tcp_server_destroy(srv);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(connectedSem);
    dispatch_release(rejectedSem);
    dispatch_release(q);
    quantap::httpWire::server::setHeaderDeadlineSecondsForTesting(0.0);
}

void testPCMHTTPServerDestroyCancelsInFlightStreamPumpWithoutUAF() {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.pcmhttp-teardown", DISPATCH_QUEUE_SERIAL);
    LoopbackPair pair = openLoopbackPair(q);

    struct RingCounter {
        bool destroyed = false;
        int postDestroyCalls = 0;
    } ringCounter{};
    QuantapPCMHTTPServer* pcm = quantap_pcmhttp_server_create(q);
    quantap_pcmhttp_server_set_format(pcm, kPCMRate48000, 24, 2, 6, 8, 0);
    quantap_pcmhttp_server_set_preroll(pcm, 0.0);
    QuantapPCMHTTPRingOps ops{};
    ops.ctx = &ringCounter;
    ops.readFn = [](void*, int, int, int, void* raw) -> int {
        auto* rc = static_cast<RingCounter*>(raw);
        if (rc->destroyed) rc->postDestroyCalls += 1;
        return 0;
    };
    ops.secondsFn = [](int, void* raw) -> double {
        auto* rc = static_cast<RingCounter*>(raw);
        if (rc->destroyed) rc->postDestroyCalls += 1;
        return 0.5;
    };
    quantap_pcmhttp_server_set_ring_ops(pcm, ops);

    struct ServeArgs {
        QuantapPCMHTTPServer* pcm;
        QuantapHTTPTcpConnection* conn;
        RingCounter* rc;
    } serveArgs{pcm, pair.accepted, &ringCounter};
    dispatch_sync_f(q, &serveArgs, [](void* raw) {
        auto* args = static_cast<ServeArgs*>(raw);
        quantap_pcmhttp_server_serve_stream(args->pcm, args->conn);
        quantap_http_tcp_connection_release(args->conn);
    });
    pair.accepted = nullptr;
    dispatch_semaphore_t delaySem = dispatch_semaphore_create(0);
    dispatch_after_f(
        dispatch_time(DISPATCH_TIME_NOW, 15 * NSEC_PER_MSEC),
        q,
        delaySem,
        [](void* raw) { dispatch_semaphore_signal(static_cast<dispatch_semaphore_t>(raw)); });
    dispatch_semaphore_wait(delaySem, DISPATCH_TIME_FOREVER);
    dispatch_sync_f(q, &serveArgs, [](void* raw) {
        auto* args = static_cast<ServeArgs*>(raw);
        args->rc->destroyed = true;
        quantap_pcmhttp_server_destroy(args->pcm);
    });
    dispatch_after_f(
        dispatch_time(DISPATCH_TIME_NOW, 35 * NSEC_PER_MSEC),
        q,
        delaySem,
        [](void* raw) { dispatch_semaphore_signal(static_cast<dispatch_semaphore_t>(raw)); });
    dispatch_semaphore_wait(delaySem, DISPATCH_TIME_FOREVER);
    dispatch_sync_f(q, nullptr, [](void*) {});
    QUANTAP_NATIVE_EXPECT_EQ(ringCounter.postDestroyCalls, 0);

    closeLoopbackPair(pair);
    dispatch_release(delaySem);
    dispatch_release(q);
}

void testHTTPServerBindAddressLoopbackAndRejectInvalid() {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-bind-addr", DISPATCH_QUEUE_SERIAL);
    QuantapHTTPTcpServer* srv = quantap_http_tcp_server_create(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_set_bind_address(nullptr, "127.0.0.1"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_set_bind_address(srv, "not-an-ip"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_set_bind_address(srv, "127.0.0.1"), 1);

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
           void*) { quantap_http_tcp_connection_release(conn); },
        nullptr,
        nullptr);
    QUANTAP_NATIVE_EXPECT(port > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_tcp_server_set_bind_address(srv, nullptr), 1);

    quantap_http_tcp_server_destroy(srv);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
}

} // namespace

int runHTTPServeBridgeServerPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testHTTPListenerStackRestoresOuterOnInnerDestroy();
    testHTTPServerHeaderDeadlineRejectsOnceWithoutDoubleFree();
    testPCMHTTPServerDestroyCancelsInFlightStreamPumpWithoutUAF();
    testHTTPServerBindAddressLoopbackAndRejectInvalid();
    return quantap::native_test::failureCount() - start;
}
