#include "HTTPFetchBridge.h"
#include "SSDPWireBridgeInternal.hpp"
#include "SerialQueueSources.hpp"
#include "UPnPControlBridge.h"
#include "UPnPBridge.h"

#include <dispatch/dispatch.h>

#include <arpa/inet.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>

using namespace quantap::ssdp;

struct RejectedLocation {
    uint64_t retryAfterNs = 0;
    int attempts = 0;
};

struct QuantapSSDPBrowser {
    quantap::support::OwnedSerialQueue queue{"com.quantap.ssdp"};
    int32_t fd = -1;
    int32_t notifyFd = -1;
    quantap::support::SerialReadSource readSource;
    quantap::support::SerialReadSource notifyReadSource;
    uint64_t generation = 0;
    std::string prefer;
    QuantapSSDPTextFn onSearch = nullptr;
    void* searchCtx = nullptr;
    QuantapSSDPRendererFn onRenderer = nullptr;
    void* rendererCtx = nullptr;
    QuantapSSDPTextFn onByeBye = nullptr;
    void* byeByeCtx = nullptr;
    std::string ownUUID;
    std::set<std::string> started;
    std::unordered_map<std::string, RejectedLocation> rejectedLocations;
    std::deque<std::string> rejectedLocationOrder;
    std::map<std::string, std::string> udnLocation;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};

struct DescriptionFetch {
    QuantapSSDPBrowser* browser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    uint64_t generation = 0;
    std::string location;
    std::string usn;
};

struct BrowserWork {
    QuantapSSDPBrowser* browser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    std::string prefer;
    std::vector<uint8_t> data;
    std::string sourceHost;
    uint64_t generation = 0;
    int32_t fd = -1;
};

static void browserEmit(QuantapSSDPBrowser* b, const char* line);
static void browserNotifyReadFired(void* ctx);

static void browserCloseSearchLocked(QuantapSSDPBrowser* b) {
    b->fd = -1;
    b->readSource.stop();
}

static void browserCloseNotifyLocked(QuantapSSDPBrowser* b) {
    b->notifyFd = -1;
    b->notifyReadSource.stop();
}

static void browserCloseLocked(QuantapSSDPBrowser* b) {
    browserCloseSearchLocked(b);
    browserCloseNotifyLocked(b);
}

static void browserOpenNotifyLocked(QuantapSSDPBrowser* b) {
    if (b->notifyFd >= 0) return;
    const int32_t fd = quantap_ssdp_wire_create_bound_udp(1900);
    if (fd < 0) {
        browserEmit(b, "SSDP notify listen failed — could not bind UDP 1900");
        return;
    }
    QuantapLANIPv4 nics[32];
    const int n = copyActiveNics(b->prefer.c_str(), nics, 32);
    int joined = 0;
    for (int i = 0; i < n; ++i) {
        if (quantap_ssdp_wire_join_group(fd, nics[i].inAddr) != 0) joined += 1;
    }
    if (joined == 0) {
        quantap_ssdp_wire_close_fd(fd);
        browserEmit(b, "SSDP notify listen failed — could not join multicast");
        return;
    }
    if (!b->notifyReadSource.start(b->queue, fd, browserNotifyReadFired, b, quantap_ssdp_wire_close_fd)) {
        browserEmit(b, "SSDP notify listen failed — could not arm UDP read source");
        return;
    }
    b->notifyFd = fd;
}

static void browserEmit(QuantapSSDPBrowser* b, const char* line) {
    if (b->onSearch != nullptr && line != nullptr) b->onSearch(line, b->searchCtx);
}

static void browserSendMSearch(QuantapSSDPBrowser* b, int32_t fd) {
    sendOnNics(fd, msearchPacket(), b->prefer.c_str());
}

constexpr size_t kMaxRejectedLocations = 256;
constexpr uint64_t kPermanentRejectNs = std::numeric_limits<uint64_t>::max();

static uint64_t ssdpNowNs() {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

static void browserRejectLocationLocked(
    QuantapSSDPBrowser* b, const std::string& location, bool transient, uint64_t nowNs = 0) {
    auto existing = b->rejectedLocations.find(location);
    int attempts = 1;
    if (existing != b->rejectedLocations.end()) {
        attempts = std::min(existing->second.attempts + 1, 8);
    } else {
        if (b->rejectedLocations.size() >= kMaxRejectedLocations) {
            while (!b->rejectedLocationOrder.empty()) {
                std::string oldest = std::move(b->rejectedLocationOrder.front());
                b->rejectedLocationOrder.pop_front();
                if (b->rejectedLocations.erase(oldest) != 0) break;
            }
        }
        b->rejectedLocationOrder.push_back(location);
    }
    uint64_t retryAfterNs = kPermanentRejectNs;
    if (transient) {
        // Transient fetch errors during renderer boot/standby back off (5s -> 15s -> 45s -> 60s cap).
        static constexpr uint64_t kBackoffSec[] = {5ULL, 15ULL, 45ULL, 60ULL};
        const size_t idx = std::min<size_t>(static_cast<size_t>(attempts - 1), 3u);
        const uint64_t baseNs = nowNs != 0 ? nowNs : ssdpNowNs();
        retryAfterNs = baseNs + kBackoffSec[idx] * 1'000'000'000ULL;
    }
    b->rejectedLocations[location] = RejectedLocation{retryAfterNs, attempts};
}

static bool browserLocationBlockedLocked(
    const QuantapSSDPBrowser* b, const std::string& location, uint64_t nowNs = 0) {
    const auto it = b->rejectedLocations.find(location);
    if (it == b->rejectedLocations.end()) return false;
    if (it->second.retryAfterNs == kPermanentRejectNs) return true;
    const uint64_t curNs = nowNs != 0 ? nowNs : ssdpNowNs();
    return curNs < it->second.retryAfterNs;
}

static void browserClearRejectedLocationsLocked(QuantapSSDPBrowser* b) {
    b->rejectedLocations.clear();
    b->rejectedLocationOrder.clear();
}

static void browserDescriptionFetched(
    int32_t status, const uint8_t* body, int32_t bodyLen, int32_t error, const char*, void* ctx) {
    auto job = std::unique_ptr<DescriptionFetch>(static_cast<DescriptionFetch*>(ctx));
    if (!job->alive || !job->alive->load(std::memory_order_acquire)) return;
    QuantapSSDPBrowser* b = job->browser;
    if (b->generation != job->generation) return;
    const int bodyBytes = body == nullptr ? 0 : bodyLen;
    if (quantap_ssdp_description_fetch_keeps_claim(error, status, bodyBytes) == 0) {
        browserRejectLocationLocked(b, job->location, true);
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
            b->rejectedLocations.erase(job->location);
            std::erase(b->rejectedLocationOrder, job->location);
            if (udn[0] == 0) quantap_ssdp_copy_udn_or_usn(udn, job->usn.c_str(), udn, kCap);
            if (udn[0] != 0) b->udnLocation[udn] = job->location;
            b->onRenderer(name, job->location.c_str(), control, cm, rc, udn, b->rendererCtx);
            return;
        }
    }
    browserRejectLocationLocked(b, job->location, false);
    b->started.erase(job->location);
}

void quantap_ssdp_copy_udn_or_usn(const char* udn, const char* usn, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    out[0] = 0;
    const char* src = (udn != nullptr && udn[0] != 0) ? udn : usn;
    if (src == nullptr || src[0] == 0) return;
    std::string value(src);
    if (udn == nullptr || udn[0] == 0) {
        const auto sep = value.find("::");
        if (sep != std::string::npos) value.resize(sep);
    }
    if (value.size() >= static_cast<size_t>(cap)) value.resize(static_cast<size_t>(cap) - 1);
    std::memcpy(out, value.c_str(), value.size() + 1);
}

static void browserFetchDescription(QuantapSSDPBrowser* b, const char* location, const char* usn) {
    if (browserLocationBlockedLocked(b, location)) return;
    const bool already = b->started.count(location) != 0;
    if (quantap_ssdp_should_fetch_description(already ? 1 : 0, static_cast<int>(b->started.size())) == 0) return;
    b->started.insert(location);
    auto job = std::make_unique<DescriptionFetch>(
        DescriptionFetch{b, b->alive, b->generation, location, usn != nullptr ? usn : ""});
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

static std::string ssdpUDNKey(const char* raw) {
    if (raw == nullptr || raw[0] == 0) return {};
    std::string key(raw);
    const auto sep = key.find("::");
    if (sep != std::string::npos) key.resize(sep);
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (key.rfind("uuid:", 0) == 0) key.erase(0, 5);
    return key;
}

static int locationHost(const char* loc, char* host, int cap) {
    if (loc == nullptr || host == nullptr || cap <= 0) return 0;
    host[0] = 0;
    const char* start = std::strstr(loc, "://");
    start = start ? start + 3 : loc;
    int n = 0;
    while (start[n] && start[n] != '/' && start[n] != ':' && start[n] != '?' && start[n] != '#' && n + 1 < cap) {
        host[n] = start[n];
        ++n;
    }
    host[n] = 0;
    return n > 0 ? 1 : 0;
}

static int rewriteLocationHost(const char* loc, const char* sourceHost, char* out, int cap) {
    if (loc == nullptr || sourceHost == nullptr || sourceHost[0] == 0 || out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    const char* schemeEnd = std::strstr(loc, "://");
    if (schemeEnd == nullptr) return 0;
    const char* auth = schemeEnd + 3;
    const char* path = auth;
    while (*path != 0 && *path != '/' && *path != '?' && *path != '#') ++path;
    const char* port = nullptr;
    if (auth[0] == '[') {
        const char* close = static_cast<const char*>(std::memchr(auth, ']', static_cast<size_t>(path - auth)));
        if (close != nullptr && close + 1 < path && close[1] == ':') port = close + 1;
    } else {
        for (const char* p = auth; p < path; ++p) {
            if (*p == ':') port = p;
        }
    }
    char hostOut[280];
    if (std::strchr(sourceHost, ':') != nullptr && sourceHost[0] != '[') {
        std::snprintf(hostOut, sizeof(hostOut), "[%s]", sourceHost);
    } else {
        std::snprintf(hostOut, sizeof(hostOut), "%s", sourceHost);
    }
    const int n = std::snprintf(
        out,
        static_cast<size_t>(cap),
        "%.*s%s%s",
        static_cast<int>(schemeEnd + 3 - loc),
        loc,
        hostOut,
        port != nullptr ? port : path);
    if (n <= 0 || n >= cap) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

static bool ssdpTargetMayBeRenderer(const char* raw) {
    if (raw == nullptr || raw[0] == 0) return true;
    std::string lower(raw);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return lower.find("mediarenderer") != std::string::npos ||
           lower.find("avtransport") != std::string::npos ||
           lower.find("renderingcontrol") != std::string::npos ||
           lower == "upnp:rootdevice" ||
           lower.rfind("uuid:", 0) == 0;
}

static void browserIngestLocked(
    QuantapSSDPBrowser* b, const uint8_t* data, int len, const char* sourceHost) {
    if (data == nullptr || len <= 0) return;
    if (quantap_ssdp_datagram_text_ok(len) == 0) return;
    std::string text(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
    char nts[64] = {};
    const int haveNTS = headerValue(text.c_str(), "nts", nts, 64);
    if (haveNTS != 0 && quantap::textOps::asciiIeq(nts, "ssdp:byebye")) {
        char usn[512] = {};
        if (headerValue(text.c_str(), "usn", usn, 512) == 0 || usn[0] == 0) return;
        const std::string key = ssdpUDNKey(usn);
        if (sourceHost != nullptr && sourceHost[0] != 0) {
            int tracked = 0;
            for (const auto& entry : b->udnLocation) {
                if (ssdpUDNKey(entry.first.c_str()) != key) continue;
                tracked = 1;
                char host[256] = {};
                if (locationHost(entry.second.c_str(), host, 256) == 0 ||
                    quantap_ssdp_hosts_match(host, sourceHost) == 0) {
                    return;
                }
                break;
            }
            if (tracked == 0) return;
        }
        for (auto it = b->udnLocation.begin(); it != b->udnLocation.end();) {
            if (ssdpUDNKey(it->first.c_str()) == key) {
                b->started.erase(it->second);
                b->rejectedLocations.erase(it->second);
                std::erase(b->rejectedLocationOrder, it->second);
                it = b->udnLocation.erase(it);
            } else {
                ++it;
            }
        }
        if (b->onByeBye != nullptr) b->onByeBye(usn, b->byeByeCtx);
        return;
    }
    if (haveNTS != 0) {
        char nt[256] = {};
        if (headerValue(text.c_str(), "nt", nt, 256) != 0 && !ssdpTargetMayBeRenderer(nt)) {
            return;
        }
    }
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
        if (locationHost(loc, host, 256) == 0) return;
        if (quantap_ssdp_hosts_match(host, sourceHost) == 0) {
            // A hostname Location from a numeric source is fetched from that source, not via DNS.
            if (quantap::textOps::hostIsIPLiteral(host)) return;
            char rewritten[1024];
            if (rewriteLocationHost(loc, sourceHost, rewritten, static_cast<int>(sizeof(rewritten))) == 0) return;
            std::memcpy(loc, rewritten, std::strlen(rewritten) + 1);
        }
    }
    char usn[512] = {};
    headerValue(text.c_str(), "usn", usn, 512);
    browserFetchDescription(b, loc, usn);
}

static void browserReadDatagram(QuantapSSDPBrowser* b, int32_t fd) {
    if (b == nullptr || !b->alive->load(std::memory_order_acquire) || fd < 0) return;
    uint8_t buf[2048];
    QuantapSSDPWireSockaddrIn from{};
    const int32_t got = recvDatagram(fd, buf, 2048, &from);
    if (got <= 0) return;
    char host[64] = {};
    hostFrom(from, host, 64);
    if (host[0] == 0) return;
    browserIngestLocked(b, buf, got, host);
}

static void browserReadFired(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    if (b == nullptr) return;
    browserReadDatagram(b, b->fd);
}

static void browserNotifyReadFired(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    if (b == nullptr) return;
    browserReadDatagram(b, b->notifyFd);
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
        if (b != nullptr && b->generation == work->generation) browserCloseSearchLocked(b);
    }
}

static void browserSearchLocked(BrowserWork* work) {
    if (work == nullptr || !work->alive || !work->alive->load(std::memory_order_acquire)) {
        return;
    }
    auto* b = work->browser;
    b->prefer = work->prefer;
    browserCloseSearchLocked(b);
    browserCloseNotifyLocked(b);
    b->generation += 1;
    b->started.clear();
    browserClearRejectedLocationsLocked(b);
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
    browserOpenNotifyLocked(b);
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
    browserClearRejectedLocationsLocked(b);
    b->udnLocation.clear();
    browserCloseLocked(b);
}

static void browserDestroyClose(void* ctx) {
    auto* b = static_cast<QuantapSSDPBrowser*>(ctx);
    b->alive->store(false, std::memory_order_release);
    b->onSearch = nullptr;
    b->searchCtx = nullptr;
    b->onRenderer = nullptr;
    b->rendererCtx = nullptr;
    b->onByeBye = nullptr;
    b->byeByeCtx = nullptr;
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

void quantap_ssdp_browser_set_on_byebye(QuantapSSDPBrowser* browser, QuantapSSDPTextFn fn, void* ctx) {
    if (browser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(browser->queue, [&]() {
        browser->onByeBye = fn;
        browser->byeByeCtx = ctx;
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

int quantap_ssdp_browser_notify_listening(QuantapSSDPBrowser* browser) {
    if (browser == nullptr) return 0;
    int listening = 0;
    quantap::support::runSyncOnSerialQueue(browser->queue.get(), [&]() {
        listening = browser->notifyFd >= 0 ? 1 : 0;
    });
    return listening;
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

#ifdef QUANTAP_TEST_HOOKS
extern "C" void quantap_ssdp_test_reject_location(
    QuantapSSDPBrowser* browser, const char* location, int transient, uint64_t nowNs) {
    if (browser == nullptr || location == nullptr) return;
    quantap::support::runSyncOnSerialQueue(browser->queue.get(), [&]() {
        browserRejectLocationLocked(browser, location, transient != 0, nowNs);
    });
}

extern "C" int quantap_ssdp_test_location_blocked(
    QuantapSSDPBrowser* browser, const char* location, uint64_t nowNs) {
    if (browser == nullptr || location == nullptr) return 0;
    int blocked = 0;
    quantap::support::runSyncOnSerialQueue(browser->queue.get(), [&]() {
        blocked = browserLocationBlockedLocked(browser, location, nowNs) ? 1 : 0;
    });
    return blocked;
}
#endif
