#include "HTTPWireInternal.hpp"
#include <memory>
#include "SerialQueueDispatch.hpp"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include "HTTPWireBridge.h"
#include "HTTPWireRead.hpp"
#include "UnfairLock.hpp"
#include <cstring>
#include <string>
#include <utility>
#include "FixedText.hpp"

namespace quantap::httpWire {
namespace {

constexpr int kInvalidFd = -1;

int setNonBlocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int applyTcpNoDelay(int fd) {
    int one = 1;
    return setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
}

int applyNoSigPipe(int fd) {
    int one = 1;
    return setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
}

int applyReuseAddr(int fd) {
    int one = 1;
    return setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}

void closeFd(int& fd) {
    if (fd >= 0) {
        close(fd);
        fd = kInvalidFd;
    }
}

void closeRawFd(int fd) {
    if (fd >= 0) {
        close(fd);
    }
}

void invokeAccept(Listener* listener) {
    if (listener == nullptr || listener->acceptCb == nullptr) return;
    constexpr int kMaxAcceptsPerTick = 64;
    for (int accepted = 0; accepted < kMaxAcceptsPerTick; ++accepted) {
        sockaddr_in peer{};
        socklen_t peerLen = sizeof(peer);
        const int clientFd = accept(listener->listenFd, reinterpret_cast<sockaddr*>(&peer), &peerLen);
        if (clientFd < 0) return;
        applyNoSigPipe(clientFd);
        if (setNonBlocking(clientFd) != 0 || applyTcpNoDelay(clientFd) != 0) {
            close(clientFd);
            continue;
        }
        Connection* conn = connectionFromAccepted(clientFd, listener->queue);
        if (conn == nullptr) {
            close(clientFd);
            continue;
        }
        listener->acceptCb(reinterpret_cast<QuantapHTTPTcpConnection*>(conn), listener->acceptCtx);
    }
}

void listenerAcceptHandler(void* raw) {
    auto* listener = static_cast<Listener*>(raw);
    if (listener == nullptr || !listener->alive->load(std::memory_order_acquire)) return;
    invokeAccept(listener);
}

void stopOnQueue(Listener* listener) {
    if (listener == nullptr) return;
    if (listener->acceptSource.isActive()) {
        listener->listenFd = -1;
        listener->acceptSource.stop();
    } else {
        closeFd(listener->listenFd);
    }
    listener->boundPort.store(0, std::memory_order_release);
    listener->acceptCb = nullptr;
    listener->acceptCtx = nullptr;
}

} // namespace

Listener* listenerCreate(dispatch_queue_t queue) {
    if (queue == nullptr) return nullptr;
    support::tagSerialQueue(queue);
    dispatch_retain(queue);
    auto listenerOwned = std::make_unique<Listener>();
    Listener* listener = listenerOwned.get();
    listener->queue = queue;
    return listenerOwned.release();
}

void listenerDestroy(Listener* listener) {
    if (listener == nullptr) return;
    listener->alive->store(false, std::memory_order_release);
    dispatch_queue_t queue = listener->queue;
    support::runSyncOnSerialQueue(queue, [&]() { stopOnQueue(listener); });
    listener->queue = nullptr;
    {
        auto owned = std::unique_ptr<Listener>(listener);
    }
    if (queue != nullptr) {
        dispatch_release(queue);
    }
}

int32_t listenerSetBindAddress(Listener* listener, const char* ipv4) {
    if (listener == nullptr) return 0;
    uint32_t nextHost = INADDR_ANY;
    if (ipv4 != nullptr && ipv4[0] != '\0') {
        in_addr parsed{};
        if (inet_pton(AF_INET, ipv4, &parsed) != 1) return 0;
        nextHost = ntohl(parsed.s_addr);
    }
    support::runSyncOnSerialQueue(listener->queue, [&]() { listener->bindAddrHost = nextHost; });
    return 1;
}

uint16_t listenerStart(
    Listener* listener,
    uint16_t portHost,
    QuantapHTTPTCPAcceptCallback cb,
    void* ctx) {
    if (listener == nullptr || cb == nullptr) return 0;
    uint16_t startedPort = 0;
    support::runSyncOnSerialQueue(listener->queue, [&]() {
        stopOnQueue(listener);
        listener->alive->store(true, std::memory_order_release);

        const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd < 0) return;
        applyNoSigPipe(fd);
        if (applyReuseAddr(fd) != 0 || applyTcpNoDelay(fd) != 0 || setNonBlocking(fd) != 0) {
            close(fd);
            return;
        }

        sockaddr_in addr{};
        addr.sin_len = sizeof(addr);
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(listener->bindAddrHost);
        addr.sin_port = htons(portHost);
        socklen_t len = sizeof(addr);
        if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
            listen(fd, SOMAXCONN) != 0 ||
            getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
            close(fd);
            return;
        }

        const uint16_t bound = ntohs(addr.sin_port);
        listener->listenFd = fd;
        listener->boundPort.store(bound, std::memory_order_release);
        listener->acceptCb = cb;
        listener->acceptCtx = ctx;
        if (!listener->acceptSource.start(
                listener->queue, fd, listenerAcceptHandler, listener, closeRawFd)) {
            listener->listenFd = -1;
            stopOnQueue(listener);
            return;
        }
        startedPort = bound;
    });
    return startedPort;
}

void listenerStop(Listener* listener) {
    if (listener == nullptr) return;
    support::runSyncOnSerialQueue(listener->queue, [&]() { stopOnQueue(listener); });
}

uint16_t listenerPort(const Listener* listener) {
    return listener != nullptr ? listener->boundPort.load(std::memory_order_acquire) : 0;
}

} // namespace quantap::httpWire

namespace {

using quantap::httpWire::read::Cursor;
using quantap::httpWire::read::VerdictKind;

Cursor* toCursor(QuantapHTTPReadCursor* cursor) {
    return reinterpret_cast<Cursor*>(cursor);
}

} // namespace
extern "C" uint16_t quantap_http_tcp_listener_start(
    QuantapHTTPTcpListener* listener,
    uint16_t port_host_order,
    QuantapHTTPTCPAcceptCallback accept_cb,
    void* ctx) {
    return quantap::httpWire::listenerStart(
        reinterpret_cast<quantap::httpWire::Listener*>(listener),
        port_host_order,
        accept_cb,
        ctx);
}

extern "C" QuantapHTTPTcpConnection* quantap_http_tcp_client_connect(
    const char* host,
    uint16_t port_host_order,
    dispatch_queue_t queue,
    QuantapHTTPTCPClientStateCallback state_cb,
    void* ctx) {
    return reinterpret_cast<QuantapHTTPTcpConnection*>(quantap::httpWire::connectionClientConnect(
        host, port_host_order, queue, state_cb, ctx));
}

extern "C" void quantap_http_tcp_connection_retain(QuantapHTTPTcpConnection* conn) {
    if (conn == nullptr) {
        return;
    }
    reinterpret_cast<quantap::httpWire::Connection*>(conn)->retain();
}

extern "C" void quantap_http_tcp_connection_release(QuantapHTTPTcpConnection* conn) {
    if (conn == nullptr) {
        return;
    }
    reinterpret_cast<quantap::httpWire::Connection*>(conn)->release();
}

extern "C" void quantap_http_tcp_connection_cancel(QuantapHTTPTcpConnection* conn) {
    quantap::httpWire::connectionCancel(reinterpret_cast<quantap::httpWire::Connection*>(conn));
}

extern "C" void quantap_http_tcp_connection_send(
    QuantapHTTPTcpConnection* conn,
    const uint8_t* bytes,
    int32_t len,
    QuantapHTTPTCPCompleteCallback complete_cb,
    void* ctx) {
    quantap::httpWire::connectionSend(
        reinterpret_cast<quantap::httpWire::Connection*>(conn),
        bytes,
        len,
        complete_cb,
        ctx);
}

extern "C" void quantap_http_tcp_connection_receive(
    QuantapHTTPTcpConnection* conn,
    int32_t min_len,
    int32_t max_len,
    QuantapHTTPTCPReceiveCallback recv_cb,
    void* ctx) {
    quantap::httpWire::connectionReceive(
        reinterpret_cast<quantap::httpWire::Connection*>(conn),
        min_len,
        max_len,
        recv_cb,
        ctx);
}

extern "C" int32_t quantap_http_read_max_header_bytes(void) {
    return quantap::httpWire::read::kMaxHeaderBytes;
}

extern "C" int32_t quantap_http_read_max_body_bytes(void) {
    return quantap::httpWire::read::kMaxBodyBytes;
}

extern "C" double quantap_http_read_header_deadline_seconds(void) {
    return quantap::httpWire::read::kHeaderDeadlineSeconds;
}

extern "C" int32_t quantap_http_read_receive_chunk_bytes(void) {
    return quantap::httpWire::read::kReceiveChunkBytes;
}

extern "C" int32_t quantap_http_read_max_pending_connections(void) {
    return quantap::httpWire::read::kMaxPendingConnections;
}

extern "C" void quantap_http_read_limits(QuantapHTTPReadLimits* out) {
    if (out == nullptr) return;
    out->maxHeaderBytes = quantap_http_read_max_header_bytes();
    out->maxBodyBytes = quantap_http_read_max_body_bytes();
    out->headerDeadlineSeconds = quantap_http_read_header_deadline_seconds();
    out->receiveChunkBytes = quantap_http_read_receive_chunk_bytes();
    out->maxPendingConnections = quantap_http_read_max_pending_connections();
}

extern "C" int32_t quantap_http_read_admits_pending(int32_t pending) {
    return quantap::httpWire::read::admitsPending(pending) ? 1 : 0;
}

extern "C" void quantap_http_read_cursor_init(QuantapHTTPReadCursor* cursor) {
    quantap::httpWire::read::cursorInit(toCursor(cursor));
}

extern "C" int32_t quantap_http_read_header_end_offset(
    const uint8_t* data,
    int32_t len,
    QuantapHTTPReadCursor* cursor,
    int32_t* out_offset) {
    return quantap::httpWire::read::headerEndOffset(data, len, toCursor(cursor), out_offset);
}

extern "C" int32_t quantap_http_read_verdict(
    const uint8_t* data,
    int32_t len,
    QuantapHTTPReadCursor* cursor,
    int32_t* out_verdict_kind,
    int32_t* out_reject_reason,
    int32_t* out_method_kind,
    char* out_method_other,
    int32_t method_other_cap,
    char* out_path,
    int32_t path_cap,
    char* header_pairs,
    int32_t header_pairs_cap,
    uint8_t* body_out,
    int32_t body_out_cap,
    int32_t* body_len_out) {
    if (out_verdict_kind == nullptr || out_reject_reason == nullptr || out_method_kind == nullptr || body_len_out == nullptr || cursor == nullptr) {
        return 0;
    }
    *body_len_out = 0;
    const quantap::httpWire::read::Verdict v =
        quantap::httpWire::read::verdict(data, len, toCursor(cursor));
    switch (v.mKind) {
    case VerdictKind::kNeedMore:
        *out_verdict_kind = quantapHTTPReadNeedMore;
        return 1;
    case VerdictKind::kReject:
        *out_verdict_kind = quantapHTTPReadReject;
        *out_reject_reason = static_cast<int32_t>(v.mReject);
        return 1;
    case VerdictKind::kRequest:
        *out_verdict_kind = quantapHTTPReadRequest;
        *out_method_kind = static_cast<int32_t>(v.mHead.mMethod);
        if (method_other_cap > 0) {
            copyCStr(out_method_other, static_cast<size_t>(method_other_cap), v.mHead.mMethodOther.c_str());
        }
        if (path_cap > 0) {
            copyCStr(out_path, static_cast<size_t>(path_cap), v.mHead.mPath.c_str());
        }
        quantap::httpWire::read::packHeaderPairs(v.mHead.mHeaders, header_pairs, header_pairs_cap);
        if (body_out != nullptr && body_out_cap > 0 && !v.mBody.empty()) {
            const int32_t copyLen = std::min(body_out_cap, static_cast<int32_t>(v.mBody.size()));
            std::memcpy(body_out, v.mBody.data(), static_cast<size_t>(copyLen));
            *body_len_out = copyLen;
        }
        return 1;
    }
    return 0;
}

extern "C" QuantapHTTPTcpServer* quantap_http_tcp_server_create(dispatch_queue_t queue) {
    return reinterpret_cast<QuantapHTTPTcpServer*>(quantap::httpWire::server::serverCreate(queue));
}

namespace {
struct HTTPPipeState {
    quantap::support::UnfairLock mu;
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int bpf = 0;
    int on = 0;
    QuantapHTTPTcpConnection* liveGet = nullptr;
};

HTTPPipeState gHTTPPipe;
} // namespace

extern "C" uint16_t quantap_http_tcp_server_start(
    QuantapHTTPTcpServer* server,
    uint16_t port_host_order,
    QuantapHTTPTCPRequestCallback request_cb,
    QuantapHTTPTCPRejectCallback reject_cb,
    void* ctx) {
    return quantap::httpWire::server::serverStart(
        reinterpret_cast<quantap::httpWire::server::Server*>(server),
        port_host_order,
        request_cb,
        reject_cb,
        ctx);
}

extern "C" void quantap_http_tcp_server_stop(QuantapHTTPTcpServer* server) {
    quantap::httpWire::server::serverStop(reinterpret_cast<quantap::httpWire::server::Server*>(server));
}

extern "C" int32_t quantap_http_tcp_server_set_bind_address(
    QuantapHTTPTcpServer* server, const char* ipv4) {
    return quantap::httpWire::server::serverSetBindAddress(
        reinterpret_cast<quantap::httpWire::server::Server*>(server), ipv4);
}

extern "C" uint16_t quantap_http_tcp_server_port(QuantapHTTPTcpServer* server) {
    return quantap::httpWire::server::serverPort(
        reinterpret_cast<const quantap::httpWire::server::Server*>(server));
}

extern "C" void quantap_http_tcp_server_destroy(QuantapHTTPTcpServer* server) {
    quantap::httpWire::server::serverDestroy(reinterpret_cast<quantap::httpWire::server::Server*>(server));
}

extern "C" QuantapHTTPTcpServer* quantap_http_listener_create(
    dispatch_queue_t queue,
    QuantapHTTPTCPRequestCallback request_cb,
    QuantapHTTPTCPRejectCallback reject_cb,
    void* ctx) {
    if (queue == nullptr) {
        return nullptr;
    }
    QuantapHTTPTcpServer* server = quantap_http_tcp_server_create(queue);
    if (server == nullptr) {
        return nullptr;
    }
    quantap::httpWire::server::serverBindCallbacks(
        reinterpret_cast<quantap::httpWire::server::Server*>(server),
        request_cb,
        reject_cb,
        ctx);
    return server;
}

extern "C" uint16_t quantap_http_tcp_server_ensure(QuantapHTTPTcpServer* server, int32_t restart) {
    return quantap::httpWire::server::serverEnsure(
        reinterpret_cast<quantap::httpWire::server::Server*>(server),
        restart);
}

extern "C" void quantap_http_packed_pipe_note(double rate, int bits, int channels, int ringBytesPerFrame) {
    QuantapHTTPTcpConnection* live = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gHTTPPipe.mu);
        const int nextOn = rate > 0.0 ? 1 : 0;
        const bool changed = gHTTPPipe.on != nextOn || gHTTPPipe.rate != rate || gHTTPPipe.bits != bits ||
                             gHTTPPipe.channels != channels || gHTTPPipe.bpf != ringBytesPerFrame;
        gHTTPPipe.rate = rate;
        gHTTPPipe.bits = bits;
        gHTTPPipe.channels = channels;
        gHTTPPipe.bpf = ringBytesPerFrame;
        gHTTPPipe.on = nextOn;
        if (changed || nextOn == 0) {
            live = gHTTPPipe.liveGet;
            gHTTPPipe.liveGet = nullptr;
        }
    }
    if (live != nullptr) {
        quantap_http_tcp_connection_cancel(live);
        quantap_http_tcp_connection_release(live);
    }
}

extern "C" int quantap_http_packed_pipe_load(double* rate, int* bits, int* channels, int* ringBytesPerFrame) {
    quantap::support::UnfairLockGuard lock(gHTTPPipe.mu);
    if (gHTTPPipe.on == 0) return 0;
    if (rate != nullptr) *rate = gHTTPPipe.rate;
    if (bits != nullptr) *bits = gHTTPPipe.bits;
    if (channels != nullptr) *channels = gHTTPPipe.channels;
    if (ringBytesPerFrame != nullptr) *ringBytesPerFrame = gHTTPPipe.bpf;
    return 1;
}

extern "C" void quantap_http_tcp_connection_bind_live_get(QuantapHTTPTcpConnection* connection) {
    if (connection != nullptr) {
        quantap_http_tcp_connection_retain(connection);
    }
    QuantapHTTPTcpConnection* previous = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gHTTPPipe.mu);
        previous = gHTTPPipe.liveGet;
        gHTTPPipe.liveGet = connection;
    }
    if (previous != nullptr) {
        quantap_http_tcp_connection_release(previous);
    }
}

extern "C" void quantap_http_live_get_clear(void) {
    QuantapHTTPTcpConnection* previous = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gHTTPPipe.mu);
        previous = gHTTPPipe.liveGet;
        gHTTPPipe.liveGet = nullptr;
    }
    if (previous != nullptr) {
        quantap_http_tcp_connection_release(previous);
    }
}

extern "C" const char* quantap_http_header_pairs_find(const char* header_pairs, const char* key) {
    if (header_pairs == nullptr || key == nullptr) return nullptr;
    const char* found = nullptr;
    const char* cursor = header_pairs;
    while (*cursor != '\0') {
        const char* name = cursor;
        cursor += std::strlen(name) + 1;
        const char* value = cursor;
        cursor += *cursor == '\0' ? 1 : std::strlen(cursor) + 1;
        if (std::strcmp(name, key) == 0) found = value;
    }
    return found;
}
