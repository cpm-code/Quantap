#pragma once

#include "QuantapThreadPolicy.hpp"

#include <mach/mach.h>
#include <stdint.h>
#include <time.h>

#ifndef __has_feature
#define QUANTAP_HAS_FEATURE(x) 0
#else
#define QUANTAP_HAS_FEATURE(x) __has_feature(x)
#endif
#if QUANTAP_HAS_FEATURE(thread_sanitizer)
#include <sanitizer/tsan_interface.h>
#define QUANTAP_TSAN_ENABLED 1
#endif
#ifndef QUANTAP_TSAN_ENABLED
#define QUANTAP_TSAN_ENABLED 0
#endif

inline uint64_t quantap_wake_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

/// Mach semaphore wake: avoids `dispatch_semaphore_signal`'s libdispatch lock (contended by AppKit on main).
struct QuantapWake {
    semaphore_t sem = SEMAPHORE_NULL;

    QuantapWake() = default;
    ~QuantapWake() { close(); }
    QuantapWake(const QuantapWake&) = delete;
    QuantapWake& operator=(const QuantapWake&) = delete;

    explicit operator bool() const { return sem != SEMAPHORE_NULL; }

    bool open() {
        if (sem != SEMAPHORE_NULL) return true;
        if (semaphore_create(mach_task_self(), &sem, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) {
            sem = SEMAPHORE_NULL;
            return false;
        }
        return true;
    }

    void signal() const {
        if (sem != SEMAPHORE_NULL) {
#if QUANTAP_TSAN_ENABLED
            __tsan_release(const_cast<QuantapWake*>(this));
#endif
            semaphore_signal(sem);
        }
    }

    void wait() const {
        if (sem == SEMAPHORE_NULL) return;
        while (semaphore_wait(sem) == KERN_ABORTED) {
        }
#if QUANTAP_TSAN_ENABLED
        __tsan_acquire(const_cast<QuantapWake*>(this));
#endif
    }

    bool waitFor(long long ns) const {
        if (sem == SEMAPHORE_NULL) return false;
        if (ns < 0) ns = 0;
        const uint64_t deadline = quantap_wake_now_ns() + (uint64_t)ns;
        long long left = ns;
        // RT-BOUND: bounded by the deadline above.
        for (;;) {
            mach_timespec_t ts;
            ts.tv_sec = (unsigned int)(left / 1000000000LL);
            ts.tv_nsec = (clock_res_t)(left % 1000000000LL);
            kern_return_t kr = semaphore_timedwait(sem, ts);
            if (kr == KERN_SUCCESS) {
#if QUANTAP_TSAN_ENABLED
                __tsan_acquire(const_cast<QuantapWake*>(this));
#endif
                return true;
            }
            if (kr != KERN_ABORTED) return false;
            const uint64_t now = quantap_wake_now_ns();
            if (now >= deadline) return false;
            left = (long long)(deadline - now);
        }
    }

    void close() {
        if (sem == SEMAPHORE_NULL) return;
        semaphore_destroy(mach_task_self(), sem);
        sem = SEMAPHORE_NULL;
    }
};
