#pragma once

#include "HTTPWireBridge.h"
#include "SerialQueueDispatch.hpp"
#include "UnfairLock.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <vector>

namespace quantap::httpWire {

struct Connection;
struct ClientConnectJob;
struct ReceiveJob;

struct SendJob {
    Connection* conn = nullptr;
    std::vector<uint8_t> payload;
    size_t sent = 0;
    QuantapHTTPTCPCompleteCallback cb = nullptr;
    void* ctx = nullptr;
};

struct Listener {
    dispatch_queue_t queue = nullptr;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    int listenFd = -1;
    support::SerialReadSource acceptSource;
    std::atomic<uint16_t> boundPort{0};
    uint32_t bindAddrHost = 0;
    QuantapHTTPTCPAcceptCallback acceptCb = nullptr;
    void* acceptCtx = nullptr;
};

struct Connection {
    dispatch_queue_t queue = nullptr;
    std::atomic<int> fd{-1};
    std::atomic<int32_t> refCount{1};
    std::atomic<int> cancelled{0};
    support::UnfairLock sendPoolLock;
    std::unique_ptr<SendJob> spareSendJob;
    ClientConnectJob* armedConnect = nullptr;
    std::deque<std::unique_ptr<SendJob>> sendQueue;
    std::unique_ptr<SendJob> activeSend;
    support::SerialReadSource writable;
    dispatch_source_t sendTimer = nullptr;
    ReceiveJob* armedReceive = nullptr;
    std::vector<uint8_t> spareReceiveBuf;

    void retain();
    void release();
    ~Connection();
};

Listener* listenerCreate(dispatch_queue_t queue);
void listenerDestroy(Listener* listener);
int32_t listenerSetBindAddress(Listener* listener, const char* ipv4);
uint16_t listenerStart(Listener* listener, uint16_t portHost, QuantapHTTPTCPAcceptCallback cb, void* ctx);
void listenerStop(Listener* listener);
uint16_t listenerPort(const Listener* listener);

Connection* connectionFromAccepted(int fd, dispatch_queue_t queue);
Connection* connectionClientConnect(
    const char* host,
    uint16_t portHost,
    dispatch_queue_t queue,
    QuantapHTTPTCPClientStateCallback stateCb,
    void* ctx);
void connectionCancel(Connection* conn);
void connectionSend(
    Connection* conn,
    const uint8_t* bytes,
    int32_t len,
    QuantapHTTPTCPCompleteCallback cb,
    void* ctx);
void connectionReceive(
    Connection* conn,
    int32_t minLen,
    int32_t maxLen,
    QuantapHTTPTCPReceiveCallback cb,
    void* ctx);

namespace server {

struct Server;

Server* serverCreate(dispatch_queue_t queue);
void serverDestroy(Server* server);
uint16_t serverStart(
    Server* server,
    uint16_t portHost,
    QuantapHTTPTCPRequestCallback requestCb,
    QuantapHTTPTCPRejectCallback rejectCb,
    void* ctx);
void serverStop(Server* server);
uint16_t serverPort(const Server* server);
void serverBindCallbacks(
    Server* server,
    QuantapHTTPTCPRequestCallback requestCb,
    QuantapHTTPTCPRejectCallback rejectCb,
    void* ctx);
uint16_t serverEnsure(Server* server, int32_t restart);
int32_t serverSetBindAddress(Server* server, const char* ipv4);

#ifdef QUANTAP_TEST_HOOKS
void setHeaderDeadlineSecondsForTesting(double seconds);
void serverSetRejectCallbackForTesting(Server* server, QuantapHTTPTCPRejectCallback rejectCb, void* ctx);
uint64_t testRegisterPending(Server* server, Connection* conn);
void testFireDeadline(Server* server, uint64_t connID);
size_t testPendingCount(const Server* server);
#endif

} // namespace server

} // namespace quantap::httpWire
