#include "NativeTestAssert.hpp"
#include "UPnPControlBridge.h"
#include "UPnPDMRRendererInternal.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <dispatch/dispatch.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {

void testChunkedTransferEncodingTokenParsing() {
    QUANTAP_NATIVE_EXPECT(quantap_dmr::headerHasChunkedTransferEncoding("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"));
    QUANTAP_NATIVE_EXPECT(quantap_dmr::headerHasChunkedTransferEncoding("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, \tChUnKeD \r\n\r\n"));
    QUANTAP_NATIVE_EXPECT(!quantap_dmr::headerHasChunkedTransferEncoding("HTTP/1.1 200 OK\r\nTransfer-Encoding: not-chunked\r\n\r\n"));
    QUANTAP_NATIVE_EXPECT(!quantap_dmr::headerHasChunkedTransferEncoding("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked2\r\n\r\n"));
    QUANTAP_NATIVE_EXPECT(!quantap_dmr::headerHasChunkedTransferEncoding("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n"));
}

int runLoopbackPull(const std::string& response) {
    const int listenFd = socket(AF_INET, SOCK_STREAM, 0);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return -1;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    QUANTAP_NATIVE_EXPECT(bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    QUANTAP_NATIVE_EXPECT(listen(listenFd, 1) == 0);
    socklen_t addrLen = sizeof(addr);
    QUANTAP_NATIVE_EXPECT(getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
    int32_t streamPort = static_cast<int32_t>(ntohs(addr.sin_port));
    std::thread peer([listenFd, response]() {
        pollfd wait{};
        wait.fd = listenFd;
        wait.events = POLLIN;
        if (poll(&wait, 1, 2000) <= 0) return;
        const int client = accept(listenFd, nullptr, nullptr);
        if (client < 0) return;
        char req[1024];
        (void)recv(client, req, sizeof(req), 0);
        size_t sent = 0;
        while (sent < response.size()) {
            const ssize_t n = send(client, response.data() + sent, response.size() - sent, 0);
            if (n <= 0) break;
            sent += static_cast<size_t>(n);
        }
        close(client);
    });
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr-pull-hardening", DISPATCH_QUEUE_SERIAL);
    struct Ctx {
        int32_t streamPort = 0;
        std::atomic<int> stops{0};
    } ctx{streamPort, 0};
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q,
        [](int32_t kind, const QuantapDMREvent*, void* raw) -> int32_t {
            auto* c = static_cast<Ctx*>(raw);
            if (kind == quantapDMREventStreamPort) return c->streamPort;
            if (kind == quantapDMREventReset) return 4;
            if (kind == quantapDMREventStop) c->stops.fetch_add(1, std::memory_order_acq_rel);
            return 0;
        },
        &ctx);
    QUANTAP_NATIVE_EXPECT(dmr != nullptr);
    const std::string uri = "http://127.0.0.1:" + std::to_string(streamPort) + "/stream.wav";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr::startPull(dmr->state, uri, "127.0.0.1"), 0);
    int ok = -1;
    for (int i = 0; i < 80; ++i) {
        if (ctx.stops.load(std::memory_order_acquire) > 0) {
            ok = dmr->state->transportOk.load(std::memory_order_acquire);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    quantap_dmr_renderer_destroy(dmr);
    dispatch_sync_f(q, nullptr, [](void*) {});
    dispatch_release(q);
    peer.join();
    close(listenFd);
    return ok;
}

void testDMRAmbiguousFramingAndTrailerCapsFailPull() {
    const std::string ambiguous =
        "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nTransfer-Encoding: chunked\r\nContent-Length: 4\r\n"
        "Connection: close\r\n\r\n4\r\nabcd\r\n0\r\n\r\n";
    QUANTAP_NATIVE_EXPECT_EQ(runLoopbackPull(ambiguous), 0);

    std::string tooManyLines =
        "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n";
    for (int i = 0; i < 33; ++i) {
        tooManyLines += "X-T: v\r\n";
    }
    tooManyLines += "\r\n";
    QUANTAP_NATIVE_EXPECT_EQ(runLoopbackPull(tooManyLines), 0);

    std::string tooManyBytes =
        "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n";
    const std::string bigVal(2000, 'a');
    for (int i = 0; i < 9; ++i) {
        tooManyBytes += "X-T: " + bigVal + "\r\n";
    }
    tooManyBytes += "\r\n";
    QUANTAP_NATIVE_EXPECT_EQ(runLoopbackPull(tooManyBytes), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(UPnPDMRPullHardeningTests) {
    testChunkedTransferEncodingTokenParsing();
    testDMRAmbiguousFramingAndTrailerCapsFailPull();
}
