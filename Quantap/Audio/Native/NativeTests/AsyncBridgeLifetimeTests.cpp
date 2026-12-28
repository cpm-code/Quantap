#include "AnalyserUtilityGatherBridge.h"
#include "Control.h"
#include "FormatCoordinatorBridge.h"
#include "HTTPServeBridge.h"
#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"
#include "SSDPWireBridge.h"
#include "SessionExecutionRunHandle.h"
#include "UPnPControlBridge.h"
#include "UPnPBridge.h"

#include <CoreFoundation/CoreFoundation.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_format_coordinator_test_handle_player_info(
    QuantapFormatCoordinator* coordinator, CFDictionaryRef userInfo);
#endif

namespace {

constexpr uint64_t kAliveCanary = 0x4C4956455F435458ULL;
constexpr uint64_t kDeadCanary = 0x444541445F435458ULL;

struct CanaryCallbackCtx {
    std::atomic<uint64_t> magic{kAliveCanary};
    std::atomic<int> calls{0};
    uint16_t streamPort = 0;

    ~CanaryCallbackCtx() {
        magic.store(kDeadCanary, std::memory_order_release);
    }

    void recordCall() {
        QUANTAP_NATIVE_EXPECT_EQ(magic.load(std::memory_order_acquire), kAliveCanary);
        calls.fetch_add(1, std::memory_order_relaxed);
    }
};

void noopDrain(void*) {}

void drainQueue(dispatch_queue_t q) {
    dispatch_sync_f(q, nullptr, noopDrain);
}

void vuTickCanary(void* raw) {
    if (raw != nullptr) {
        static_cast<CanaryCallbackCtx*>(raw)->recordCall();
    }
}

void testAnalyserUtilityPumpMidFlightDestroyDoesNotTouchFreedContext() {
    dispatch_queue_t vuQ = dispatch_queue_create("com.quantap.test.vu.lifetime", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_t specQ = dispatch_queue_create("com.quantap.test.spec.lifetime", DISPATCH_QUEUE_SERIAL);
    QUANTAP_NATIVE_EXPECT(vuQ != nullptr && specQ != nullptr);

    for (int iter = 0; iter < 24; ++iter) {
        auto ctx = std::make_unique<CanaryCallbackCtx>();
        QuantapAnalyserUtilityPump* pump = quantap_analyser_utility_pump_create();
        QUANTAP_NATIVE_EXPECT(pump != nullptr);
        quantap_analyser_utility_pump_set_tap_vu_tick(pump, vuTickCanary, ctx.get());
        quantap_analyser_utility_pump_set_spectrum_tick(pump, vuTickCanary, ctx.get());
        quantap_analyser_utility_pump_start_tap_vu(pump, vuQ);
        quantap_analyser_utility_pump_start_spectrum(pump, specQ);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        // Destroy without draining queues to verify cancel + alive flag.
        quantap_analyser_utility_pump_destroy(pump);
        ctx.reset();
        drainQueue(vuQ);
        drainQueue(specQ);
    }

    dispatch_release(vuQ);
    dispatch_release(specQ);
}

void onFormatPlayerInfoCanary(void* raw, const QuantapMusicPlayerInfo*) {
    if (raw != nullptr) {
        static_cast<CanaryCallbackCtx*>(raw)->recordCall();
    }
}

void onFormatPlaybackCanary(void* raw, int) {
    if (raw != nullptr) {
        static_cast<CanaryCallbackCtx*>(raw)->recordCall();
    }
}

void releaseFormatCanary(void* raw) {
    auto owned = std::unique_ptr<CanaryCallbackCtx>(static_cast<CanaryCallbackCtx*>(raw));
}

void testFormatCoordinatorConcurrentNotifyAndImmediateDestroy() {
#if QUANTAP_TEST_HOOKS
    const void* keys[] = {CFSTR("Player State"), CFSTR("Name"), CFSTR("Artist")};
    const void* values[] = {CFSTR("Playing"), CFSTR("Track A"), CFSTR("Artist A")};
    CFDictionaryRef info = CFDictionaryCreate(
        kCFAllocatorDefault,
        keys,
        values,
        3,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    QUANTAP_NATIVE_EXPECT(info != nullptr);

    for (int iter = 0; iter < 16; ++iter) {
        dispatch_queue_t q = dispatch_queue_create("com.quantap.test.fc.asan", DISPATCH_QUEUE_SERIAL);
        auto infoCtx = std::make_unique<CanaryCallbackCtx>();
        auto playCtx = std::make_unique<CanaryCallbackCtx>();
        QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
        quantap_format_coordinator_set_on_player_info(fc, onFormatPlayerInfoCanary, infoCtx.release(), releaseFormatCanary);
        quantap_format_coordinator_set_on_playback_change(fc, onFormatPlaybackCanary, playCtx.release(), releaseFormatCanary);
        quantap_format_coordinator_start(fc, q);

        std::thread producer([fc, info]() {
            for (int i = 0; i < 20; ++i) {
                quantap_format_coordinator_test_handle_player_info(fc, info);
                (void)quantap_format_coordinator_apply_playback(fc, i % 2);
            }
        });
        producer.join();

        // Immediate destroy while queued apply blocks are pending on `q`.
        quantap_format_coordinator_destroy(fc);
        drainQueue(q);
        dispatch_release(q);
    }
    CFRelease(info);
#endif
}

struct StreamLoopbackServer {
    dispatch_queue_t queue = nullptr;
    QuantapHTTPTcpServer* server = nullptr;
    uint16_t port = 0;
};

void onStreamServerRequest(
    QuantapHTTPTcpConnection* conn,
    int32_t,
    const char*,
    const char*,
    const char*,
    const uint8_t*,
    int32_t,
    void*) {
    static constexpr const char kResponse[] =
        "HTTP/1.1 200 OK\r\nContent-Type: audio/L16;rate=44100;channels=2\r\nConnection: close\r\n\r\n"
        "RIFF\x24\x08\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00\x02\x00\x44\xac\x00\x00\x10\xb1\x02\x00\x04\x00\x10\x00"
        "data\x00\x08\x00\x00"
        "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF";
    quantap_http_tcp_connection_send(
        conn, reinterpret_cast<const uint8_t*>(kResponse), static_cast<int32_t>(sizeof(kResponse) - 1), nullptr, nullptr);
}

int32_t onDMRCanaryEvent(int32_t kind, const QuantapDMREvent*, void* raw) {
    if (raw == nullptr) return 0;
    auto* ctx = static_cast<CanaryCallbackCtx*>(raw);
    ctx->recordCall();
    if (kind == quantapDMREventStreamPort) {
        return static_cast<int32_t>(ctx->streamPort);
    }
    if (kind == quantapDMREventReset) {
        return 4;
    }
    return 0;
}

void onDummySinkConnComplete(int32_t, void*) {}

void testDMRRendererPullDestroyMidStreamDoesNotUseAfterFree() {
    StreamLoopbackServer srv{};
    srv.queue = dispatch_queue_create("com.quantap.test.dmr.srv", DISPATCH_QUEUE_SERIAL);
    srv.server = quantap_http_tcp_server_create(srv.queue);
    srv.port = quantap_http_tcp_server_start(srv.server, 0, onStreamServerRequest, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(srv.port > 0);

    const std::string uri = "http://127.0.0.1:" + std::to_string(srv.port) + "/stream.wav";
    const std::string setURIBody =
        "<u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
        "<InstanceID>0</InstanceID><CurrentURI>" +
        uri + "</CurrentURI><CurrentURIMetaData></CurrentURIMetaData></u:SetAVTransportURI>";
    const std::string playBody =
        "<u:Play xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
        "<InstanceID>0</InstanceID><Speed>1</Speed></u:Play>";

    for (int iter = 0; iter < 16; ++iter) {
        dispatch_queue_t pullQ = dispatch_queue_create("com.quantap.test.dmr.pull", DISPATCH_QUEUE_SERIAL);
        auto ctx = std::make_unique<CanaryCallbackCtx>();
        ctx->streamPort = srv.port;
        QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(pullQ, onDMRCanaryEvent, ctx.get());
        QUANTAP_NATIVE_EXPECT(dmr != nullptr);

        QuantapHTTPTcpConnection* soapConn = quantap_http_tcp_client_connect(
            "127.0.0.1", srv.port, pullQ, onDummySinkConnComplete, nullptr);
        if (soapConn != nullptr) {
            quantap_dmr_renderer_handle(
                dmr,
                quantapHTTPMethodPost,
                "/AVTransport/control",
                "\"urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI\"",
                reinterpret_cast<const uint8_t*>(setURIBody.data()),
                static_cast<int32_t>(setURIBody.size()),
                "127.0.0.1",
                "http://127.0.0.1",
                "test-uuid",
                soapConn);
            quantap_dmr_renderer_handle(
                dmr,
                quantapHTTPMethodPost,
                "/AVTransport/control",
                "\"urn:schemas-upnp-org:service:AVTransport:1#Play\"",
                reinterpret_cast<const uint8_t*>(playBody.data()),
                static_cast<int32_t>(playBody.size()),
                "127.0.0.1",
                "http://127.0.0.1",
                "test-uuid",
                soapConn);
            std::this_thread::sleep_for(std::chrono::milliseconds(iter % 3));
            quantap_http_tcp_connection_cancel(soapConn);
            quantap_http_tcp_connection_release(soapConn);
        }

        // Destroy off `pullQ` and immediately free `ctx` while pull TCP connect/read may be in flight.
        quantap_dmr_renderer_destroy(dmr);
        ctx.reset();
        drainQueue(pullQ);
        dispatch_release(pullQ);
    }

    quantap_http_tcp_server_stop(srv.server);
    quantap_http_tcp_server_destroy(srv.server);
    drainQueue(srv.queue);
    dispatch_release(srv.queue);
}

void onSSDPSearchCanary(const char*, void* raw) {
    if (raw != nullptr) static_cast<CanaryCallbackCtx*>(raw)->recordCall();
}

void onSSDPRendererCanary(const char*, const char*, const char*, const char*, const char*, const char*, void* raw) {
    if (raw != nullptr) static_cast<CanaryCallbackCtx*>(raw)->recordCall();
}

void onSSDPDatagramCanary(const uint8_t*, int, const char*, void* raw) {
    if (raw != nullptr) static_cast<CanaryCallbackCtx*>(raw)->recordCall();
}

void testSSDPBrowserAndAdvertiserConcurrentRebindAndDestroy() {
    static constexpr const char kDatagram[] =
        "HTTP/1.1 200 OK\r\n"
        "LOCATION: http://127.0.0.1:9/description.xml\r\n"
        "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
        "USN: uuid:other-device::urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";

    for (int iter = 0; iter < 12; ++iter) {
        auto ctx = std::make_unique<CanaryCallbackCtx>();
        QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
        QuantapSSDPAdvertiser* adv = quantap_ssdp_advertiser_create();
        quantap_ssdp_browser_set_on_search(browser, onSSDPSearchCanary, ctx.get());
        quantap_ssdp_browser_set_on_renderer(browser, "own-uuid-1", onSSDPRendererCanary, ctx.get());
        quantap_ssdp_advertiser_set_on_datagram(adv, onSSDPDatagramCanary, ctx.get());
        quantap_ssdp_advertiser_set_role(adv, 1, "own-uuid-1", "http://127.0.0.1:8080/description.xml");

        quantap_ssdp_browser_ingest(
            browser,
            reinterpret_cast<const uint8_t*>(kDatagram),
            static_cast<int>(sizeof(kDatagram) - 1),
            "127.0.0.1");
        quantap_ssdp_browser_set_on_renderer(
            browser, "own-uuid-rebound-longer-string-to-force-alloc", onSSDPRendererCanary, ctx.get());

        quantap_ssdp_advertiser_destroy(adv);
        quantap_ssdp_browser_destroy(browser);
        ctx.reset();
    }
}

int32_t waitPollFalse(void*) { return 0; }
void waitReleaseCanary(void* raw) {
    auto owned = std::unique_ptr<CanaryCallbackCtx>(static_cast<CanaryCallbackCtx*>(raw));
}

void testThreadedControlLoopAndRunHandleMidFlightTeardown() {
    for (int iter = 0; iter < 20; ++iter) {
        QuantapControl* ctrl = quantap_control_create_with_thread(
            quantapControlModeThreaded, quantapControlClockSteady, quantapControlThreadUserInteractive);
        QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
        QuantapSessionExecutionRunHandle* run = quantap_session_execution_run_handle_create();
        QUANTAP_NATIVE_EXPECT(run != nullptr);

        QuantapGridHuntApplyWakePlan plan{};
        plan.count = 1;
        plan.ops[0] = quantapGridHuntApplyWakeOpTickProveRelease;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_session_execution_run_handle_begin(
                run, quantapSessionExecutionPlanGridHuntApplyWake, 1, &plan, sizeof(plan)),
            1);
        (void)quantap_control_post_session_execution_step(ctrl, run, 1);

        auto waitCtx = std::make_unique<CanaryCallbackCtx>();
        if (quantap_control_post_wait(
                ctrl, waitPollFalse, waitReleaseCanary, waitCtx.get(), 1000000, 50000000, 2) == 0) {
            waitCtx.reset();
        } else {
            [[maybe_unused]] CanaryCallbackCtx* ownedByWait = waitCtx.release();
        }
        (void)quantap_control_cancel_wait(ctrl, 2);

        // Destroy threaded control loop first (joins worker), then run handle.
        quantap_control_destroy(ctrl);
        quantap_session_execution_run_handle_destroy(run);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AsyncBridgeLifetimeTests) {
    testAnalyserUtilityPumpMidFlightDestroyDoesNotTouchFreedContext();
    testFormatCoordinatorConcurrentNotifyAndImmediateDestroy();
    testDMRRendererPullDestroyMidStreamDoesNotUseAfterFree();
    testSSDPBrowserAndAdvertiserConcurrentRebindAndDestroy();
    testThreadedControlLoopAndRunHandleMidFlightTeardown();
}
