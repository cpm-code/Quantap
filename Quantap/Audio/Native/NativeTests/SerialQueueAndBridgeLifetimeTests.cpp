#include "Control.h"
#include "HTTPFetchBridge.h"
#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"
#include "QuantapRTLog.h"
#include "QuantapRTLogDrainBridge.h"
#include "SSDPWireBridge.h"
#include "SerialQueueDispatch.hpp"
#include "USBChainBridge.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
#include <thread>

namespace {

constexpr uint64_t kAliveMagic = 0x414C4956455F3231ULL;
constexpr uint64_t kDeadMagic = 0x444541445F323133ULL;

struct GuardedCanary {
    std::atomic<uint64_t> magic{kAliveMagic};
    std::atomic<int> hits{0};

    ~GuardedCanary() { magic.store(kDeadMagic, std::memory_order_release); }

    void touch() {
        QUANTAP_NATIVE_EXPECT_EQ(magic.load(std::memory_order_acquire), kAliveMagic);
        hits.fetch_add(1, std::memory_order_relaxed);
    }
};

struct OwnedJobPayload {
    std::atomic<int>* counter = nullptr;
    int delta = 0;
};

void runOwnedJobPayload(OwnedJobPayload* payload) {
    if (payload != nullptr && payload->counter != nullptr) {
        payload->counter->fetch_add(payload->delta, std::memory_order_relaxed);
    }
}

void testSerialQueueDispatchReentrancyAndOwnedAsync() {
    dispatch_queue_t qA = dispatch_queue_create("com.quantap.test.sq.a", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t qB = dispatch_queue_create("com.quantap.test.sq.b", DISPATCH_QUEUE_SERIAL);
    QUANTAP_NATIVE_EXPECT(qA != nullptr && qB != nullptr);

    quantap::support::tagSerialQueue(nullptr);
    QUANTAP_NATIVE_EXPECT(!quantap::support::isOnSerialQueue(nullptr));
    QUANTAP_NATIVE_EXPECT(!quantap::support::isOnSerialQueue(qA));

    quantap::support::tagSerialQueue(qA);
    quantap::support::tagSerialQueue(qB);

    int steps = 0;
    quantap::support::runSyncOnSerialQueue(nullptr, [&]() { steps += 1; });
    QUANTAP_NATIVE_EXPECT_EQ(steps, 1);

    // Off-queue sync + nested reentrant sync + nested drain on the same queue must never deadlock.
    quantap::support::runSyncOnSerialQueue(qA, [&]() {
        QUANTAP_NATIVE_EXPECT(quantap::support::isOnSerialQueue(qA));
        QUANTAP_NATIVE_EXPECT(!quantap::support::isOnSerialQueue(qB));
        steps += 10;
        quantap::support::runSyncOnSerialQueue(qA, [&]() {
            QUANTAP_NATIVE_EXPECT(quantap::support::isOnSerialQueue(qA));
            steps += 100;
        });
        quantap::support::drainSerialQueue(qA);
    });
    QUANTAP_NATIVE_EXPECT_EQ(steps, 111);

    std::atomic<int> asyncSum{0};
    quantap::support::dispatchAsyncOwned<OwnedJobPayload, runOwnedJobPayload>(
        nullptr, std::make_unique<OwnedJobPayload>(OwnedJobPayload{&asyncSum, 99}));
    quantap::support::dispatchAsyncOwned<OwnedJobPayload, runOwnedJobPayload>(
        qA, std::unique_ptr<OwnedJobPayload>{});
    quantap::support::dispatchAsyncOwned<OwnedJobPayload, runOwnedJobPayload>(
        qA, std::make_unique<OwnedJobPayload>(OwnedJobPayload{&asyncSum, 7}));
    quantap::support::dispatchAsyncOwned<OwnedJobPayload, runOwnedJobPayload>(
        qA, std::make_unique<OwnedJobPayload>(OwnedJobPayload{&asyncSum, 35}));
    quantap::support::drainSerialQueue(qA);
    quantap::support::drainSerialQueue(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(asyncSum.load(std::memory_order_acquire), 42);

    dispatch_release(qA);
    dispatch_release(qB);
}

int pcmRingReadCanary(void* dest, int maxLen, int, int, void* raw) {
    if (raw != nullptr) static_cast<GuardedCanary*>(raw)->touch();
    if (dest == nullptr || maxLen <= 0) return 0;
    const int n = maxLen > 512 ? 512 : maxLen;
    std::memset(dest, 0x2A, static_cast<size_t>(n));
    return n;
}

void pcmRingDropCanary(int32_t, double, void* raw) {
    if (raw != nullptr) static_cast<GuardedCanary*>(raw)->touch();
}

double pcmRingSecondsCanary(int32_t kind, void* raw) {
    if (raw != nullptr) static_cast<GuardedCanary*>(raw)->touch();
    return kind == 0 ? 0.25 : 0.10;
}

struct PCMServerHarness {
    QuantapPCMHTTPServer* pcm = nullptr;
};

void onPCMStreamHTTPRequest(
    QuantapHTTPTcpConnection* conn,
    int32_t,
    const char*,
    const char*,
    const char*,
    const uint8_t*,
    int32_t,
    void* raw) {
    auto* h = static_cast<PCMServerHarness*>(raw);
    if (h != nullptr && h->pcm != nullptr) {
        quantap_pcmhttp_server_serve_stream(h->pcm, conn);
    }
}

void onClientConnectedSendGET(int32_t ok, void* rawConn) {
    auto* conn = static_cast<QuantapHTTPTcpConnection*>(rawConn);
    if (ok == 0 || conn == nullptr) return;
    static constexpr const char kReq[] = "GET /stream.wav HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    quantap_http_tcp_connection_send(
        conn, reinterpret_cast<const uint8_t*>(kReq), static_cast<int32_t>(sizeof(kReq) - 1), nullptr, nullptr);
}

void testPCMHTTPServerOffQueueMidPumpDestroy() {
    for (int iter = 0; iter < 14; ++iter) {
        dispatch_queue_t srvQ = dispatch_queue_create("com.quantap.test.pcm.srv", DISPATCH_QUEUE_SERIAL);
        dispatch_queue_t cliQ = dispatch_queue_create("com.quantap.test.pcm.cli", DISPATCH_QUEUE_SERIAL);
        auto canary = std::make_unique<GuardedCanary>();

        QuantapPCMHTTPServer* pcm = quantap_pcmhttp_server_create(srvQ);
        QUANTAP_NATIVE_EXPECT(pcm != nullptr);
        quantap_pcmhttp_server_set_format(pcm, kPCMRate44100, 16, 2, 4, 4, 0);
        QuantapPCMHTTPRingOps ops{};
        ops.readFn = pcmRingReadCanary;
        ops.dropFn = pcmRingDropCanary;
        ops.secondsFn = pcmRingSecondsCanary;
        ops.ctx = canary.get();
        quantap_pcmhttp_server_set_ring_ops(pcm, ops);

        PCMServerHarness harness{pcm};
        QuantapHTTPTcpServer* wire = quantap_http_tcp_server_create(srvQ);
        const uint16_t port = quantap_http_tcp_server_start(wire, 0, onPCMStreamHTTPRequest, nullptr, &harness);
        QUANTAP_NATIVE_EXPECT(port > 0);
        quantap_pcmhttp_server_set_port(pcm, port);

        QuantapHTTPTcpConnection* client = nullptr;
        client = quantap_http_tcp_client_connect("127.0.0.1", port, cliQ, onClientConnectedSendGET, nullptr);
        if (client != nullptr) {
            static constexpr const char kReq[] = "GET /stream.wav HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
            quantap_http_tcp_connection_send(
                client, reinterpret_cast<const uint8_t*>(kReq), static_cast<int32_t>(sizeof(kReq) - 1), nullptr, nullptr);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }

        // Destroy `wire` and `pcm` OFF `srvQ` and immediately delete `canary`!
        quantap_http_tcp_server_destroy(wire);
        harness.pcm = nullptr;
        quantap_pcmhttp_server_destroy(pcm);
        canary.reset();

        if (client != nullptr) {
            quantap_http_tcp_connection_cancel(client);
            quantap_http_tcp_connection_release(client);
        }
        quantap::support::drainSerialQueue(srvQ);
        quantap::support::drainSerialQueue(cliQ);
        dispatch_release(srvQ);
        dispatch_release(cliQ);
    }
}

void onMainControlNotifyCanary(void* raw) {
    if (raw != nullptr) {
        static_cast<GuardedCanary*>(raw)->touch();
    }
}

int32_t immediateOneShotRun(void*) { return 1; }

void testControlMainNotifyAndNudgeDestroyChurn() {
    for (int iter = 0; iter < 20; ++iter) {
        auto canary = std::make_unique<GuardedCanary>();
        QuantapControl* ctrl = quantap_control_create_with_thread(
            quantapControlModeThreaded, quantapControlClockSteady, quantapControlThreadUserInteractive);
        QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
        quantap_control_set_main_notify(ctrl, onMainControlNotifyCanary, canary.get());

        for (int i = 0; i < 8; ++i) {
            quantap_control_nudge_main(ctrl);
            (void)quantap_control_post_run_detached(ctrl, immediateOneShotRun, nullptr);
        }

        // Destroy `ctrl` and immediately free `canary` while main-queue nudges are still queued!
        quantap_control_destroy(ctrl);
        canary.reset();
    }
}

void reentrantUSBStopCallback(void* raw) {
    if (raw != nullptr) static_cast<GuardedCanary*>(raw)->touch();
    quantap_usb_chain_watch_stop();
}

void onSSDPReentrantSearch(const char*, void* raw) {
    auto* browser = static_cast<QuantapSSDPBrowser*>(raw);
    if (browser != nullptr) {
        quantap_ssdp_browser_set_on_search(browser, nullptr, nullptr);
    }
}

void testReentrantCallbacksAndRTLogDrainAndHTTPFetchReject() {
    GuardedCanary usbCanary;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(reentrantUSBStopCallback, &usbCanary), 1);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(usbCanary.hits.load(std::memory_order_acquire), 1);
    quantap_usb_chain_watch_stop();

    QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
    quantap_ssdp_browser_set_on_search(browser, onSSDPReentrantSearch, browser);
    quantap_ssdp_browser_destroy(browser);

    for (int i = 0; i < 12; ++i) {
        auto canary = std::make_unique<GuardedCanary>();
        QuantapRTLogDrainBridge* bridge = quantap_rt_log_drain_bridge_create();
        quantap_rt_log_drain_bridge_set_health(
            bridge, [](void* c, const char*) { static_cast<GuardedCanary*>(c)->touch(); }, canary.get());
        quantap_rt_log_drain_bridge_set_dsp(
            bridge, [](void* c, const char*) { static_cast<GuardedCanary*>(c)->touch(); }, canary.get());
        quantap_rt_log_drain_bridge_set_probe(
            bridge, [](void* c, const QuantapRTLogRecord*) { static_cast<GuardedCanary*>(c)->touch(); }, canary.get());
        quantap_rt_log_drain_bridge_once(bridge);
        quantap_rt_log_drain_bridge_stop(bridge);
        quantap_rt_log_drain_bridge_destroy(bridge);
        canary.reset();
    }

    dispatch_queue_t fetchQ = dispatch_queue_create("com.quantap.test.fetch.reject", DISPATCH_QUEUE_SERIAL);
    quantap::support::tagSerialQueue(fetchQ);
    std::atomic<int32_t> gotError{0};
    quantap_http_fetch_get(
        "http://127.0.0.1:1/unused",
        nullptr,
        0.5,
        0,
        1,
        fetchQ,
        [](int32_t, const uint8_t*, int32_t, int32_t err, const char*, void* ctx) {
            static_cast<std::atomic<int32_t>*>(ctx)->store(err, std::memory_order_release);
        },
        &gotError);
    quantap::support::drainSerialQueue(fetchQ);
    QUANTAP_NATIVE_EXPECT_EQ(gotError.load(std::memory_order_acquire), EINVAL);
    dispatch_release(fetchQ);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SerialQueueAndBridgeLifetimeTests) {
    testSerialQueueDispatchReentrancyAndOwnedAsync();
    testPCMHTTPServerOffQueueMidPumpDestroy();
    testControlMainNotifyAndNudgeDestroyChurn();
    testReentrantCallbacksAndRTLogDrainAndHTTPFetchReject();
}
