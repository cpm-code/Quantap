#include "HTTPWireInternal.hpp"
#include <memory>
#include "HTTPWireRead.hpp"
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unordered_map>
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
    std::map<uint64_t, std::unique_ptr<PendingRead>> pending;
    std::unordered_map<uint32_t, int32_t> pendingByIP;
    uint64_t nextConnID = 1;
    QuantapHTTPTCPRequestCallback requestCb = nullptr;
    QuantapHTTPTCPRejectCallback rejectCb = nullptr;
    void* ctx = nullptr;
    QuantapHTTPTCPRequestCallback boundRequestCb = nullptr;
    QuantapHTTPTCPRejectCallback boundRejectCb = nullptr;
    void* boundCtx = nullptr;
};

namespace {

struct PendingRead {
    uint64_t connID = 0;
    uint32_t peerIP = 0;
    Connection* conn = nullptr;
    std::vector<uint8_t> buffer;
    read::Cursor cursor{};
    support::SerialOneShotTimer deadline;
};

struct ServerPendingCtx {
    Server* server = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    uint64_t connID = 0;
};

void emitReject(Server* server, read::RejectReason reason) {
    if (server != nullptr && server->rejectCb != nullptr) {
        server->rejectCb(static_cast<int32_t>(reason), server->ctx);
    }
}

uint32_t peerIPv4(const Connection* conn) {
    if (conn == nullptr) {
        return 0;
    }
    const int fd = conn->fd.load(std::memory_order_relaxed);
    if (fd < 0) {
        return 0;
    }
    sockaddr_in peer{};
    socklen_t peerLen = sizeof(peer);
    if (getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &peerLen) != 0 ||
        peer.sin_family != AF_INET) {
        return 0;
    }
    return peer.sin_addr.s_addr;
}

void releasePeerSlot(Server* server, uint32_t peerIP) {
    if (peerIP == 0) {
        return;
    }
    auto it = server->pendingByIP.find(peerIP);
    if (it == server->pendingByIP.end()) {
        return;
    }
    if (--it->second <= 0) {
        server->pendingByIP.erase(it);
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
    size_t need = 2;
    for (const auto& kv : verdict.mHead.mHeaders) {
        need += kv.first.size() + 1 + kv.second.size() + 1;
    }
    const size_t target = std::min(need, static_cast<size_t>(read::kMaxHeaderBytes));
    char stackPairs[4096];
    std::vector<char> heapPairs;
    char* pairsBuf = stackPairs;
    if (target > sizeof(stackPairs)) {
        heapPairs.resize(target);
        pairsBuf = heapPairs.data();
    }
    pairsBuf[0] = '\0';
    pairsBuf[1] = '\0';
    read::packHeaderPairs(
        verdict.mHead.mHeaders, pairsBuf, static_cast<int32_t>(target));
    const char* methodOther = verdict.mHead.mMethodOther.c_str();
    server->requestCb(
        reinterpret_cast<QuantapHTTPTcpConnection*>(conn),
        static_cast<int32_t>(verdict.mHead.mMethod),
        methodOther,
        verdict.mHead.mPath.c_str(),
        pairsBuf,
        verdict.mBody.empty() ? nullptr : verdict.mBody.data(),
        static_cast<int32_t>(verdict.mBody.size()),
        server->ctx);
}

void finishPending(Server* server, uint64_t connID, read::RejectReason reject) {
    if (server == nullptr) {
        return;
    }
    auto it = server->pending.find(connID);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    const uint32_t peerIP = read->peerIP;
    cancelDeadline(read);
    if (read->conn != nullptr) {
        connectionCancel(read->conn);
        read->conn->release();
        read->conn = nullptr;
    }
    server->pending.erase(it);
    releasePeerSlot(server, peerIP);
    emitReject(server, reject);
}

void finishRequest(Server* server, uint64_t connID, const read::Verdict& verdict) {
    auto it = server->pending.find(connID);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    const uint32_t peerIP = read->peerIP;
    Connection* conn = read->conn;
    cancelDeadline(read);
    if (conn != nullptr) {
        read->conn = nullptr;
    }
    server->pending.erase(it);
    releasePeerSlot(server, peerIP);
    deliverRequest(server, conn, verdict);
}

void readMore(Server* server, uint64_t connID);

void handleReceive(
    Server* server,
    uint64_t connID,
    const uint8_t* data,
    int32_t len,
    int32_t complete,
    int32_t error) {
    auto it = server->pending.find(connID);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    if (error != 0) {
        finishPending(server, connID, read::RejectReason::kClosed);
        return;
    }
    if (len > 0) {
        const size_t maxTotal = static_cast<size_t>(read::kMaxHeaderBytes) + static_cast<size_t>(read::kMaxBodyBytes);
        if (static_cast<size_t>(len) > maxTotal || read->buffer.size() > maxTotal - static_cast<size_t>(len)) {
            const auto reason = read->cursor.mHeaderEndOffset < 0
                                    ? read::RejectReason::kHeaderTooLarge
                                    : read::RejectReason::kBodyTooLarge;
            finishPending(server, connID, reason);
            return;
        }
        if (data != nullptr) {
            read->buffer.insert(read->buffer.end(), data, data + len);
        }
    }
    read::Verdict v = read::verdict(read->buffer.data(), static_cast<int32_t>(read->buffer.size()), &read->cursor);
    switch (v.mKind) {
    case read::VerdictKind::kRequest:
        finishRequest(server, connID, v);
        return;
    case read::VerdictKind::kReject:
        finishPending(server, connID, v.mReject);
        return;
    case read::VerdictKind::kNeedMore:
        if (complete) {
            finishPending(server, connID, read::RejectReason::kClosed);
        } else {
            readMore(server, connID);
        }
        return;
    }
}

void readMore(Server* server, uint64_t connID) {
    auto it = server->pending.find(connID);
    if (it == server->pending.end()) {
        return;
    }
    PendingRead* read = it->second.get();
    Connection* conn = read->conn;
    auto ctx = std::make_unique<ServerPendingCtx>(server, server->alive, connID);
    connectionReceive(
        conn,
        1,
        read::kReceiveChunkBytes,
        [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* rawCtx) {
            auto payload = std::unique_ptr<ServerPendingCtx>(static_cast<ServerPendingCtx*>(rawCtx));
            if (payload && payload->alive && payload->alive->load(std::memory_order_acquire)) {
                handleReceive(payload->server, payload->connID, data, len, complete, error);
            }
        },
        ctx.release());
}

void deadlineFired(ServerPendingCtx* payload) {
    if (payload == nullptr || !payload->alive || !payload->alive->load(std::memory_order_acquire)) {
        return;
    }
    Server* srv = payload->server;
    const uint64_t connID = payload->connID;
    // `finishPending` cancels the one-shot. Its cancel handler deletes `payload`
    // after this callback returns.
    finishPending(srv, connID, read::RejectReason::kDeadline);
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
    const uint32_t peerIP = peerIPv4(conn);
    if (peerIP != 0) {
        const auto countIt = server->pendingByIP.find(peerIP);
        if (countIt != server->pendingByIP.end() && countIt->second >= read::kMaxPendingPerIP) {
            connectionCancel(conn);
            conn->release();
            emitReject(server, read::RejectReason::kTooManyPending);
            return;
        }
    }
    auto pending = std::make_unique<PendingRead>();
    pending->conn = conn;
    pending->peerIP = peerIP;
    read::cursorInit(&pending->cursor);
    const uint64_t connID = server->nextConnID++;
    pending->connID = connID;
    PendingRead* raw = pending.get();
    server->pending.emplace(connID, std::move(pending));
    if (peerIP != 0) {
        ++server->pendingByIP[peerIP];
    }

    const int64_t deadlineNs = static_cast<int64_t>(activeHeaderDeadlineSeconds() * 1e9);
    (void)raw->deadline.arm<ServerPendingCtx, deadlineFired>(
        server->queue,
        deadlineNs,
        0,
        std::make_unique<ServerPendingCtx>(server, server->alive, connID));
    readMore(server, connID);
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
        const uint64_t connID = server->pending.begin()->first;
        finishPending(server, connID, read::RejectReason::kClosed);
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

void serverSetRejectCallbackForTesting(Server* server, QuantapHTTPTCPRejectCallback rejectCb, void* ctx) {
    if (server == nullptr) {
        return;
    }
    support::runSyncOnSerialQueue(server->queue, [&]() {
        server->rejectCb = rejectCb;
        server->ctx = ctx;
    });
}

uint64_t testRegisterPending(Server* server, Connection* conn) {
    if (server == nullptr) {
        return 0;
    }
    uint64_t connID = 0;
    support::runSyncOnSerialQueue(server->queue, [&]() {
        auto pending = std::make_unique<PendingRead>();
        pending->conn = conn;
        if (conn != nullptr) {
            conn->retain();
        }
        read::cursorInit(&pending->cursor);
        connID = server->nextConnID++;
        pending->connID = connID;
        server->pending.emplace(connID, std::move(pending));
    });
    return connID;
}

void testFireDeadline(Server* server, uint64_t connID) {
    if (server == nullptr) {
        return;
    }
    support::runSyncOnSerialQueue(server->queue, [&]() {
        ServerPendingCtx ctx{server, server->alive, connID};
        deadlineFired(&ctx);
    });
}

size_t testPendingCount(const Server* server) {
    if (server == nullptr) {
        return 0;
    }
    size_t count = 0;
    support::runSyncOnSerialQueue(server->queue, [&]() { count = server->pending.size(); });
    return count;
}
#endif

} // namespace quantap::httpWire::server
