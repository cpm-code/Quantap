#include "HTTPWireInternal.hpp"
#include <memory>
#include "HTTPWireRead.hpp"
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace quantap::httpWire::server {

namespace {
struct PendingRead;
} // namespace

struct Server {
    dispatch_queue_t queue = nullptr;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    Listener* listener = nullptr;
    std::map<uintptr_t, std::unique_ptr<PendingRead>> pending;
    QuantapHTTPTCPRequestCallback requestCb = nullptr;
    QuantapHTTPTCPRejectCallback rejectCb = nullptr;
    void* ctx = nullptr;
    QuantapHTTPTCPRequestCallback boundRequestCb = nullptr;
    QuantapHTTPTCPRejectCallback boundRejectCb = nullptr;
    void* boundCtx = nullptr;
};

namespace {

struct PendingRead {
    Connection* conn = nullptr;
    std::vector<uint8_t> buffer;
    read::Cursor cursor{};
    support::SerialOneShotTimer deadline;
};

struct ServerPendingCtx {
    Server* server = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    uintptr_t key = 0;
};

void emitReject(Server* server, read::RejectReason reason) {
    if (server != nullptr && server->rejectCb != nullptr) {
        server->rejectCb(static_cast<int32_t>(reason), server->ctx);
    }
}

#ifdef QUANTAP_TEST_HOOKS
std::atomic<double> gHeaderDeadlineOverrideSeconds{0.0};
#endif

double activeHeaderDeadlineSeconds() {
#ifdef QUANTAP_TEST_HOOKS
    const double overrideSec = gHeaderDeadlineOverrideSeconds.load(std::memory_order_relaxed);
    if (overrideSec > 0.0) {
        return overrideSec;
    }
#endif
    return read::kHeaderDeadlineSeconds;
}

void cancelDeadline(PendingRead* read) {
    if (read == nullptr) {
        return;
    }
    read->deadline.cancel();
}

void deliverRequest(
    Server* server,
    Connection* conn,
    const read::Verdict& verdict) {
    if (server == nullptr || server->requestCb == nullptr || conn == nullptr) {
        if (conn != nullptr) {
            connectionCancel(conn);
            conn->release();
        }
        return;
    }
    thread_local std::vector<char> headerPairs;
    size_t need = 2;
    for (const auto& kv : verdict.mHead.mHeaders) {
        need += kv.first.size() + 1 + kv.second.size() + 1;
    }
    headerPairs.resize(std::min(need, static_cast<size_t>(read::kMaxHeaderBytes)));
    headerPairs[0] = '\0';
    read::packHeaderPairs(
        verdict.mHead.mHeaders, headerPairs.data(), static_cast<int32_t>(headerPairs.size()));
    const char* methodOther = verdict.mHead.mMethodOther.c_str();
    server->requestCb(
        reinterpret_cast<QuantapHTTPTcpConnection*>(conn),
        static_cast<int32_t>(verdict.mHead.mMethod),
        methodOther,
        verdict.mHead.mPath.c_str(),
        headerPairs.data(),
        verdict.mBody.empty() ? nullptr : verdict.mBody.data(),
        static_cast<int32_t>(verdict.mBody.size()),
        server->ctx);
}

void finishPending(Server* server, uintptr_t key, read::RejectReason reject) {
    if (server == nullptr) {
        return;
    }
    auto it = server->pending.find(key);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    cancelDeadline(read);
    if (read->conn != nullptr) {
        connectionCancel(read->conn);
        read->conn->release();
        read->conn = nullptr;
    }
    server->pending.erase(it);
    emitReject(server, reject);
}

void finishRequest(Server* server, uintptr_t key, const read::Verdict& verdict) {
    auto it = server->pending.find(key);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    Connection* conn = read->conn;
    cancelDeadline(read);
    if (conn != nullptr) {
        read->conn = nullptr;
    }
    server->pending.erase(it);
    deliverRequest(server, conn, verdict);
}

void readMore(Server* server, uintptr_t key);

void handleReceive(
    Server* server,
    uintptr_t key,
    const uint8_t* data,
    int32_t len,
    int32_t complete,
    int32_t error) {
    auto it = server->pending.find(key);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    if (error != 0) {
        finishPending(server, key, read::RejectReason::kClosed);
        return;
    }
    if (len > 0) {
        const size_t maxTotal = static_cast<size_t>(read::kMaxHeaderBytes) + static_cast<size_t>(read::kMaxBodyBytes);
        if (static_cast<size_t>(len) > maxTotal || read->buffer.size() > maxTotal - static_cast<size_t>(len)) {
            const auto reason = read->cursor.mHeaderEndOffset < 0
                                    ? read::RejectReason::kHeaderTooLarge
                                    : read::RejectReason::kBodyTooLarge;
            finishPending(server, key, reason);
            return;
        }
        if (data != nullptr) {
            read->buffer.insert(read->buffer.end(), data, data + len);
        }
    }
    read::Verdict v = read::verdict(read->buffer.data(), static_cast<int32_t>(read->buffer.size()), &read->cursor);
    switch (v.mKind) {
    case read::VerdictKind::kRequest:
        finishRequest(server, key, v);
        return;
    case read::VerdictKind::kReject:
        finishPending(server, key, v.mReject);
        return;
    case read::VerdictKind::kNeedMore:
        if (complete) {
            finishPending(server, key, read::RejectReason::kClosed);
        } else {
            readMore(server, key);
        }
        return;
    }
}

void readMore(Server* server, uintptr_t key) {
    auto it = server->pending.find(key);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    Connection* conn = read->conn;
    auto ctx = std::make_unique<ServerPendingCtx>(server, server->alive, key);
    connectionReceive(
        conn,
        1,
        read::kReceiveChunkBytes,
        [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* rawCtx) {
            auto payload = std::unique_ptr<ServerPendingCtx>(static_cast<ServerPendingCtx*>(rawCtx));
            if (payload && payload->alive && payload->alive->load(std::memory_order_acquire)) {
                handleReceive(payload->server, payload->key, data, len, complete, error);
            }
        },
        ctx.release());
}

void deadlineFired(ServerPendingCtx* payload) {
    if (payload == nullptr || !payload->alive || !payload->alive->load(std::memory_order_acquire)) {
        return;
    }
    Server* srv = payload->server;
    const uintptr_t key = payload->key;
    // `finishPending` cancels the one-shot. Its cancel handler deletes `payload`
    // after this callback returns.
    finishPending(srv, key, read::RejectReason::kDeadline);
}

void acceptConnection(Server* server, Connection* conn) {
    if (server == nullptr || conn == nullptr) {
        return;
    }
    if (!read::admitsPending(static_cast<int32_t>(server->pending.size()))) {
        connectionCancel(conn);
        conn->release();
        emitReject(server, read::RejectReason::kTooManyPending);
        return;
    }
    auto pending = std::make_unique<PendingRead>();
    pending->conn = conn;
    read::cursorInit(&pending->cursor);
    const uintptr_t key = reinterpret_cast<uintptr_t>(conn);
    PendingRead* raw = pending.get();
    server->pending.emplace(key, std::move(pending));

    const int64_t deadlineNs = static_cast<int64_t>(activeHeaderDeadlineSeconds() * 1e9);
    (void)raw->deadline.arm<ServerPendingCtx, deadlineFired>(
        server->queue,
        deadlineNs,
        0,
        std::make_unique<ServerPendingCtx>(server, server->alive, key));
    readMore(server, key);
}

void listenerAccept(QuantapHTTPTcpConnection* conn, void* ctx) {
    auto* server = static_cast<Server*>(ctx);
    acceptConnection(server, reinterpret_cast<Connection*>(conn));
}

void stopServerOnQueue(Server* server) {
    if (server == nullptr) {
        return;
    }
    while (!server->pending.empty()) {
        const uintptr_t key = server->pending.begin()->first;
        finishPending(server, key, read::RejectReason::kClosed);
    }
    if (server->listener != nullptr) {
        listenerStop(server->listener);
    }
    server->requestCb = nullptr;
    server->rejectCb = nullptr;
    server->ctx = nullptr;
}

} // namespace

Server* serverCreate(dispatch_queue_t queue) {
    if (queue == nullptr) {
        return nullptr;
    }
    support::tagSerialQueue(queue);
    dispatch_retain(queue);
    auto serverOwned = std::make_unique<Server>();
    Server* server = serverOwned.get();
    server->queue = queue;
    server->listener = listenerCreate(queue);
    return serverOwned.release();
}

void serverDestroy(Server* server) {
    if (server == nullptr) {
        return;
    }
    server->alive->store(false, std::memory_order_release);
    dispatch_queue_t queue = server->queue;
    support::runSyncOnSerialQueue(queue, [&]() {
        stopServerOnQueue(server);
        if (server->listener != nullptr) {
            listenerDestroy(server->listener);
            server->listener = nullptr;
        }
    });
    server->queue = nullptr;
    {
        auto owned = std::unique_ptr<Server>(server);
    }
    if (queue != nullptr) {
        dispatch_release(queue);
    }
}

uint16_t serverStart(
    Server* server,
    uint16_t portHost,
    QuantapHTTPTCPRequestCallback requestCb,
    QuantapHTTPTCPRejectCallback rejectCb,
    void* ctx) {
    if (server == nullptr || server->listener == nullptr || requestCb == nullptr) {
        return 0;
    }
    uint16_t port = 0;
    support::runSyncOnSerialQueue(server->queue, [&]() {
        stopServerOnQueue(server);
        server->alive->store(true, std::memory_order_release);
        server->requestCb = requestCb;
        server->rejectCb = rejectCb;
        server->ctx = ctx;
        port = listenerStart(
            server->listener,
            portHost,
            listenerAccept,
            server);
    });
    return port;
}

void serverStop(Server* server) {
    if (server == nullptr) {
        return;
    }
    support::runSyncOnSerialQueue(server->queue, [&]() { stopServerOnQueue(server); });
}

uint16_t serverPort(const Server* server) {
    if (server == nullptr || server->listener == nullptr) {
        return 0;
    }
    return listenerPort(server->listener);
}

int32_t serverSetBindAddress(Server* server, const char* ipv4) {
    if (server == nullptr || server->listener == nullptr) {
        return 0;
    }
    return listenerSetBindAddress(server->listener, ipv4);
}

void serverBindCallbacks(
    Server* server,
    QuantapHTTPTCPRequestCallback requestCb,
    QuantapHTTPTCPRejectCallback rejectCb,
    void* ctx) {
    if (server == nullptr) {
        return;
    }
    support::runSyncOnSerialQueue(server->queue, [&]() {
        server->boundRequestCb = requestCb;
        server->boundRejectCb = rejectCb;
        server->boundCtx = ctx;
    });
}

uint16_t serverEnsure(Server* server, int32_t restart) {
    if (server == nullptr || server->listener == nullptr) {
        return 0;
    }
    uint16_t port = 0;
    support::runSyncOnSerialQueue(server->queue, [&]() {
        if (server->boundRequestCb == nullptr) {
            return;
        }
        if (restart != 0) {
            stopServerOnQueue(server);
        }
        port = listenerPort(server->listener);
        if (port != 0) {
            return;
        }
        stopServerOnQueue(server);
        server->alive->store(true, std::memory_order_release);
        server->requestCb = server->boundRequestCb;
        server->rejectCb = server->boundRejectCb;
        server->ctx = server->boundCtx;
        port = listenerStart(server->listener, 0, listenerAccept, server);
    });
    return port;
}

#ifdef QUANTAP_TEST_HOOKS
void setHeaderDeadlineSecondsForTesting(double seconds) {
    gHeaderDeadlineOverrideSeconds.store(seconds, std::memory_order_relaxed);
}
#endif

} // namespace quantap::httpWire::server
