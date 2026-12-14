#include "HTTPWireInternal.hpp"
#include <memory>

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace quantap::httpWire {
namespace {

constexpr int kInvalidFd = -1;
constexpr int kConnectTimeoutMs = 5000;
constexpr int kSendProgressTimeoutMs = 10000;

bool configureClientSocket(int fd) {
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void closeAtomicFd(std::atomic<int>& fd) {
    const int s = fd.exchange(kInvalidFd, std::memory_order_acq_rel);
    if (s >= 0) close(s);
}
bool tryRetain(Connection* conn) {
    int32_t cur = conn->refCount.load(std::memory_order_acquire);
    while (cur > 0) {
        if (conn->refCount.compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel, std::memory_order_acquire))
            return true;
    }
    return false;
}
void closeFdAndRelease(void* ctx) {
    auto* conn = static_cast<Connection*>(ctx);
    closeAtomicFd(conn->fd);
    conn->release();
}
void closeDeferredFd(void* p) { close(static_cast<int>(reinterpret_cast<intptr_t>(p))); }
int activeFd(const Connection* conn) {
    return conn->cancelled.load(std::memory_order_acquire) != 0 ? kInvalidFd : conn->fd.load(std::memory_order_acquire);
}
void cancelTimer(dispatch_source_t& timer) {
    if (timer == nullptr) return;
    dispatch_source_cancel(timer);
    dispatch_release(timer);
    timer = nullptr;
}

dispatch_source_t armOneShotTimer(dispatch_queue_t queue, int timeoutMs, void (*fn)(void*), void* ctx) {
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    if (timer == nullptr) return nullptr;
    const dispatch_time_t when = dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(timeoutMs) * 1'000'000LL);
    dispatch_source_set_timer(timer, when, DISPATCH_TIME_FOREVER, 10'000'000ULL);
    dispatch_set_context(timer, ctx);
    dispatch_source_set_event_handler_f(timer, fn);
    dispatch_resume(timer);
    return timer;
}

} // namespace

void Connection::retain() { refCount.fetch_add(1, std::memory_order_relaxed); }

void Connection::release() {
    if (refCount.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    cancelled.store(1, std::memory_order_release);
    closeAtomicFd(fd);
    auto self = std::unique_ptr<Connection>(this);
}

Connection::~Connection() {
    cancelTimer(sendTimer);
    writable.stop();
    if (queue != nullptr) dispatch_release(queue);
    queue = nullptr;
}

Connection* connectionFromAccepted(int fd, dispatch_queue_t queue) {
    if (fd < 0 || queue == nullptr) return nullptr;
    dispatch_retain(queue);
    auto connOwned = std::make_unique<Connection>();
    Connection* conn = connOwned.get();
    conn->fd.store(fd, std::memory_order_relaxed);
    conn->queue = queue;
    return connOwned.release();
}

struct ClientConnectJob {
    Connection* conn = nullptr;
    std::string host;
    uint16_t portHost = 0;
    QuantapHTTPTCPClientStateCallback stateCb = nullptr;
    void* ctx = nullptr;
    int pendingFd = kInvalidFd;
    support::SerialReadSource writable;
    dispatch_source_t timer = nullptr;
};

namespace {

void finishClientConnect(ClientConnectJob* rawJob, int32_t ok) {
    auto job = std::unique_ptr<ClientConnectJob>(rawJob);
    Connection* raw = job->conn;
    if (raw->armedConnect == rawJob) raw->armedConnect = nullptr;
    const bool wasActive = job->writable.isActive();
    job->writable.stop();
    cancelTimer(job->timer);
    if (ok == 0 && job->pendingFd >= 0) {
        if (wasActive && raw->queue != nullptr)
            dispatch_async_f(raw->queue, reinterpret_cast<void*>(static_cast<intptr_t>(job->pendingFd)), closeDeferredFd);
        else
            close(job->pendingFd);
        job->pendingFd = kInvalidFd;
    }
    job->stateCb(ok, job->ctx);
    raw->release();
}

void connectWritableFired(void* ctx) {
    auto* job = static_cast<ClientConnectJob*>(ctx);
    Connection* raw = job->conn;
    if (raw->armedConnect != job) return;
    if (raw->cancelled.load(std::memory_order_acquire) != 0) return finishClientConnect(job, 0);
    int soErr = 0;
    socklen_t soLen = sizeof(soErr);
    if (getsockopt(job->pendingFd, SOL_SOCKET, SO_ERROR, &soErr, &soLen) != 0 || soErr != 0) {
        return finishClientConnect(job, 0);
    }
    raw->fd.store(job->pendingFd, std::memory_order_release);
    job->pendingFd = kInvalidFd;
    finishClientConnect(job, 1);
}

void connectTimeoutFired(void* ctx) {
    auto* job = static_cast<ClientConnectJob*>(ctx);
    if (job->conn->armedConnect != job) return;
    finishClientConnect(job, 0);
}

void clientConnectStart(void* ctx) {
    auto* job = static_cast<ClientConnectJob*>(ctx);
    Connection* raw = job->conn;
    if (raw->cancelled.load(std::memory_order_acquire) != 0) return finishClientConnect(job, 0);
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return finishClientConnect(job, 0);
    job->pendingFd = fd;
    if (!configureClientSocket(fd)) return finishClientConnect(job, 0);
    sockaddr_in addr{};
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(job->portHost);
    if (inet_pton(AF_INET, job->host.c_str(), &addr.sin_addr) != 1) return finishClientConnect(job, 0);
    const int rc = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
        if (errno != EINPROGRESS && errno != EALREADY) return finishClientConnect(job, 0);
        raw->armedConnect = job;
        if (!job->writable.startWrite(raw->queue, fd, connectWritableFired, job, nullptr)) {
            return finishClientConnect(job, 0);
        }
        job->timer = armOneShotTimer(raw->queue, kConnectTimeoutMs, connectTimeoutFired, job);
        return;
    }
    if (raw->cancelled.load(std::memory_order_acquire) != 0) return finishClientConnect(job, 0);
    raw->fd.store(fd, std::memory_order_release);
    job->pendingFd = kInvalidFd;
    finishClientConnect(job, 1);
}

} // namespace

Connection* connectionClientConnect(
    const char* host, uint16_t portHost, dispatch_queue_t queue, QuantapHTTPTCPClientStateCallback stateCb, void* ctx) {
    if (host == nullptr || queue == nullptr || stateCb == nullptr) return nullptr;
    dispatch_retain(queue);
    auto connOwned = std::make_unique<Connection>();
    Connection* conn = connOwned.get();
    conn->queue = queue;
    conn->retain();
    auto job = std::make_unique<ClientConnectJob>();
    job->conn = conn;
    job->host = host;
    job->portHost = portHost;
    job->stateCb = stateCb;
    job->ctx = ctx;
    dispatch_async_f(queue, job.release(), clientConnectStart);
    return connOwned.release();
}

void connectionCancelRun(void* ctx);

void connectionCancel(Connection* conn) {
    if (conn == nullptr || conn->cancelled.exchange(1, std::memory_order_acq_rel) != 0) return;
    const int curFd = conn->fd.load(std::memory_order_acquire);
    if (curFd >= 0) shutdown(curFd, SHUT_RDWR);
    if (conn->queue != nullptr && tryRetain(conn))
        dispatch_async_f(conn->queue, conn, connectionCancelRun);
    else if (conn->refCount.load(std::memory_order_acquire) == 0)
        closeAtomicFd(conn->fd);
}

namespace {

void completeSendJob(Connection* raw, std::unique_ptr<SendJob> job, int32_t status) {
    const auto cb = job->cb;
    void* ctx = job->ctx;
    auto savedPayload = std::move(job->payload);
    savedPayload.clear();
    *job = SendJob{};
    job->payload = std::move(savedPayload);
    {
        support::UnfairLockGuard lock(raw->sendPoolLock);
        if (!raw->spareSendJob || job->payload.capacity() > raw->spareSendJob->payload.capacity())
            raw->spareSendJob = std::move(job);
    }
    cb(status, ctx);
    raw->release();
}

void pumpSend(Connection* raw);

void sendWritableFired(void* ctx) {
    auto* raw = static_cast<Connection*>(ctx);
    if (!raw->activeSend) return;
    pumpSend(raw);
}

void sendTimeoutFired(void* ctx) {
    auto* raw = static_cast<Connection*>(ctx);
    if (!raw->activeSend || raw->sendTimer == nullptr) return;
    raw->retain();
    raw->writable.stop();
    cancelTimer(raw->sendTimer);
    completeSendJob(raw, std::move(raw->activeSend), ETIMEDOUT);
    while (!raw->sendQueue.empty()) {                       // NOLINT(clang-analyzer-cplusplus.NewDelete)
        auto queued = std::move(raw->sendQueue.front());    // NOLINT(clang-analyzer-cplusplus.NewDelete)
        raw->sendQueue.pop_front();                         // NOLINT(clang-analyzer-cplusplus.NewDelete)
        completeSendJob(raw, std::move(queued), ETIMEDOUT); // NOLINT(clang-analyzer-cplusplus.NewDelete)
    }
    connectionCancel(raw); // NOLINT(clang-analyzer-cplusplus.NewDelete)
    raw->release();        // NOLINT(clang-analyzer-cplusplus.NewDelete)
}

void pumpSend(Connection* raw) {
    raw->retain();
    while (raw->activeSend || !raw->sendQueue.empty()) {
        if (!raw->activeSend) {
            raw->activeSend = std::move(raw->sendQueue.front());
            raw->sendQueue.pop_front();
        }
        SendJob* job = raw->activeSend.get();
        int32_t status = 0;
        bool waiting = false;
        while (job->sent < job->payload.size()) {
            const int curFd = activeFd(raw);
            if (curFd < 0) {
                status = ECANCELED;
                break;
            }
            const ssize_t n = send(curFd, job->payload.data() + job->sent, job->payload.size() - job->sent, 0);
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    if (!raw->writable.isActive() &&
                        !raw->writable.startWrite(raw->queue, curFd, sendWritableFired, raw, nullptr)) {
                        status = EAGAIN;
                        break;
                    }
                    cancelTimer(raw->sendTimer);
                    raw->sendTimer = armOneShotTimer(raw->queue, kSendProgressTimeoutMs, sendTimeoutFired, raw);
                    waiting = true;
                    break;
                }
                status = errno;
                break;
            }
            if (n == 0) {
                status = EPIPE;
                break;
            }
            job->sent += static_cast<size_t>(n);
        }
        if (waiting) {
            raw->release();
            return;
        }
        raw->writable.stop();
        cancelTimer(raw->sendTimer);
        completeSendJob(raw, std::move(raw->activeSend), status);
    }
    raw->release();
}

void connectionSendRun(void* rawJob) {
    auto job = std::unique_ptr<SendJob>(static_cast<SendJob*>(rawJob));
    Connection* raw = job->conn;
    raw->sendQueue.push_back(std::move(job));
    if (!raw->activeSend) pumpSend(raw);
}

} // namespace

void connectionSend(
    Connection* conn, const uint8_t* bytes, int32_t len, QuantapHTTPTCPCompleteCallback cb, void* ctx) {
    if (conn == nullptr || bytes == nullptr || len <= 0 || cb == nullptr) {
        if (cb != nullptr) cb(EINVAL, ctx);
        return;
    }
    conn->retain();
    std::unique_ptr<SendJob> job;
    {
        support::UnfairLockGuard lock(conn->sendPoolLock);
        job = std::move(conn->spareSendJob);
    }
    if (!job) job = std::make_unique<SendJob>();
    job->conn = conn;
    job->sent = 0;
    job->cb = cb;
    job->ctx = ctx;
    job->payload.assign(bytes, bytes + len);
    dispatch_async_f(conn->queue, job.release(), connectionSendRun);
}

struct ReceiveJob {
    Connection* conn = nullptr;
    int32_t minLen = 0, maxLen = 0;
    QuantapHTTPTCPReceiveCallback cb = nullptr;
    void* ctx = nullptr;
    std::vector<uint8_t> chunk;
    ssize_t total = 0;
    support::SerialReadSource readable;
};
void deliverReceive(ReceiveJob* jobRaw, int32_t error, int32_t complete) {
    auto job = std::unique_ptr<ReceiveJob>(jobRaw);
    Connection* raw = job->conn;
    if (raw->armedReceive == job.get()) raw->armedReceive = nullptr;
    job->readable.stop();
    job->cb(job->total > 0 ? job->chunk.data() : nullptr, static_cast<int32_t>(job->total), complete, error, job->ctx);
    if (job->chunk.capacity() > raw->spareReceiveBuf.capacity()) raw->spareReceiveBuf = std::move(job->chunk);
    raw->release();
}

void connectionCancelRun(void* ctx) {
    auto* conn = static_cast<Connection*>(ctx);
    if (conn->armedConnect != nullptr) finishClientConnect(conn->armedConnect, 0);
    conn->writable.stop();
    cancelTimer(conn->sendTimer);
    if (conn->activeSend) completeSendJob(conn, std::move(conn->activeSend), ECANCELED);
    while (!conn->sendQueue.empty()) {
        auto queued = std::move(conn->sendQueue.front());
        conn->sendQueue.pop_front();
        // This function's retain outlives each send job's release().
        completeSendJob(conn, std::move(queued), ECANCELED); // NOLINT(clang-analyzer-cplusplus.NewDelete)
    }
    if (conn->armedReceive != nullptr) // NOLINT(clang-analyzer-cplusplus.NewDelete)
        deliverReceive(conn->armedReceive, ECANCELED, 1);
    if (conn->queue != nullptr) {
        conn->retain();
        dispatch_async_f(conn->queue, conn, closeFdAndRelease);
    } else
        closeAtomicFd(conn->fd);
    conn->release();
}

void pumpReceive(void* ctx);

void armReadable(ReceiveJob* job) {
    if (job->readable.isActive()) return;
    const int curFd = activeFd(job->conn);
    if (curFd < 0) return deliverReceive(job, ECANCELED, 1);
    if (!job->readable.start(job->conn->queue, curFd, pumpReceive, job, nullptr)) return deliverReceive(job, EAGAIN, 1);
    job->conn->armedReceive = job;
}

void pumpReceive(void* ctx) {
    auto* job = static_cast<ReceiveJob*>(ctx);
    Connection* raw = job->conn;
    if (job->chunk.empty()) {
        if (raw->spareReceiveBuf.capacity() >= static_cast<size_t>(job->maxLen))
            job->chunk = std::move(raw->spareReceiveBuf);
        job->chunk.resize(static_cast<size_t>(job->maxLen));
    }
    for (;;) {
        const int curFd = activeFd(raw);
        if (curFd < 0) return deliverReceive(job, ECANCELED, 1);
        const ssize_t n = recv(curFd, job->chunk.data() + job->total, static_cast<size_t>(job->maxLen) - static_cast<size_t>(job->total), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (job->total >= job->minLen) return deliverReceive(job, 0, 0);
                return armReadable(job);
            }
            return deliverReceive(job, errno, 1);
        }
        if (n == 0) return deliverReceive(job, raw->cancelled.load(std::memory_order_acquire) != 0 ? ECANCELED : 0, 1);
        job->total += n;
        if (job->total >= job->maxLen || job->total >= job->minLen) return deliverReceive(job, 0, 0);
    }
}

void connectionReceive(
    Connection* conn, int32_t minLen, int32_t maxLen, QuantapHTTPTCPReceiveCallback cb, void* ctx) {
    if (conn == nullptr || cb == nullptr || minLen < 0 || maxLen < minLen) {
        if (cb != nullptr) cb(nullptr, 0, 1, EINVAL, ctx);
        return;
    }
    conn->retain();
    auto job = std::make_unique<ReceiveJob>();
    job->conn = conn;
    job->minLen = minLen;
    job->maxLen = maxLen;
    job->cb = cb;
    job->ctx = ctx;
    dispatch_async_f(conn->queue, job.release(), pumpReceive);
}
} // namespace quantap::httpWire
