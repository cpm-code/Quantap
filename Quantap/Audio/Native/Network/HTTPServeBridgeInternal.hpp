#pragma once

#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"

#include <dispatch/dispatch.h>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct QuantapPCMHTTPServer {
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    dispatch_queue_t queue = nullptr;
    QuantapPCMHTTPRingOps ring{};
    double rate = 0;
    int bits = 16;
    int channels = 2;
    int contentBpf = 4;
    int ringBpf = 4;
    int isFloat = 0;
    int streamBody = 0;
    int wavUnknown = 0;
    int chunked = 0;
    double preroll = 0;
    uint16_t port = 0;
    char didlTitle[256] = {};
    char didlArtist[256] = {};
    char sourceProtocol[4096] = {};
    char serverUUID[80] = {};
    char friendly[80] = {};
    char manufacturer[80] = {};
    QuantapHTTPTcpConnection* live = nullptr;
    std::atomic<int> hasLive{0};
    uint64_t generation = 0;
    std::atomic<double> sendBudgetAt{0};
    int64_t sendBudgetBytes = 0;
    std::atomic<double> lastChunkAt{-1e15};
    std::atomic<double> lastPumpAt{-1e15};
    std::atomic<int> clients{0};
    std::atomic<int64_t> bytesSent{0};
    std::vector<uint8_t> scratch;
};

struct QuantapPCMHTTPPumpJob {
    QuantapPCMHTTPServer* server = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    dispatch_queue_t serverQueue = nullptr;
    QuantapHTTPTcpConnection* conn = nullptr;
    bool ownsConn = false;
    uint64_t generation = 0;
    int32_t bytes = 0;
    int32_t callbackStatus = 0;

    QuantapPCMHTTPPumpJob() = default;
    QuantapPCMHTTPPumpJob(
        QuantapPCMHTTPServer* serverIn,
        std::shared_ptr<std::atomic<bool>> aliveIn,
        dispatch_queue_t queueIn,
        QuantapHTTPTcpConnection* connIn,
        uint64_t generationIn,
        int32_t bytesIn)
        : server(serverIn),
          alive(std::move(aliveIn)),
          serverQueue(queueIn),
          conn(connIn),
          generation(generationIn),
          bytes(bytesIn) {
        if (serverQueue != nullptr) dispatch_retain(serverQueue);
    }
    QuantapPCMHTTPPumpJob(const QuantapPCMHTTPPumpJob&) = delete;
    QuantapPCMHTTPPumpJob& operator=(const QuantapPCMHTTPPumpJob&) = delete;
    ~QuantapPCMHTTPPumpJob() {
        if (ownsConn && conn != nullptr) {
            quantap_http_tcp_connection_release(conn);
            conn = nullptr;
        }
        if (serverQueue != nullptr) {
            dispatch_release(serverQueue);
            serverQueue = nullptr;
        }
    }

    void setServerQueue(dispatch_queue_t queueIn) {
        if (queueIn == serverQueue) return;
        if (queueIn != nullptr) dispatch_retain(queueIn);
        if (serverQueue != nullptr) dispatch_release(serverQueue);
        serverQueue = queueIn;
    }
};

#include <string>

namespace quantap_serve {

inline void assertServerQueue(const QuantapPCMHTTPServer* server) {
#if defined(DEBUG) && DEBUG
    if (server != nullptr && server->queue != nullptr) {
        dispatch_assert_queue(server->queue);
    }
#else
    (void)server;
#endif
}

struct DescWrite {
    const char* type;
    const char* name;
    const char* uuid;
    const char* base;
    const char* maker;
    const char* packed;
    int packedLen;
};

void sendPayload(
    QuantapHTTPTcpConnection* conn,
    int status,
    const char* reason,
    const char* content_type,
    const char* extras,
    const char* body,
    int body_len,
    int head_only);
void sendXML(QuantapHTTPTcpConnection* conn, const char* body, int status, int head_only);
void sendSOAP(QuantapHTTPTcpConnection* conn, const char* service, int action, const char* inner);
void sendFaultFor(QuantapHTTPTcpConnection* conn, int action);
void sendFaultKind(QuantapHTTPTcpConnection* conn, int kind);
void sendMethodNotAllowed(QuantapHTTPTcpConnection* conn);
std::string xmlSized(int (*write)(char*, int, void*), void* ctx);
int writeFault(char* out, int cap, void* ctx);
int writeDesc(char* out, int cap, void* ctx);
void packPairs(std::vector<char>& blob, const char* const* fields, int count);
void sendSCPD(
    QuantapHTTPTcpConnection* conn,
    const int* actions,
    int actionCount,
    const char* const* state,
    int stateCount,
    int head_only);
void handleConnectionManagerSOAP(
    QuantapHTTPTcpConnection* conn,
    const char* service,
    int action,
    const std::string& xml,
    const char* protocolInfo,
    int isSink);
void handleConnectionManager(
    QuantapPCMHTTPServer* server, int action, const std::string& xml, QuantapHTTPTcpConnection* conn);

} // namespace quantap_serve
