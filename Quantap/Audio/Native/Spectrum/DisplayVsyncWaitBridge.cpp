#include "LiveMeterPresentBridge.h"
#include "UnfairLock.hpp"

#include <CoreVideo/CVDisplayLink.h>
#include <CoreVideo/CVHostTime.h>
#include <dispatch/dispatch.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <new>

namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct VsyncCancelState {
    std::atomic<int> refs{1};
    std::atomic<uint32_t> generation{0};
    // Latest scheduled main-queue tick. Stale earlier ticks no-op.
    std::atomic<uint32_t> tickSerial{0};
    std::atomic<bool> dispatched{false};
    quantap::support::UnfairLock slotLock;
    uint32_t pendingGen = 0;
    uint32_t pendingSerial = 0;
    double duration = 0;
    double target = 0;
    QuantapDisplayVsyncTickFn tick = nullptr;
    void* context = nullptr;

    void retain() { refs.fetch_add(1, std::memory_order_relaxed); }
    void release() {
        if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            auto self = std::unique_ptr<VsyncCancelState>(this);
        }
    }
};

struct QuantapDisplayVsyncWait {
    CVDisplayLinkRef link = nullptr;
    dispatch_queue_t stallQueue = nullptr;
    dispatch_source_t stallTimer = nullptr;
    uint32_t displayID = 0;
    double preferredHertz = 0;
    std::atomic<double> lastTickHostTime{0};
    quantap::support::UnfairLock callbackLock;
    QuantapDisplayVsyncTickFn tick = nullptr;
    void* context = nullptr;
    VsyncCancelState* cancel = std::make_unique<VsyncCancelState>().release();
    std::atomic<uint32_t> stopped{0};
    bool stallWasCoarse = false;
};

double hostTimeSeconds(const CVTimeStamp* stamp) {
    if (stamp == nullptr) return 0;
    const double freq = CVGetHostClockFrequency();
    if (!(freq > 0.0)) return 0;
    return static_cast<double>(stamp->hostTime) / freq;
}

double currentHostTime() {
    const double freq = CVGetHostClockFrequency();
    if (!(freq > 0.0)) return 0;
    return static_cast<double>(CVGetCurrentHostTime()) / freq;
}

void cancelStallTimerOnQueue(void* ctx) {
    auto* wait = static_cast<QuantapDisplayVsyncWait*>(ctx);
    if (wait == nullptr || wait->stallTimer == nullptr) return;
    dispatch_source_cancel(wait->stallTimer);
    dispatch_release(wait->stallTimer);
    wait->stallTimer = nullptr;
}

void cancelStallTimer(QuantapDisplayVsyncWait* wait) {
    if (wait == nullptr) return;
    if (wait->stallQueue != nullptr) {
        dispatch_sync_f(wait->stallQueue, wait, &cancelStallTimerOnQueue);
    } else {
        cancelStallTimerOnQueue(wait);
    }
}

void armStallTimer(QuantapDisplayVsyncWait* wait, bool coarse = false);
void runPendingTick(void* ctx);

void emitTick(QuantapDisplayVsyncWait* wait, uint32_t generation, double vsync) {
    if (wait == nullptr || wait->cancel == nullptr) return;
    const double hz = wait->preferredHertz;
    const double last = wait->lastTickHostTime.load(std::memory_order_acquire);
    if (quantap_display_vsync_wait_should_tick(last, vsync, hz) == 0) return;
    wait->lastTickHostTime.store(vsync > 0.0 ? vsync : last, std::memory_order_release);
    const double duration = hz > 0.0 ? (1.0 / hz) : (1.0 / 60.0);
    const double target = vsync > 0.0 ? vsync + duration : duration;
    QuantapDisplayVsyncTickFn tick = nullptr;
    void* context = nullptr;
    {
        quantap::support::UnfairLockGuard guard(wait->callbackLock);
        tick = wait->tick;
        context = wait->context;
    }
    if (tick == nullptr) return;
    VsyncCancelState* state = wait->cancel;
    const uint32_t serial = state->tickSerial.fetch_add(1, std::memory_order_acq_rel) + 1;
    {
        quantap::support::UnfairLockGuard guard(state->slotLock);
        state->pendingGen = generation;
        state->pendingSerial = serial;
        state->duration = duration;
        state->target = target;
        state->tick = tick;
        state->context = context;
    }
    if (!state->dispatched.exchange(true, std::memory_order_acq_rel)) {
        state->retain();
        dispatch_async_f(dispatch_get_main_queue(), state, &runPendingTick);
    }
}

void onStall(void* ctx) {
    auto* wait = static_cast<QuantapDisplayVsyncWait*>(ctx);
    if (wait == nullptr || wait->stopped.load(std::memory_order_acquire) != 0) return;
    const uint32_t generation = wait->cancel->generation.load(std::memory_order_acquire);
    const double now = currentHostTime();
    const double last = wait->lastTickHostTime.load(std::memory_order_acquire);
    const bool stalled = quantap_display_vsync_wait_should_stall_tick(last, now, wait->preferredHertz) != 0;
    if (stalled) {
        emitTick(
            wait,
            generation,
            quantap_display_vsync_wait_stall_tick_host_time(last, now, wait->preferredHertz));
        wait->stallWasCoarse = false;
        armStallTimer(wait, false);
    } else if (!wait->stallWasCoarse) {
        wait->stallWasCoarse = true;
        armStallTimer(wait, true);
    }
}

void armStallTimer(QuantapDisplayVsyncWait* wait, bool coarse) {
    if (wait == nullptr || wait->stopped.load(std::memory_order_acquire) != 0) return;
    if (wait->stallQueue == nullptr) {
        wait->stallQueue = dispatch_queue_create("com.quantap.meter-vsync-stall", DISPATCH_QUEUE_SERIAL);
        if (wait->stallQueue == nullptr) return;
    }
    const double now = currentHostTime();
    const double last = wait->lastTickHostTime.load(std::memory_order_acquire);
    const double deadline = quantap_display_vsync_wait_stall_deadline(last, now, wait->preferredHertz);
    const double until = deadline > now ? (deadline - now) : 0.0;
    uint64_t startNs = static_cast<uint64_t>(std::llround(until * 1e9));
    uint64_t leewayNs = 0;
    uint64_t repeatNs = quantap_display_vsync_wait_stall_repeat_ns();
    if (coarse) {
        startNs = std::max<uint64_t>(startNs, 150'000'000ULL);
        repeatNs = std::max<uint64_t>(repeatNs, 150'000'000ULL);
        leewayNs = 25'000'000ULL;
    } else {
        wait->stallWasCoarse = false;
    }
    if (wait->stallTimer == nullptr) {
        dispatch_source_t timer = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_TIMER,
            0,
            0,
            wait->stallQueue);
        if (timer == nullptr) return;
        dispatch_set_context(timer, wait);
        dispatch_source_set_event_handler_f(timer, &onStall);
        wait->stallTimer = timer;
        dispatch_source_set_timer(
            timer,
            dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(startNs)),
            repeatNs,
            leewayNs);
        dispatch_resume(timer);
        return;
    }
    dispatch_source_set_timer(
        wait->stallTimer,
        dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(startNs)),
        repeatNs,
        leewayNs);
}

void requestArmStallTimerOnQueue(void* ctx) {
    armStallTimer(static_cast<QuantapDisplayVsyncWait*>(ctx));
}

void stopLink(QuantapDisplayVsyncWait* wait) {
    if (wait == nullptr) return;
    wait->stopped.store(1, std::memory_order_release);
    wait->cancel->generation.fetch_add(1, std::memory_order_acq_rel);
    wait->cancel->tickSerial.fetch_add(1, std::memory_order_acq_rel);
    cancelStallTimer(wait);
    if (wait->link == nullptr) return;
    CVDisplayLinkStop(wait->link);
    CVDisplayLinkRelease(wait->link);
    wait->link = nullptr;
}

void runPendingTick(void* ctx) {
    auto* state = static_cast<VsyncCancelState*>(ctx);
    if (state == nullptr) return;
    state->dispatched.store(false, std::memory_order_release);
    uint32_t gen = 0;
    uint32_t serial = 0;
    double duration = 0;
    double target = 0;
    QuantapDisplayVsyncTickFn tick = nullptr;
    void* context = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->slotLock);
        gen = state->pendingGen;
        serial = state->pendingSerial;
        duration = state->duration;
        target = state->target;
        tick = state->tick;
        context = state->context;
    }
    if (tick != nullptr && state->generation.load(std::memory_order_acquire) == gen &&
        state->tickSerial.load(std::memory_order_acquire) == serial) {
        tick(duration, target, context);
    }
    state->release();
}

CVReturn onVsync(
    CVDisplayLinkRef,
    const CVTimeStamp*,
    const CVTimeStamp* outputTime,
    CVOptionFlags,
    CVOptionFlags*,
    void* context) {
    auto* wait = static_cast<QuantapDisplayVsyncWait*>(context);
    if (wait == nullptr || wait->stopped.load(std::memory_order_acquire) != 0) {
        return kCVReturnSuccess;
    }
    const uint32_t generation = wait->cancel->generation.load(std::memory_order_acquire);
    emitTick(wait, generation, hostTimeSeconds(outputTime));
    return kCVReturnSuccess;
}

bool startLink(QuantapDisplayVsyncWait* wait) {
    if (wait->link != nullptr) {
        CVDisplayLinkStop(wait->link);
        CVDisplayLinkRelease(wait->link);
        wait->link = nullptr;
    }
    CVDisplayLinkRef link = nullptr;
    CVReturn err = kCVReturnError;
    if (wait->displayID != 0) {
        err = CVDisplayLinkCreateWithCGDisplay(
            static_cast<CGDirectDisplayID>(wait->displayID),
            &link);
    }
    if (err != kCVReturnSuccess || link == nullptr) {
        if (link != nullptr) {
            CVDisplayLinkRelease(link);
            link = nullptr;
        }
        err = CVDisplayLinkCreateWithActiveCGDisplays(&link);
        if (err == kCVReturnSuccess && link != nullptr && wait->displayID != 0) {
            CVDisplayLinkSetCurrentCGDisplay(link, static_cast<CGDirectDisplayID>(wait->displayID));
        }
    }
    if (err != kCVReturnSuccess || link == nullptr) {
        if (link != nullptr) CVDisplayLinkRelease(link);
        return false;
    }
    err = CVDisplayLinkSetOutputCallback(link, &onVsync, wait);
    if (err != kCVReturnSuccess) {
        CVDisplayLinkRelease(link);
        return false;
    }
    err = CVDisplayLinkStart(link);
    if (err != kCVReturnSuccess) {
        CVDisplayLinkRelease(link);
        return false;
    }
    wait->link = link;
    return true;
}

bool isLinkRunning(const QuantapDisplayVsyncWait* wait) {
    return wait != nullptr && wait->link != nullptr && CVDisplayLinkIsRunning(wait->link);
}

bool hasWait(const QuantapDisplayVsyncWait* wait) {
    return wait != nullptr && (isLinkRunning(wait) || wait->stallTimer != nullptr);
}

#pragma clang diagnostic pop

} // namespace

extern "C" {

void* quantap_display_vsync_wait_start(
    void* existing,
    uint32_t displayID,
    double preferredHertz,
    QuantapDisplayVsyncTickFn tick,
    void* context) {
    const double hz = quantap_display_link_fallback_hertz(preferredHertz);
    auto* wait = static_cast<QuantapDisplayVsyncWait*>(existing);
    if (hasWait(wait) && wait->displayID == displayID && wait->preferredHertz == hz) {
        {
            quantap::support::UnfairLockGuard guard(wait->callbackLock);
            wait->tick = tick;
            wait->context = context;
        }
        if (!isLinkRunning(wait)) {
            startLink(wait);
        }
        return wait;
    }
    if (wait == nullptr) {
        auto created = std::unique_ptr<QuantapDisplayVsyncWait>(new (std::nothrow) QuantapDisplayVsyncWait());
        wait = created.release();
        if (wait == nullptr) return nullptr;
    }
    stopLink(wait);
    wait->displayID = displayID;
    wait->preferredHertz = hz;
    wait->lastTickHostTime.store(0, std::memory_order_release);
    {
        quantap::support::UnfairLockGuard guard(wait->callbackLock);
        wait->tick = tick;
        wait->context = context;
    }
    wait->stopped.store(0, std::memory_order_release);
    startLink(wait);
    if (wait->stallQueue == nullptr) {
        wait->stallQueue = dispatch_queue_create("com.quantap.meter-vsync-stall", DISPATCH_QUEUE_SERIAL);
    }
    if (wait->stallQueue != nullptr) {
        dispatch_sync_f(wait->stallQueue, wait, &requestArmStallTimerOnQueue);
    }
    if (wait->stallTimer == nullptr && !isLinkRunning(wait)) {
        if (existing == nullptr) {
            if (wait->stallQueue != nullptr) {
                dispatch_release(wait->stallQueue);
            }
            if (wait->cancel != nullptr) {
                wait->cancel->release();
            }
            auto owned = std::unique_ptr<QuantapDisplayVsyncWait>(wait);
        }
        return nullptr;
    }
    return wait;
}

void quantap_display_vsync_wait_stop(void* waitPtr) {
    auto* wait = static_cast<QuantapDisplayVsyncWait*>(waitPtr);
    if (wait == nullptr) return;
    stopLink(wait);
    if (wait->stallQueue != nullptr) {
        dispatch_release(wait->stallQueue);
        wait->stallQueue = nullptr;
    }
    if (wait->cancel != nullptr) {
        wait->cancel->release();
        wait->cancel = nullptr;
    }
    auto owned = std::unique_ptr<QuantapDisplayVsyncWait>(wait);
}

} // extern "C"
