#pragma once

// Include only from HostPipeFlowChromeDoor.cpp (one TU).

#ifndef QUANTAP_TEST_HOOKS
#if defined(DEBUG) && DEBUG
#define QUANTAP_TEST_HOOKS 1
#else
#define QUANTAP_TEST_HOOKS 0
#endif
#endif

#include "HostPostLockInternal.hpp"
#include "HostPostLockCallbacks.h"
#include "AudioDeadline.h"
#include "AudioDeadlinePolicy.h"
#include "MusicPostLockDoor.h"
#include "PolicyTables.h"
#include "SourceToSink.h"
#include "FixedText.hpp"
#include "UnfairLock.hpp"
#include "QuantapWake.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <utility>

extern "C" int quantap_host_post_lock_cancel_get(void);

namespace host_post_lock_detail {

quantap::support::UnfairLock gPostLockMu;
QuantapHostPostLock gTable{};
int gReady = 0;
std::atomic<int> gPostLockCancel{0};
std::atomic<int32_t> gPostLockLocalDACMode{0};
std::atomic<int32_t> gPostLockMonitorLive{0};
#if QUANTAP_TEST_HOOKS
std::atomic<void (*)(uint64_t)> gTestSleep{nullptr};
#endif

/// Signaled by `quantap_host_post_lock_cancel_set(1)` so a post-lock wait ends at once.
QuantapWake& cancelWake() {
    static QuantapWake wake;
    static const bool opened = wake.open();
    (void)opened;
    return wake;
}

/// Waits until `ns` passes or the post-lock cancel token is set; a stale signal just rechecks.
void sleepSlice(uint64_t ns) {
    if (ns == 0) return;
    const uint64_t deadline = quantap_wake_now_ns() + ns;
    for (;;) {
        if (gPostLockCancel.load(std::memory_order_acquire) != 0) return;
        const uint64_t now = quantap_wake_now_ns();
        if (now >= deadline) return;
        if (!cancelWake()) {
            timespec ts{};
            ts.tv_sec = static_cast<time_t>((deadline - now) / 1000000000ull);
            ts.tv_nsec = static_cast<long>((deadline - now) % 1000000000ull);
            ::nanosleep(&ts, nullptr);
            return;
        }
        (void)cancelWake().waitFor(static_cast<long long>(deadline - now));
    }
}

} // namespace host_post_lock_detail

using namespace host_post_lock_detail;

const QuantapHostPostLock* hostPostLockCallbacks() {
    static thread_local QuantapHostPostLock tlsTable{};
    quantap::support::UnfairLockGuard lock(gPostLockMu);
    if (gReady == 0) {
        return nullptr;
    }
    tlsTable = gTable;
    return &tlsTable;
}

int hostPostLockReady() {
    quantap::support::UnfairLockGuard lock(gPostLockMu);
    return gReady;
}

uint64_t hostPostLockRoundNs(double seconds) {
    if (!(seconds > 0.0) || !std::isfinite(seconds)) return 0;
    const long long rounded = std::llround(seconds * 1000000000.0);
    if (rounded <= 0) return 0;
    return static_cast<uint64_t>(rounded);
}

int hostPostLockAttempts(double timeoutSeconds, double pollSeconds) {
    if (!(pollSeconds > 0.0) || !std::isfinite(pollSeconds) || !std::isfinite(timeoutSeconds)) {
        return 1;
    }
    const int rounded = static_cast<int>(std::llround(timeoutSeconds / pollSeconds));
    return rounded < 1 ? 1 : rounded;
}

int hostPostLockCancelled(void* session) {
    if (quantap_host_post_lock_cancel_get() != 0) {
        return 1;
    }
    const QuantapHostPostLock* cb = hostPostLockCallbacks();
    if (cb == nullptr || cb->taskCancelled == nullptr || session == nullptr) return 0;
    return cb->taskCancelled(session) != 0 ? 1 : 0;
}

void hostPostLockSleep(void* session, uint64_t ns) {
#if QUANTAP_TEST_HOOKS
    if (void (*sleepFn)(uint64_t) = gTestSleep.load(std::memory_order_acquire)) {
        sleepFn(ns);
        return;
    }
#endif
    const uint64_t slice = hostPostLockRoundNs(quantap_music_post_lock_poll_seconds());
    uint64_t left = ns;
    while (left > 0) {
        if (hostPostLockCancelled(session)) return;
        const uint64_t step = slice == 0 || left < slice ? left : slice;
        sleepSlice(step);
        left -= step;
    }
}

void hostPostLockLog(void* session, const char* line) {
    const QuantapHostPostLock* cb = hostPostLockCallbacks();
    if (cb == nullptr || cb->logMixClock == nullptr || line == nullptr) return;
    cb->logMixClock(session, line);
}

namespace host_post_lock_detail {

int wantsDAC(const QuantapHostPostLockDACSense* sense) {
    return sense->localDACMode != 0 || sense->localDACLive != 0 || sense->monitorLive != 0 ? 1 : 0;
}

int readDACReady(
    void* session,
    const QuantapHostPostLockPipe* pipe,
    QuantapHostPostLockDACSense* sense) {
    quantap_host_post_lock_sense_dac(session, pipe, sense);
    return quantap_music_post_lock_is_dac_ready(
        wantsDAC(sense),
        sense->renderingTarget,
        sense->clockAtLockedRate,
        sense->idle,
        1);
}

void logDAC(
    void* session,
    const char* tag,
    const QuantapHostPostLockDACSense* sense) {
    char buf[192];
    (void)formatInto(
        buf,
        "post-lock dac-ready {} rendering={} clock={} idle={} wants={}",
        tag,
        sense->renderingTarget != 0 ? 1 : 0,
        sense->clockAtLockedRate != 0 ? 1 : 0,
        sense->idle != 0 ? 1 : 0,
        wantsDAC(sense));
    hostPostLockLog(session, buf);
}

} // namespace host_post_lock_detail

int hostPostLockWaitDAC(void* session, const QuantapHostPostLockPipe* pipe, int* localMode) {
    if (localMode != nullptr) *localMode = 0;
    if (pipe == nullptr) return 0;
    const int attempts = hostPostLockAttempts(
        quantap_music_post_lock_dac_ready_timeout_seconds(),
        quantap_music_post_lock_poll_seconds());
    const uint64_t pollNs = hostPostLockRoundNs(quantap_music_post_lock_poll_seconds());
    int logged = 0;
    for (int i = 0; i < attempts; ++i) {
        if (hostPostLockCancelled(session)) return 0;
        QuantapHostPostLockDACSense sense{};
        if (readDACReady(session, pipe, &sense) != 0) {
            if (localMode != nullptr) *localMode = sense.localDACMode != 0 ? 1 : 0;
            hostPostLockLog(session, "post-lock dac-ready ok");
            return 1;
        }
        if (logged == 0) {
            logged = 1;
            logDAC(session, "wait", &sense);
        }
        hostPostLockSleep(session, pollNs);
    }
    QuantapHostPostLockDACSense sense{};
    const int ready = readDACReady(session, pipe, &sense);
    if (localMode != nullptr) *localMode = sense.localDACMode != 0 ? 1 : 0;
    if (ready == 0) logDAC(session, "timeout", &sense);
    return ready;
}
