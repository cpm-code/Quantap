#include "HTTPFetchDoor.h"
#include "SSDPWireDoorInternal.hpp"
#include "SerialQueueSources.hpp"
#include "UPnPControlDoor.h"
#include "UPnPDoor.h"

#include <dispatch/dispatch.h>

#include <atomic>
#include <memory>
#include <set>

using namespace quantap::ssdp;

struct QuantapSSDPBrowser {
    quantap::support::OwnedSerialQueue queue{"com.quantap.ssdp"};
    int32_t fd = -1;
    quantap::support::SerialReadSource readSource;
    uint64_t generation = 0;
    std::string prefer;
    QuantapSSDPTextFn onSearch = nullptr;
    void* searchCtx = nullptr;
    QuantapSSDPRendererFn onRenderer = nullptr;
    void* rendererCtx = nullptr;
    std::string ownUUID;
    std::set<std::string> started;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};

struct DescriptionFetch {
    QuantapSSDPBrowser* browser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    uint64_t generation = 0;
    std::string location;
};

struct BrowserWork {
    QuantapSSDPBrowser* browser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    int reset = 0;
    std::string prefer;
    std::vector<uint8_t> data;
    std::string sourceHost;
    uint64_t generation = 0;
    int32_t fd = -1;
    int kind = 0; // 0 search, 1 ingest, 2 resend, 3 stop
};

static void browserCloseLocked(QuantapSSDPBrowser* b) {
    b->fd = -1;
    b->readSource.stop();
}

static void browserEmit(QuantapSSDPBrowser* b, const char* line) {
    if (b->onSearch != nullptr && line != nullptr) b->onSearch(line, b->searchCtx);
}

static void browserSendMSearch(QuantapSSDPBrowser* b, int32_t fd) {
    sendOnNics(fd, msearchPacket(), b->prefer.c_str());
}

static void browserDescriptionFetched(
    int32_t status, const uint8_t* body, int32_t bodyLen, int32_t error, void* ctx) {
    auto job = std::unique_ptr<DescriptionFetch>(static_cast<DescriptionFetch*>(ctx));
    if (!job->alive || !job->alive->load(std::memory_order_acquire)) return;
    QuantapSSDPBrowser* b = job->browser;
    if (b->generation != job->generation) return;
    const int bodyBytes = body == nullptr ? 0 : bodyLen;
    if (quantap_ssdp_description_fetch_keeps_claim(error, status, bodyBytes) == 0) {
        b->started.erase(job->location);
        return;
    }
    constexpr int kCap = 512;
    char name[kCap], control[kCap], cm[kCap], rc[kCap], udn[kCap];
    int accepted = 0;
    if (b->onRenderer != nullptr && body != nullptr) {
        const std::string xml(reinterpret_cast<const char*>(body), static_cast<size_t>(bodyLen));
        accepted = quantap_upnp_device_renderer(
                       xml.c_str(),
                       bodyLen,
                       job->location.c_str(),
                       b->ownUUID.c_str(),
                       name,
                       control,
                       cm,
                       rc,
                       udn,
                       kCap) != 0
                       ? 1
                       : 0;
        if (quantap_ssdp_description_keeps_slot(accepted) != 0) {
            b->onRenderer(name, job->location.c_str(), control, cm, rc, udn, b->rendererCtx);
            return;
        }
    }
    b->started.erase(job->location);
}

static void browserFetchDescription(QuantapSSDPBrowser* b, const char* location) {
    const bool already = b->started.count(location) != 0;
    if (quantap_ssdp_should_fetch_description(already ? 1 : 0, static_cast<int>(b->started.size())) == 0) return;
    b->started.insert(location);
    auto job = std::make_unique<DescriptionFetch>(DescriptionFetch{b, b->alive, b->generation, location});
    quantap_http_fetch_get(
        location,
        nullptr,
        quantap_ssdp_description_resource_seconds(),
        quantap_ssdp_max_description_bytes(),
        1,
        b->queue,
        browserDescriptionFetched,
        job.release());
}

static void browserIngestLocked(
    QuantapSSDPBrowser* b, const uint8_t* data, int len, const char* sourceHost) {
    if (data == nullptr || len <= 0) return;
    if (quantap_ssdp_datagram_text_ok(len) == 0) return;
    std::string text(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
    char loc[1024] = {};
    if (headerValue(text.c_str(), "location", loc, 1024) == 0 || loc[0] == 0) return;
    // http/https only; host must match source when provided.
    if (std::strncmp(loc, "http://", 7) != 0 && std::strncmp(loc, "https://", 8) != 0) return;
    if (sourceHost != nullptr && sourceHost[0] != 0) {
        const char* start = std::strstr(loc, "://");
        start = start ? start + 3 : loc;
        // Reject userinfo (`user@host`) in authority to prevent SSRF host-check bypasses.
        for (const char* p = start; *p != 0 && *p != '/' && *p != '?' && *p != '#'; ++p) {
            if (*p == '@') return;
        }
        char host[256] = {};
        int n = 0;
        while (start[n] && start[n] != '/' && start[n] != ':' && start[n] != '?' && start[n] != '#' && n < 255) {
            host[n] = start[n];
            ++n;
        }
        host[n] = 0;
        if (quantap_ssdp_hosts_match(host, sourceHost) == 0) return;
    }
    browserFetchDescription(b, loc);
}

static void browserReadFired(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    if (b == nullptr || !b->alive->load(std::memory_order_acquire) || b->fd < 0) return;
    uint8_t buf[2048];
    QuantapSSDPWireSockaddrIn from{};
    uint32_t fromLen = 0;
    const int32_t got = quantap_ssdp_wire_recvfrom_datagram(b->fd, buf, 2048, &from, &fromLen);
    if (got <= 0) return;
    char host[64] = {};
    hostFrom(from, host, 64);
    if (host[0] == 0) return;
    browserIngestLocked(b, buf, got, host);
}

static void browserResendFired(BrowserWork* work) {
    if (work != nullptr && work->alive && work->alive->load(std::memory_order_acquire)) {
        auto* b = work->browser;
        if (b != nullptr && b->generation == work->generation && b->fd == work->fd && work->fd >= 0) {
            browserSendMSearch(b, work->fd);
        }
    }
}

static void browserStopSearchFired(BrowserWork* work) {
    if (work != nullptr && work->alive && work->alive->load(std::memory_order_acquire)) {
        auto* b = work->browser;
        if (b != nullptr && b->generation == work->generation) browserCloseLocked(b);
    }
}

static void browserSearchLocked(BrowserWork* work) {
    if (work == nullptr || !work->alive || !work->alive->load(std::memory_order_acquire)) {
        return;
    }
    auto* b = work->browser;
    b->prefer = work->prefer;
    browserCloseLocked(b);
    b->generation += 1;
    b->started.clear();
    const uint64_t generation = b->generation;
    QuantapLANIPv4 nics[32];
    const int n = copyActiveNics(b->prefer.c_str(), nics, 32);
    if (n <= 0) {
        if (!b->prefer.empty()) {
            char line[256];
            std::snprintf(
                line,
                sizeof(line),
                "SSDP skipped — %s is not up. Plug the adapter or pick All attached networks.",
                b->prefer.c_str());
            browserEmit(b, line);
        } else {
            browserEmit(b, "SSDP M-SEARCH MediaRenderer — no IPv4 multicast NIC.");
        }
        return;
    }
    const int32_t fd = quantap_ssdp_wire_create_bound_udp(0);
    if (fd < 0) {
        browserEmit(b, "SSDP search failed — could not open UDP");
        return;
    }
    quantap_ssdp_wire_set_multicast_ttl(fd, 4);
    if (!b->readSource.start(b->queue, fd, browserReadFired, b, quantap_ssdp_wire_close_fd)) {
        browserEmit(b, "SSDP search failed — could not arm UDP read source");
        return;
    }
    b->fd = fd;
    browserSendMSearch(b, fd);
    std::string nicsText;
    for (int i = 0; i < n; ++i) {
        if (i) nicsText += ", ";
        nicsText += nics[i].name;
        nicsText += " ";
        nicsText += nics[i].ip;
    }
    char line[512];
    std::snprintf(line, sizeof(line), "SSDP M-SEARCH MediaRenderer on %s.", nicsText.c_str());
    browserEmit(b, line);
    auto resend = std::make_unique<BrowserWork>();
    resend->browser = b;
    resend->alive = b->alive;
    resend->generation = generation;
    resend->fd = fd;
    quantap::support::dispatchAfterOwned<BrowserWork, browserResendFired>(
        dispatch_time(DISPATCH_TIME_NOW, 400 * NSEC_PER_MSEC), b->queue, std::move(resend));
    auto stop = std::make_unique<BrowserWork>();
    stop->browser = b;
    stop->alive = b->alive;
    stop->generation = generation;
    quantap::support::dispatchAfterOwned<BrowserWork, browserStopSearchFired>(
        dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), b->queue, std::move(stop));
}

static void browserStopLocked(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    b->generation += 1;
    b->started.clear();
    browserCloseLocked(b);
}

static void browserDestroyClose(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    b->alive->store(false, std::memory_order_release);
    b->onSearch = nullptr;
    b->searchCtx = nullptr;
    b->onRenderer = nullptr;
    b->rendererCtx = nullptr;
    browserCloseLocked(b);
}

static void browserIngestWork(BrowserWork* work) {
    if (work != nullptr && work->alive && work->alive->load(std::memory_order_acquire)) {
        browserIngestLocked(
            work->browser,
            work->data.data(),
            static_cast<int>(work->data.size()),
            work->sourceHost.empty() ? nullptr : work->sourceHost.c_str());
    }
}

QuantapSSDPBrowser* quantap_ssdp_browser_create(void) { return std::make_unique<QuantapSSDPBrowser>().release(); }

void quantap_ssdp_browser_destroy(QuantapSSDPBrowser* browser) {
    if (browser == nullptr) return;
    browser->alive->store(false, std::memory_order_release);
    quantap::support::runSyncOnSerialQueue(browser->queue.get(), [&]() { browserDestroyClose(browser); });
    auto owned = std::unique_ptr<QuantapSSDPBrowser>(browser);
}

void quantap_ssdp_browser_set_on_search(
    QuantapSSDPBrowser* browser, QuantapSSDPTextFn fn, void* ctx) {
    if (browser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(browser->queue, [&]() {
        browser->onSearch = fn;
        browser->searchCtx = ctx;
    });
}

void quantap_ssdp_browser_set_on_renderer(
    QuantapSSDPBrowser* browser, const char* own_uuid, QuantapSSDPRendererFn fn, void* ctx) {
    if (browser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(browser->queue, [&]() {
        browser->ownUUID = own_uuid != nullptr ? own_uuid : "";
        browser->onRenderer = fn;
        browser->rendererCtx = ctx;
    });
}

void quantap_ssdp_browser_search(
    QuantapSSDPBrowser* browser, const char* prefer_bsd) {
    if (browser == nullptr) return;
    auto work = std::make_unique<BrowserWork>();
    work->browser = browser;
    work->alive = browser->alive;
    work->prefer = prefer_bsd != nullptr ? prefer_bsd : "";
    quantap::support::dispatchAsyncOwned<BrowserWork, browserSearchLocked>(
        browser->queue, std::move(work));
}

void quantap_ssdp_browser_stop(QuantapSSDPBrowser* browser) {
    if (browser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(browser->queue.get(), [&]() { browserStopLocked(browser); });
}

void quantap_ssdp_browser_ingest(
    QuantapSSDPBrowser* browser, const uint8_t* data, int len, const char* source_host) {
    if (browser == nullptr || data == nullptr || len <= 0) return;
    auto work = std::make_unique<BrowserWork>();
    work->browser = browser;
    work->alive = browser->alive;
    work->data.assign(data, data + len);
    work->sourceHost = source_host != nullptr ? source_host : "";
    quantap::support::dispatchAsyncOwned<BrowserWork, browserIngestWork>(
        browser->queue, std::move(work));
}
