#pragma once

#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "HTTPWireInternal.hpp"

#include "NativeTestAssert.hpp"

#include <cstring>
#include <string>
#include <thread>

namespace HTTPServeBridgePolicyTestsSupport {

struct LoopbackPair {
    quantap::httpWire::Listener* listener = nullptr;
    QuantapHTTPTcpConnection* client = nullptr;
    QuantapHTTPTcpConnection* accepted = nullptr;
};

inline LoopbackPair openLoopbackPair(dispatch_queue_t q) {
    LoopbackPair pair{};
    pair.listener = quantap::httpWire::listenerCreate(q);
    QUANTAP_NATIVE_EXPECT(pair.listener != nullptr);
    dispatch_semaphore_t acceptedSem = dispatch_semaphore_create(0);
    struct AcceptCtx {
        dispatch_semaphore_t sem;
        QuantapHTTPTcpConnection** out;
    } acceptCtx{acceptedSem, &pair.accepted};
    const uint16_t port = quantap::httpWire::listenerStart(
        pair.listener,
        0,
        [](QuantapHTTPTcpConnection* conn, void* raw) {
            auto* ctx = static_cast<AcceptCtx*>(raw);
            *ctx->out = conn;
            dispatch_semaphore_signal(ctx->sem);
        },
        &acceptCtx);
    QUANTAP_NATIVE_EXPECT(port > 0);
    dispatch_semaphore_t connectedSem = dispatch_semaphore_create(0);
    int32_t clientReady = 0;
    struct ClientCtx {
        dispatch_semaphore_t sem;
        int32_t* ready;
    } clientCtx{connectedSem, &clientReady};
    pair.client = quantap_http_tcp_client_connect(
        "127.0.0.1",
        port,
        q,
        [](int32_t ready, void* raw) {
            auto* ctx = static_cast<ClientCtx*>(raw);
            *ctx->ready = ready;
            dispatch_semaphore_signal(ctx->sem);
        },
        &clientCtx);
    QUANTAP_NATIVE_EXPECT(pair.client != nullptr);
    dispatch_semaphore_wait(connectedSem, DISPATCH_TIME_FOREVER);
    dispatch_semaphore_wait(acceptedSem, DISPATCH_TIME_FOREVER);
    QUANTAP_NATIVE_EXPECT_EQ(clientReady, 1);
    QUANTAP_NATIVE_EXPECT(pair.accepted != nullptr);
    dispatch_release(acceptedSem);
    dispatch_release(connectedSem);
    return pair;
}

inline void closeLoopbackPair(LoopbackPair& pair) {
    quantap_http_tcp_connection_cancel(pair.client);
    quantap_http_tcp_connection_release(pair.client);
    quantap::httpWire::listenerStop(pair.listener);
    quantap::httpWire::listenerDestroy(pair.listener);
}

} // namespace HTTPServeBridgePolicyTestsSupport
