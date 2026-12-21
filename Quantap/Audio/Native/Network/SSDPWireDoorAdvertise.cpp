#include "SSDPWireDoorInternal.hpp"
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>
#include <time.h>

#include <atomic>
#include <memory>
#include <unordered_map>

using namespace quantap::ssdp;

struct QuantapSSDPAdvertiser {
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    quantap::support::OwnedSerialQueue queue{"com.quantap.ssdp.advertise"};
    int32_t fd = -1;
    quantap::support::SerialReadSource readSource;
    quantap::support::SerialRepeatingTimer aliveTimer;
    std::vector<SSDPRecord> records;
    std::string prefer;
    double windowStart = -1.0 / 0.0;
    std::unordered_map<uint32_t, int> perSource;
    int total = 0;
    unsigned tick = 1;
    QuantapSSDPDatagramFn onDatagram = nullptr;
    void* datagramCtx = nullptr;
};

struct AdvertiserWork {
    QuantapSSDPAdvertiser* advertiser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    std::string prefer;
    int refresh = 0;
    std::string uuid;
    std::string deviceType;
    std::string location;
    std::vector<std::string> services;
    int hasRecord = 0;
};

struct AdvertiserReplyJob {
    QuantapSSDPAdvertiser* advertiser = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    int32_t fd = -1;
    QuantapSSDPWireSockaddrIn dest{};
    std::vector<std::string> packets;
};

static void advertiserCloseLocked(QuantapSSDPAdvertiser* a) {
    a->fd = -1;
    a->readSource.stop();
}

static void advertiserAliveFired(void* ctx) {
    auto* a = static_cast<QuantapSSDPAdvertiser*>(ctx);
    if (a == nullptr || !a->alive->load(std::memory_order_acquire) || a->fd < 0) return;
    notifyAll(a->fd, a->records, "ssdp:alive", a->prefer.c_str());
}

static void advertiserReplyFired(AdvertiserReplyJob* job) {
    if (job != nullptr && job->alive && job->alive->load(std::memory_order_acquire)) {
        auto* a = job->advertiser;
        if (a != nullptr && a->fd == job->fd && job->fd >= 0) {
            for (const auto& packet : job->packets) {
                quantap_ssdp_wire_send(
                    job->fd,
                    reinterpret_cast<const uint8_t*>(packet.data()),
                    static_cast<int32_t>(packet.size()),
                    job->dest);
            }
        }
    }
}

static void advertiserReadFired(void* ctx) {
    auto* a = static_cast<QuantapSSDPAdvertiser*>(ctx);
    if (a == nullptr || !a->alive->load(std::memory_order_acquire) || a->fd < 0) return;
    uint8_t buf[2048];
    QuantapSSDPWireSockaddrIn from{};
    uint32_t fromLen = 0;
    const int32_t got = quantap_ssdp_wire_recvfrom_datagram(a->fd, buf, 2048, &from, &fromLen);
    if (got <= 0) return;
    char host[64] = {};
    hostFrom(from, host, 64);
    if (a->onDatagram != nullptr && host[0] != 0) {
        a->onDatagram(buf, got, host, a->datagramCtx);
    }
    int mx = 1;
    char st[512] = {};
    if (parseMSearch(buf, got, &mx, st, 512) == 0) return;
    QuantapSSDPReplyAdmit decision{};
    const double seconds = uptimeSeconds();
    const int seen = a->perSource.count(from.addr) ? a->perSource[from.addr] : 0;
    quantap_ssdp_reply_admit_decide(
        &decision, from.addr, seen, a->total, seconds, a->windowStart);
    if (decision.resetWindow != 0) {
        a->windowStart = seconds;
        a->perSource.clear();
        a->total = 0;
    }
    if (decision.admit == 0) return;
    a->perSource[from.addr] = decision.nextSeen;
    a->total = decision.nextTotal;
    char other[512];
    std::snprintf(other, sizeof(other), "%s", st);
    const int kind = quantap_ssdp_target_parse(st, other, 512);
    std::vector<std::string> packets;
    for (const auto& r : a->records) {
        for (const auto& u : usnsFor(r)) {
            const char* needle = (kind == quantapSSDPTargetOther) ? other : nullptr;
            if (quantap_ssdp_target_matches(kind, needle, u.st.c_str(), r.uuid.c_str()) != 0) {
                packets.push_back(replyPacket(r, u));
            }
        }
    }
    if (packets.empty()) return;
    auto job = std::make_unique<AdvertiserReplyJob>();
    job->advertiser = a;
    job->alive = a->alive;
    job->fd = a->fd;
    job->dest = from;
    job->packets = std::move(packets);
    ++a->tick;
    const double draw = static_cast<double>((from.addr ^ (a->tick * 1103515245u)) & 0xFFFFFFu) / static_cast<double>(0x1000000);
    const double delay = quantap_ssdp_reply_delay(mx, draw);
    const int64_t ns = static_cast<int64_t>(delay * 1e9);
    quantap::support::dispatchAfterOwned<AdvertiserReplyJob, advertiserReplyFired>(
        dispatch_time(DISPATCH_TIME_NOW, ns < 0 ? 0 : ns), a->queue, std::move(job));
}

static void advertiserOpenLocked(QuantapSSDPAdvertiser* a) {
    if (a->fd >= 0) return;
    const int32_t fd = quantap_ssdp_wire_create_bound_udp(1900);
    if (fd < 0) return;
    QuantapLANIPv4 nics[32];
    const int n = copyActiveNics(a->prefer.c_str(), nics, 32);
    int joined = 0;
    for (int i = 0; i < n; ++i) {
        if (quantap_ssdp_wire_join_group(fd, nics[i].inAddr) != 0) joined += 1;
    }
    if (joined == 0) {
        quantap_ssdp_wire_close_fd(fd);
        return;
    }
    quantap_ssdp_wire_set_multicast_ttl(fd, 4);
    if (!a->readSource.start(a->queue, fd, advertiserReadFired, a, quantap_ssdp_wire_close_fd)) {
        return;
    }
    a->fd = fd;
}

static void advertiserArmTimerLocked(QuantapSSDPAdvertiser* a) {
    a->aliveTimer.stop();
    a->aliveTimer.setCallback(advertiserAliveFired, a);
    const uint64_t ns =
        static_cast<uint64_t>(quantap_ssdp_alive_interval_seconds()) * NSEC_PER_SEC;
    a->aliveTimer.start(a->queue, ns, ns, 30 * NSEC_PER_SEC);
}

static void advertiserStartLocked(AdvertiserWork* work) {
    if (work != nullptr && work->alive && work->alive->load(std::memory_order_acquire)) {
        auto* a = work->advertiser;
        a->prefer = work->prefer;
        if (work->refresh != 0) advertiserCloseLocked(a);
        advertiserOpenLocked(a);
        advertiserArmTimerLocked(a);
        if (work->refresh != 0 && a->fd >= 0) {
            notifyAll(a->fd, a->records, "ssdp:alive", a->prefer.c_str());
        }
    }
}

static void advertiserStopLocked(void* ctx) {
    auto* a = static_cast<QuantapSSDPAdvertiser*>(ctx);
    a->aliveTimer.stop();
    notifyAll(a->fd, a->records, "ssdp:byebye", a->prefer.c_str());
    a->records.clear();
    advertiserCloseLocked(a);
}

static void advertiserDestroyClose(void* ctx) {
    auto* a = static_cast<QuantapSSDPAdvertiser*>(ctx);
    a->alive->store(false, std::memory_order_release);
    a->onDatagram = nullptr;
    a->datagramCtx = nullptr;
    advertiserStopLocked(a);
}

static void advertiserSetRecordLocked(AdvertiserWork* work) {
    if (work == nullptr || !work->alive || !work->alive->load(std::memory_order_acquire)) {
        return;
    }
    auto* a = work->advertiser;
    for (auto it = a->records.begin(); it != a->records.end();) {
        if (it->uuid == work->uuid) {
            if (a->fd >= 0) {
                for (const auto& u : usnsFor(*it)) {
                    sendOnNics(a->fd, notifyPacket(*it, u, "ssdp:byebye"), a->prefer.c_str());
                }
            }
            it = a->records.erase(it);
        } else {
            ++it;
        }
    }
    if (!work->location.empty()) {
        SSDPRecord rec;
        rec.uuid = work->uuid;
        rec.deviceType = work->deviceType;
        rec.location = work->location;
        rec.services = work->services;
        a->records.push_back(rec);
        if (a->fd >= 0) {
            for (const auto& u : usnsFor(rec)) {
                sendOnNics(a->fd, notifyPacket(rec, u, "ssdp:alive"), a->prefer.c_str());
            }
        }
    }
}

QuantapSSDPAdvertiser* quantap_ssdp_advertiser_create(void) {
    return std::make_unique<QuantapSSDPAdvertiser>().release();
}

void quantap_ssdp_advertiser_destroy(QuantapSSDPAdvertiser* advertiser) {
    if (advertiser == nullptr) return;
    advertiser->alive->store(false, std::memory_order_release);
    quantap::support::runSyncOnSerialQueue(
        advertiser->queue.get(), [&]() { advertiserDestroyClose(advertiser); });
    auto owned = std::unique_ptr<QuantapSSDPAdvertiser>(advertiser);
}

void quantap_ssdp_advertiser_start(QuantapSSDPAdvertiser* advertiser, const char* prefer_bsd) {
    if (advertiser == nullptr) return;
    auto work = std::make_unique<AdvertiserWork>();
    work->advertiser = advertiser;
    work->alive = advertiser->alive;
    work->prefer = prefer_bsd != nullptr ? prefer_bsd : "";
    work->refresh = 0;
    quantap::support::dispatchAsyncOwned<AdvertiserWork, advertiserStartLocked>(
        advertiser->queue, std::move(work));
}

void quantap_ssdp_advertiser_refresh(QuantapSSDPAdvertiser* advertiser, const char* prefer_bsd) {
    if (advertiser == nullptr) return;
    auto work = std::make_unique<AdvertiserWork>();
    work->advertiser = advertiser;
    work->alive = advertiser->alive;
    work->prefer = prefer_bsd != nullptr ? prefer_bsd : "";
    work->refresh = 1;
    quantap::support::dispatchAsyncOwned<AdvertiserWork, advertiserStartLocked>(
        advertiser->queue, std::move(work));
}

void quantap_ssdp_advertiser_stop(QuantapSSDPAdvertiser* advertiser) {
    if (advertiser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(advertiser->queue, [&]() { advertiserStopLocked(advertiser); });
}

void quantap_ssdp_advertiser_set_on_datagram(
    QuantapSSDPAdvertiser* advertiser, QuantapSSDPDatagramFn fn, void* ctx) {
    if (advertiser == nullptr) return;
    quantap::support::runSyncOnSerialQueue(advertiser->queue, [&]() {
        advertiser->onDatagram = fn;
        advertiser->datagramCtx = ctx;
    });
}

void quantap_ssdp_advertiser_set_record(
    QuantapSSDPAdvertiser* advertiser,
    const char* uuid,
    const char* device_type,
    const char* location,
    const char* const* services,
    int service_count) {
    if (advertiser == nullptr || uuid == nullptr || device_type == nullptr) return;
    auto work = std::make_unique<AdvertiserWork>();
    work->advertiser = advertiser;
    work->alive = advertiser->alive;
    work->uuid = uuid;
    work->deviceType = device_type;
    work->location = location != nullptr ? location : "";
    work->hasRecord = 1;
    if (services != nullptr) {
        for (int i = 0; i < service_count; ++i) {
            if (services[i] != nullptr) work->services.emplace_back(services[i]);
        }
    }
    quantap::support::dispatchAsyncOwned<AdvertiserWork, advertiserSetRecordLocked>(
        advertiser->queue, std::move(work));
}

void quantap_ssdp_advertiser_set_role(
    QuantapSSDPAdvertiser* advertiser, int renderer, const char* uuid, const char* location) {
    static const char* const kServer[] = {
        "urn:schemas-upnp-org:service:ContentDirectory:1",
        "urn:schemas-upnp-org:service:ConnectionManager:1",
    };
    static const char* const kRenderer[] = {
        "urn:schemas-upnp-org:service:AVTransport:1",
        "urn:schemas-upnp-org:service:RenderingControl:1",
        "urn:schemas-upnp-org:service:ConnectionManager:1",
    };
    quantap_ssdp_advertiser_set_record(
        advertiser,
        uuid,
        renderer != 0 ? "urn:schemas-upnp-org:device:MediaRenderer:1" : "urn:schemas-upnp-org:device:MediaServer:1",
        location,
        renderer != 0 ? kRenderer : kServer,
        renderer != 0 ? 3 : 2);
}
