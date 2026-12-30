#include "PolicyTables.h"
#include "PolicyTablesInternal.hpp"
#include "AudioDeadline.h"
#include "TapGridBins.h"
#include "PCMRingMeterBridge.h"
#include "QuantapThreadPolicy.hpp"
#include "UnfairLock.hpp"

#include <atomic>
#include <cmath>

extern "C" {

int quantap_fanout_max_chunk_frames(void) { return 1024; }

double quantap_fanout_empty_poll_floor_seconds(void) { return 0.002; }

double quantap_fanout_empty_poll_seconds(double sampleRate) {
    const double rate = quantap_clock_domain_clock_rate(sampleRate);
    const double frames = static_cast<double>(quantap_tap_read_quantum(rate));
    const double floorSec = quantap_fanout_empty_poll_floor_seconds();
    if (!(rate > 0.0) || !std::isfinite(rate)) return floorSec;
    const double secs = frames / rate;
    return secs > floorSec ? secs : floorSec;
}

uint32_t quantap_fanout_wipe_barrier_sleep_usec(void) { return 1000u; }

uint32_t quantap_fanout_idle_sleep_usec(void) { return 2000u; }

uint32_t quantap_fanout_empty_poll_usec(double seconds) {
    constexpr uint32_t kMin = 1000u;
    constexpr uint32_t kMax = 50000u;
    if (!std::isfinite(seconds) || !(seconds > 0.0)) return kMin;
    const double usec = seconds * 1000000.0;
    if (usec <= static_cast<double>(kMin)) return kMin;
    if (usec >= static_cast<double>(kMax)) return kMax;
    return static_cast<uint32_t>(usec);
}

int quantap_fanout_scratch_chunk_multiplier(void) { return 16; }

double quantap_pcm_ring_hold_seconds(void) { return 8.0; }
double quantap_pcm_ring_min_live_seconds(void) { return 0.05; }
double quantap_pcm_ring_live_slack_seconds(void) { return 0.35; }

double quantap_pcm_ring_clamp_live_seconds(double seconds) {
    const double hold = quantap_pcm_ring_hold_seconds();
    const double minLive = quantap_pcm_ring_min_live_seconds();
    if (!std::isfinite(seconds)) return minLive;
    return std::min(hold, std::max(minLive, seconds));
}

double quantap_pcm_ring_live_fill_ceiling_seconds(
    double liveTarget,
    double fillCeiling,
    int hasFillCeiling) {
    const double hold = quantap_pcm_ring_hold_seconds();
    if (hasFillCeiling != 0 && std::isfinite(fillCeiling)) {
        return std::min(hold, std::max(liveTarget, fillCeiling));
    }
    return std::min(hold, liveTarget + quantap_pcm_ring_live_slack_seconds());
}

void quantap_pcm_ring_set_live_seconds_plan(
    double seconds,
    double fillCeiling,
    int hasFillCeiling,
    double previousLive,
    double* outLiveTarget,
    double* outFillCeiling,
    int* outReduced) {
    const double live = quantap_pcm_ring_clamp_live_seconds(seconds);
    if (outLiveTarget) *outLiveTarget = live;
    if (outFillCeiling) {
        *outFillCeiling = quantap_pcm_ring_live_fill_ceiling_seconds(
            live, fillCeiling, hasFillCeiling);
    }
    if (outReduced) {
        *outReduced = (live + 0.0005 < previousLive) ? 1 : 0;
    }
}

double quantap_pcm_ring_default_live_fill_ceiling_seconds(void) {
    return quantap_pcm_ring_min_live_seconds() + quantap_pcm_ring_live_slack_seconds();
}

int quantap_pcm_ring_bytes_min_frames(void) { return 64; }

int quantap_pcm_ring_ingest_has_signal(float peakL, float peakR) {
    constexpr float kAudible = 0.0008f;
    return (peakL >= kAudible || peakR >= kAudible) ? 1 : 0;
}

double quantap_clock_domain_fill_ceiling_seconds(
    double liveTarget,
    double lanLeadSeconds,
    int usesRemoteHTTP,
    int forDAC) {
    const double hold = quantap_pcm_ring_hold_seconds();
    const double minLive = quantap_pcm_ring_min_live_seconds();
    const double slackExtra = quantap_pcm_ring_live_slack_seconds();
    const double target =
        std::isfinite(liveTarget) ? std::max(minLive, liveTarget) : minLive;
    const double slack = std::min(hold, target + slackExtra);
    if (forDAC != 0) return slack;
    if (usesRemoteHTTP != 0) {
        const double lead =
            std::isfinite(lanLeadSeconds) ? std::max(0.0, lanLeadSeconds) : 0.0;
        return std::min(hold, std::max(slack, lead));
    }
    return slack;
}

double quantap_pcm_ring_clamp_sync_ms(double ms) {
    if (!std::isfinite(ms)) {
        return 0.0;
    }
    const double rounded = std::round(ms);
    if (rounded < 0.0) {
        return 0.0;
    }
    if (rounded > 2000.0) {
        return 2000.0;
    }
    return rounded;
}

double quantap_pcm_ring_live_target_seconds(double syncMs, int dspOn, double tapRate) {
    const double sync = quantap_pcm_ring_clamp_sync_ms(syncMs) / 1000.0;
    double floor = quantap_pcm_ring_min_live_seconds();
    if (dspOn != 0) {
        floor = quantap_clock_domain_leftover_seconds(tapRate);
    }
    return std::min(quantap_pcm_ring_hold_seconds(), floor + sync);
}

void quantap_tap_egress_lead_plan(
    int dspOn,
    int needsFanout,
    double tapRate,
    int* outFanoutLead,
    int* outSourceToSinkLead) {
    const int lead =
        (std::isfinite(tapRate) && tapRate >= quantap_pcm_min_rate()) ? quantap_play_hold_samples(tapRate) : 0;
    int fanoutLead = 0;
    int sinkLead = -1;
    if (dspOn != 0) {
        fanoutLead = 0;
        sinkLead = 0;
    } else if (needsFanout != 0) {
        fanoutLead = lead;
        sinkLead = 0;
    }
    if (outFanoutLead != nullptr) {
        *outFanoutLead = fanoutLead;
    }
    if (outSourceToSinkLead != nullptr) {
        *outSourceToSinkLead = sinkLead;
    }
}

} // extern "C"

extern "C" {

int quantap_fanout_live_pack_wipe_requires_barrier(void) {
    return 1;
}

const char* quantap_fanout_live_pack_wipe_barrier_check_script(void) {
    return "scripts/check-fanout-live-pack-wipe-barrier.py";
}

int quantap_fanout_off_tail_barrier_before_stop(void) {
    return 1;
}

} // extern "C"

extern "C" {

int64_t quantap_fnv1a64(const uint8_t* bytes, int count) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    const uint64_t prime = 0x100000001b3ULL;
    if (bytes && count > 0) {
        for (int i = 0; i < count; ++i) {
            hash ^= static_cast<uint64_t>(bytes[i]);
            hash *= prime;
        }
    }
    return static_cast<int64_t>(hash);
}

} // extern "C"

std::atomic<uint64_t> gQuantapWorkgroupEpoch{0};

namespace {

quantap::support::UnfairLock gWorkgroupMu;
std::atomic<int> gWorkgroupEnabled{0};
std::atomic<os_workgroup_t> gWorkgroup{nullptr};
os_workgroup_t gLastWorkgroup = nullptr;
constexpr size_t kSeenWorkgroupCap = 16;
os_workgroup_t gSeenWorkgroups[kSeenWorkgroupCap]{};
size_t gSeenWorkgroupCount = 0;

bool workgroupAlreadyRetainedLocked(os_workgroup_t wg) {
    if (gLastWorkgroup == wg) return true;
    for (size_t i = 0; i < gSeenWorkgroupCount; ++i) {
        if (gSeenWorkgroups[i] == wg) return true;
    }
    return false;
}

} // namespace

extern "C" void quantap_thread_workgroup_set_enabled(int enabled) {
    gWorkgroupEnabled.store(enabled ? 1 : 0, std::memory_order_release);
    gQuantapWorkgroupEpoch.fetch_add(1, std::memory_order_release);
}

void quantap_thread_workgroup_publish(os_workgroup_t workgroup) {
    if (workgroup == nullptr) return;
    quantap::support::UnfairLockGuard lock(gWorkgroupMu);
    if (workgroupAlreadyRetainedLocked(workgroup)) {
        // CoreAudio returns a +1 retained handle on every start/rate switch; drop duplicates.
        os_release(workgroup);
    } else if (gSeenWorkgroupCount < kSeenWorkgroupCap) {
        // Distinct workgroups stay retained so workers finishing os_workgroup_leave never dangle.
        gSeenWorkgroups[gSeenWorkgroupCount++] = workgroup;
    }
    gLastWorkgroup = workgroup;
    if (gWorkgroup.load(std::memory_order_relaxed) != workgroup) {
        gWorkgroup.store(workgroup, std::memory_order_release);
        gQuantapWorkgroupEpoch.fetch_add(1, std::memory_order_release);
    }
}

void quantap_thread_workgroup_clear(void) {
    quantap::support::UnfairLockGuard lock(gWorkgroupMu);
    if (gWorkgroup.load(std::memory_order_relaxed) != nullptr) {
        gWorkgroup.store(nullptr, std::memory_order_release);
        gQuantapWorkgroupEpoch.fetch_add(1, std::memory_order_release);
    }
}

void QuantapWorkgroupMember::refreshSlow(uint64_t epoch) {
    seenEpoch = epoch;
    os_workgroup_t want = gWorkgroupEnabled.load(std::memory_order_acquire) != 0
                              ? gWorkgroup.load(std::memory_order_acquire)
                              : nullptr;
    if (want == tried) return;
    leave();
    tried = want;
    seenEpoch = epoch;
    if (want == nullptr) return;
    if (os_workgroup_join(want, &token) == 0) joined = want;
}

void QuantapWorkgroupMember::leave() {
    if (joined == nullptr) return;
    os_workgroup_leave(joined, &token);
    joined = nullptr;
    tried = nullptr;
    seenEpoch = UINT64_MAX;
}
