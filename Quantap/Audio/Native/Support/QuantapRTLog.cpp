#include "QuantapRTLog.h"
#include <memory>
#include "LockFreeMPSC.hpp"
#include "QuantapAtomic.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include "QuantapPCMWord.hpp"
#include "QuantapRTLogDrainBridge.h"
#include "AudioTiming.h"
#include "SerialQueueDispatch.hpp"
#include "UnfairLock.hpp"
#include <cstdlib>
#include <cstring>
#include <dispatch/dispatch.h>
#include <cstdarg>
#include <time.h>

namespace {

constexpr size_t kCapacity = 1024;

struct RTLogState {
    LockFreeMPSC<QuantapRTLogRecord, kCapacity> queue;
    std::atomic<int> amount{quantapLogAmountGeneral};
    std::atomic<uint32_t> components{0};
    std::atomic<bool> pcmTrace{false};
    std::atomic<bool> packTrace{false};
    std::atomic<uint64_t> dropped{0};
};

// File-scope storage avoids __cxa_guard_acquire (pthread_mutex_lock) on the RT path.
RTLogState rtLogStateStorage;

RTLogState& rtLogState() {
    return rtLogStateStorage;
}

int clampAmount(int amount) {
    if (amount < quantapLogAmountQuiet) {
        return quantapLogAmountQuiet;
    }
    if (amount > quantapLogAmountDebug) {
        return quantapLogAmountDebug;
    }
    return amount;
}

} // namespace

int quantap_rt_log_get_amount(void) {
    return rtLogState().amount.load(std::memory_order_acquire);
}

void quantap_rt_log_set_amount(int amount) {
    rtLogState().amount.store(clampAmount(amount), std::memory_order_release);
}

int quantap_rt_log_allows(int requiredAmount) {
    return clampAmount(requiredAmount) <= quantap_rt_log_get_amount() ? 1 : 0;
}

uint32_t quantap_rt_log_get_components(void) {
    return rtLogState().components.load(std::memory_order_acquire);
}

void quantap_rt_log_set_components(uint32_t mask) {
    rtLogState().components.store(mask, std::memory_order_release);
}

int quantap_rt_log_allows_at(int requiredAmount, uint32_t component) {
    const int need = clampAmount(requiredAmount);
    if (need > quantap_rt_log_get_amount()) {
        return 0;
    }
    if (need >= quantapLogAmountDebug && component != 0 &&
        (quantap_rt_log_get_components() & component) == 0) {
        return 0;
    }
    return 1;
}

int quantap_rt_log_get_pcm_trace(void) {
    return rtLogState().pcmTrace.load(std::memory_order_acquire) ? 1 : 0;
}

void quantap_rt_log_set_pcm_trace(bool enabled) {
    rtLogState().pcmTrace.store(enabled, std::memory_order_release);
}

int quantap_rt_log_get_pack_trace(void) {
    return rtLogState().packTrace.load(std::memory_order_acquire) ? 1 : 0;
}

void quantap_rt_log_set_pack_trace(bool enabled) {
    rtLogState().packTrace.store(enabled, std::memory_order_release);
}

int quantap_rt_log_pack_allows(int requiredAmount) {
    const int need = clampAmount(requiredAmount);
    if (need > quantapLogAmountQuiet && quantap_rt_log_get_pack_trace() == 0) {
        return 0;
    }
    return quantap_rt_log_allows(need);
}

int quantap_rt_log_dig_should_demote(
    int logAmount,
    int packTraceArmed,
    int pcmTraceArmed,
    int tapPackPathLive,
    int keepDigWhileLive) {
    if (keepDigWhileLive != 0) {
        return 0;
    }
    if (tapPackPathLive == 0) {
        return 0;
    }
    const int amount = clampAmount(logAmount);
    const int digArmed = (pcmTraceArmed != 0) || (packTraceArmed != 0 && amount >= quantapLogAmountGeneral);
    return digArmed ? 1 : 0;
}

int quantap_rt_log_apply_dig_effective(bool packTrace, bool pcmTrace) {
    const bool priorPCM = rtLogState().pcmTrace.load(std::memory_order_acquire);
    rtLogState().packTrace.store(packTrace, std::memory_order_release);
    rtLogState().pcmTrace.store(pcmTrace, std::memory_order_release);
    return priorPCM != pcmTrace ? 1 : 0;
}

int quantap_round_hz(double hz) {
    if (!std::isfinite(hz)) return 0;
    constexpr long long kMin = quantap::pcm::kInt32Min;
    constexpr long long kMax = quantap::pcm::kInt32Max;
    return static_cast<int>(std::clamp(std::llround(hz), kMin, kMax));
}

int quantap_fmt_milli(char* dst, int cap, double value) {
    if (dst == nullptr || cap <= 0) return 0;
    if (!std::isfinite(value)) value = 0;
    int neg = value < 0;
    double mag = neg ? -value : value;
    long long whole = (long long)mag;
    int frac = (int)std::llround((mag - (double)whole) * 1000.0);
    if (frac >= 1000) {
        whole += 1;
        frac -= 1000;
    }
    whole = std::min<long long>(whole, quantap::pcm::kInt32Max);
    return std::snprintf(dst, (size_t)cap, "%s%lld.%03d", neg ? "-" : "", whole, frac);
}

int quantap_rt_log_push(const QuantapRTLogRecord* record) {
    if (record == nullptr) {
        return quantapRTLogPushFiltered;
    }
    if (!quantap_rt_log_allows_at(record->amount, record->component)) {
        return quantapRTLogPushFiltered;
    }
    QuantapRTLogRecord stamped = *record;
    if (stamped.pushedUptimeNs == 0) {
        stamped.pushedUptimeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    }
    if (!rtLogState().queue.tryPush(stamped)) {
        rtLogState().dropped.fetch_add(1, std::memory_order_relaxed);
        return quantapRTLogPushFull;
    }
    return quantapRTLogPushEnqueued;
}

int quantap_rt_log_pop(QuantapRTLogRecord* out) {
    if (out == nullptr) {
        return 0;
    }
    if (!rtLogState().queue.tryPop(*out)) return 0;
    quantap_rt_log_render_deferred(out);
    return 1;
}

void quantap_rt_log_reset_for_tests(void) {
    RTLogState& state = rtLogState();
    state.queue.clear();
    state.amount.store(quantapLogAmountGeneral, std::memory_order_relaxed);
    state.components.store(0, std::memory_order_relaxed);
    state.pcmTrace.store(false, std::memory_order_relaxed);
    state.packTrace.store(false, std::memory_order_relaxed);
    state.dropped.store(0, std::memory_order_relaxed);
}

uint64_t quantap_rt_log_dropped_count(void) {
    return rtLogState().dropped.load(std::memory_order_relaxed);
}

size_t quantap_rt_log_capacity(void) {
    return LockFreeMPSC<QuantapRTLogRecord, kCapacity>::capacity();
}

size_t quantap_rt_log_pending(void) {
    return rtLogState().queue.size();
}

namespace {

constexpr int kIntervalMs = 20;
constexpr const char* kQueueLabel = "com.quantap.tap-probe-log";

struct DrainCallbacks {
    quantap::support::UnfairLock lock;
    QuantapRTLogDrainHealthFn healthFn = nullptr;
    void* healthCtx = nullptr;
    QuantapRTLogDrainDSPFn dspFn = nullptr;
    void* dspCtx = nullptr;
    QuantapRTLogDrainProbeFn probeFn = nullptr;
    void* probeCtx = nullptr;
};

int roundedPercent(double fraction) {
    return std::isfinite(fraction) ? static_cast<int>(std::llround(fraction * 100.0)) : 0;
}

void formatHealth(const QuantapRTLogRecord& record, char* dst, int cap) {
    if (dst == nullptr || cap <= 0) {
        return;
    }
    switch (record.kind) {
    case quantapRTLogKindHealthHighLoad:
        std::snprintf(
            dst,
            static_cast<size_t>(cap),
            "HAL IO averaging %d%% of the callback budget — skip-cycle risk",
            roundedPercent(record.d0));
        return;
    case quantapRTLogKindHealthDroppedIngest:
        std::snprintf(
            dst,
            static_cast<size_t>(cap),
            "HAL ingest dropped a cycle (buffer too small). Count %d.",
            record.i0);
        return;
    case quantapRTLogKindHealthOverload: {
        const char* side = (record.flags & quantapRTLogFlagIsTap) != 0 ? "Source" : "DAC/output";
        std::snprintf(
            dst,
            static_cast<size_t>(cap),
            "HAL skipped an IO cycle on %s — same as Xcode AMCP overload. Source %d · DAC %d",
            side,
            record.i0,
            record.i1);
        return;
    }
    case quantapRTLogKindHealthAbnormalStop:
        std::snprintf(
            dst,
            static_cast<size_t>(cap),
            (record.flags & quantapRTLogFlagIsTap) != 0 ? "Source IO stopped abnormally. Count %d."
                                                        : "DAC IO stopped abnormally. Count %d.",
            record.i0);
        return;
    default:
        std::snprintf(dst, static_cast<size_t>(cap), "HAL health");
        return;
    }
}

void dispatchRecord(DrainCallbacks* cbs, const QuantapRTLogRecord& record) {
    if (cbs == nullptr) {
        return;
    }
    QuantapRTLogDrainHealthFn healthFn = nullptr;
    void* healthCtx = nullptr;
    QuantapRTLogDrainDSPFn dspFn = nullptr;
    void* dspCtx = nullptr;
    QuantapRTLogDrainProbeFn probeFn = nullptr;
    void* probeCtx = nullptr;
    {
        quantap::support::UnfairLockGuard guard(cbs->lock);
        healthFn = cbs->healthFn;
        healthCtx = cbs->healthCtx;
        dspFn = cbs->dspFn;
        dspCtx = cbs->dspCtx;
        probeFn = cbs->probeFn;
        probeCtx = cbs->probeCtx;
    }

    char line[512];
    switch (record.kind) {
    case quantapRTLogKindHealthHighLoad:
    case quantapRTLogKindHealthDroppedIngest:
    case quantapRTLogKindHealthOverload:
    case quantapRTLogKindHealthAbnormalStop:
        formatHealth(record, line, static_cast<int>(sizeof(line)));
        if (healthFn != nullptr) {
            healthFn(healthCtx, line);
        }
        return;
    case quantapRTLogKindDSPHighLoad:
        std::snprintf(
            line,
            sizeof(line),
            "DSP block %d%% of ingress budget — PEQ/FIR late, DSP-in ring will fill",
            record.i0);
        if (dspFn != nullptr) {
            dspFn(dspCtx, line);
        }
        return;
    default:
        if (probeFn != nullptr) {
            probeFn(probeCtx, &record);
        }
        return;
    }
}

void drainImpl(DrainCallbacks* cbs) {
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    while (quantap_rt_log_pop(&record)) {
        dispatchRecord(cbs, record);
        record = quantap_rt_log_record_zero();
    }
}

void onDrainTimerTick(void* raw) {
    quantap_timing_log_tick();
    drainImpl(static_cast<DrainCallbacks*>(raw));
}

} // namespace

struct QuantapRTLogDrainBridge {
    DrainCallbacks callbacks;
    quantap::support::SerialRepeatingTimer timer;

    QuantapRTLogDrainBridge() {
        timer.setCallback(onDrainTimerTick, &callbacks);
    }

    ~QuantapRTLogDrainBridge() {
        timer.stop();
        quantap::support::UnfairLockGuard guard(callbacks.lock);
        callbacks.healthFn = nullptr;
        callbacks.healthCtx = nullptr;
        callbacks.dspFn = nullptr;
        callbacks.dspCtx = nullptr;
        callbacks.probeFn = nullptr;
        callbacks.probeCtx = nullptr;
    }
};

extern "C" {

QuantapRTLogDrainBridge* quantap_rt_log_drain_bridge_create(void) {
    return std::make_unique<QuantapRTLogDrainBridge>().release();
}

void quantap_rt_log_drain_bridge_destroy(QuantapRTLogDrainBridge* bridge) {
    auto owned = std::unique_ptr<QuantapRTLogDrainBridge>(bridge);
}

void quantap_rt_log_drain_bridge_set_health(
    QuantapRTLogDrainBridge* bridge,
    QuantapRTLogDrainHealthFn fn,
    void* context) {
    if (bridge == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard guard(bridge->callbacks.lock);
    bridge->callbacks.healthFn = fn;
    bridge->callbacks.healthCtx = context;
}

void quantap_rt_log_drain_bridge_set_dsp(QuantapRTLogDrainBridge* bridge, QuantapRTLogDrainDSPFn fn, void* context) {
    if (bridge == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard guard(bridge->callbacks.lock);
    bridge->callbacks.dspFn = fn;
    bridge->callbacks.dspCtx = context;
}

void quantap_rt_log_drain_bridge_set_probe(
    QuantapRTLogDrainBridge* bridge,
    QuantapRTLogDrainProbeFn fn,
    void* context) {
    if (bridge == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard guard(bridge->callbacks.lock);
    bridge->callbacks.probeFn = fn;
    bridge->callbacks.probeCtx = context;
}

void quantap_rt_log_drain_bridge_once(QuantapRTLogDrainBridge* bridge) {
    if (bridge != nullptr) {
        drainImpl(&bridge->callbacks);
    }
}

void quantap_rt_log_drain_bridge_start(QuantapRTLogDrainBridge* bridge, dispatch_queue_t queue) {
    if (std::getenv("XCTestConfigurationFilePath") != nullptr) {
        return;
    }
    if (bridge == nullptr || queue == nullptr) {
        return;
    }
    const uint64_t intervalNs = static_cast<uint64_t>(kIntervalMs) * NSEC_PER_MSEC;
    bridge->timer.start(queue, intervalNs, intervalNs, NSEC_PER_MSEC, false);
}

void quantap_rt_log_drain_bridge_stop(QuantapRTLogDrainBridge* bridge) {
    if (bridge != nullptr) {
        bridge->timer.stop();
    }
}

int quantap_rt_log_drain_interval_ms(void) {
    return kIntervalMs;
}

const char* quantap_rt_log_drain_queue_label(void) {
    return kQueueLabel;
}

} // extern "C"

namespace {
enum : uint8_t { kArgInt = 1,
                 kArgLong,
                 kArgUInt,
                 kArgULong,
                 kArgDouble,
                 kArgString };

/// `text` layout: format pointer, then packed arguments (4 bytes for int /
/// unsigned, 8 for long / double). A string is a uint16 length, the bytes, and
/// a NUL, copied so render does not keep the caller's pointer.
constexpr size_t kTextBytes = sizeof(((QuantapRTLogRecord*)nullptr)->text);
constexpr size_t kPayloadAt = sizeof(const char*);
constexpr size_t kMaxStringCopy = 240;

size_t argBytes(uint8_t kind) QUANTAP_RT {
    return kind == kArgInt || kind == kArgUInt ? 4 : 8;
}

/// One conversion: the spec span [start, end) and its argument kind.
struct Spec {
    const char* end;
    uint8_t kind;
};

Spec parseSpec(const char* p) QUANTAP_RT {
    // p points just past '%'.
    while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0') ++p;
    while (*p >= '0' && *p <= '9') ++p;
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') ++p;
    }
    int longs = 0;
    while (*p == 'l' || *p == 'z' || *p == 'h') {
        if (*p != 'h') ++longs;
        ++p;
    }
    const char c = *p;
    Spec out{c != '\0' ? p + 1 : p, 0};
    switch (c) {
    case 'd':
    case 'i':
    case 'c':
        out.kind = longs > 0 ? kArgLong : kArgInt;
        break;
    case 'u':
    case 'x':
    case 'X':
    case 'o':
        out.kind = longs > 0 ? kArgULong : kArgUInt;
        break;
    case 'f':
    case 'F':
    case 'e':
    case 'E':
    case 'g':
    case 'G':
        out.kind = kArgDouble;
        break;
    case 's':
        out.kind = kArgString;
        break;
    default:
        break;
    }
    return out;
}

void capture(QuantapRTLogRecord* record, const char* fmt, va_list ap) QUANTAP_RT {
    memcpy(record->text, &fmt, sizeof(fmt));
    size_t at = kPayloadAt;
    // RT-BOUND: one pass over a literal format.
    for (const char* p = fmt; *p != '\0';) {
        if (*p++ != '%') continue;
        if (*p == '%') {
            ++p;
            continue;
        }
        Spec spec = parseSpec(p);
        p = spec.end;
        if (spec.kind == 0) break;
        if (spec.kind == kArgString) {
            const char* v = va_arg(ap, const char*);
            if (v == nullptr) v = "";
            size_t room = kTextBytes - at;
            if (room < 3) break;
            size_t maxn = room - 3;
            if (maxn > kMaxStringCopy) maxn = kMaxStringCopy;
            size_t n = 0;
            while (n < maxn && v[n] != '\0') ++n;
            uint16_t len = (uint16_t)n;
            memcpy(record->text + at, &len, 2);
            memcpy(record->text + at + 2, v, n);
            record->text[at + 2 + n] = '\0';
            at += 2 + n + 1;
            continue;
        }
        if (at + argBytes(spec.kind) > kTextBytes) break;
        switch (spec.kind) {
        case kArgInt: {
            int v = va_arg(ap, int);
            memcpy(record->text + at, &v, 4);
            break;
        }
        case kArgUInt: {
            unsigned v = va_arg(ap, unsigned);
            memcpy(record->text + at, &v, 4);
            break;
        }
        case kArgLong: {
            long long v = va_arg(ap, long long);
            memcpy(record->text + at, &v, 8);
            break;
        }
        case kArgULong: {
            unsigned long long v = va_arg(ap, unsigned long long);
            memcpy(record->text + at, &v, 8);
            break;
        }
        case kArgDouble: {
            double v = va_arg(ap, double);
            memcpy(record->text + at, &v, 8);
            break;
        }
        default:
            break;
        }
        at += argBytes(spec.kind);
    }
    record->flags = (uint8_t)(record->flags | quantapRTLogFlagDeferredText);
}
} // namespace

void quantap_rt_log_defer(QuantapRTLogRecord* record, const char* fmt, ...) {
    if (record == nullptr) return;
    va_list ap;
    va_start(ap, fmt);
    capture(record, fmt, ap);
    va_end(ap);
}

void quantap_rt_log_notef(const char* fmt, ...) {
    if (!quantap_rt_log_allows(quantapLogAmountGeneral)) return;
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)quantapLogAmountGeneral;
    record.kind = (uint8_t)quantapRTLogKindNote;
    va_list ap;
    va_start(ap, fmt);
    capture(&record, fmt, ap);
    va_end(ap);
    (void)quantap_rt_log_push(&record);
}

void quantap_rt_log_notef_at(int amount, uint32_t component, const char* fmt, ...) {
    if (!quantap_rt_log_allows_at(amount, component)) return;
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)amount;
    record.component = component;
    record.kind = (uint8_t)quantapRTLogKindNote;
    va_list ap;
    va_start(ap, fmt);
    capture(&record, fmt, ap);
    va_end(ap);
    (void)quantap_rt_log_push(&record);
}

void quantap_rt_log_render_deferred(QuantapRTLogRecord* record) {
    if (record == nullptr || (record->flags & quantapRTLogFlagDeferredText) == 0) return;
    char raw[kTextBytes];
    memcpy(raw, record->text, sizeof(raw));
    const char* fmt = nullptr;
    memcpy(&fmt, raw, sizeof(fmt));
    char out[kTextBytes];
    size_t len = 0;
    const size_t cap = sizeof(out);
    size_t at = kPayloadAt;
    const char* p = fmt != nullptr ? fmt : "";
    while (*p != '\0' && len + 1 < cap) {
        if (*p != '%') {
            out[len++] = *p++;
            continue;
        }
        if (p[1] == '%') {
            out[len++] = '%';
            p += 2;
            continue;
        }
        Spec spec = parseSpec(p + 1);
        char one[32];
        size_t n = (size_t)(spec.end - p);
        size_t need = argBytes(spec.kind);
        const char* str = "";
        if (spec.kind == kArgString) {
            if (at + 2 > kTextBytes) break;
            uint16_t slen = 0;
            memcpy(&slen, raw + at, 2);
            need = 2u + (size_t)slen + 1u;
            if (at + need > kTextBytes) break;
            str = raw + at + 2;
        }
        if (n >= sizeof(one) || spec.kind == 0 || at + need > kTextBytes) break;
        memcpy(one, p, n);
        one[n] = '\0';
        p = spec.end;
        const char* arg = raw + at;
        at += need;
        int wrote = 0;
        char* dst = out + len;
        const size_t room = cap - len;
        switch (spec.kind) {
        case kArgInt: {
            int v = 0;
            memcpy(&v, arg, 4);
            wrote = std::snprintf(dst, room, one, v);
            break;
        }
        case kArgUInt: {
            unsigned v = 0;
            memcpy(&v, arg, 4);
            wrote = std::snprintf(dst, room, one, v);
            break;
        }
        case kArgLong: {
            long long v = 0;
            memcpy(&v, arg, 8);
            wrote = std::snprintf(dst, room, one, v);
            break;
        }
        case kArgULong: {
            unsigned long long v = 0;
            memcpy(&v, arg, 8);
            wrote = std::snprintf(dst, room, one, v);
            break;
        }
        case kArgDouble: {
            double v = 0;
            memcpy(&v, arg, 8);
            wrote = std::snprintf(dst, room, one, v);
            break;
        }
        default: {
            wrote = std::snprintf(dst, room, one, str);
            break;
        }
        }
        if (wrote < 0) break;
        len += (size_t)wrote < room ? (size_t)wrote : room - 1;
    }
    out[len] = '\0';
    memcpy(record->text, out, len + 1);
    record->flags = (uint8_t)(record->flags & ~quantapRTLogFlagDeferredText);
}
