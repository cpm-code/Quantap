#pragma once

// DSP and FIR workers may join the DAC output IO workgroup; the TAP IOProc never joins.
#include "QuantapCBridge.h"
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <os/workgroup.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdint.h>

inline constexpr uint64_t kQuantapFPCRFTZDAZMask = (1ull << 24) | (1ull << 25); // FZ, DN

inline uint64_t quantap_read_fpcr(void) QUANTAP_RT {
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    return fpcr;
}

inline void quantap_write_fpcr(uint64_t fpcr) QUANTAP_RT {
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
}

inline void quantap_prefer_ftz_daz(void) QUANTAP_RT {
    const uint64_t fpcr = quantap_read_fpcr();
    if ((fpcr & kQuantapFPCRFTZDAZMask) != kQuantapFPCRFTZDAZMask) {
        quantap_write_fpcr(fpcr | kQuantapFPCRFTZDAZMask);
    }
}

inline int quantap_ftz_daz_enabled(void) QUANTAP_RT {
    return ((quantap_read_fpcr() & kQuantapFPCRFTZDAZMask) == kQuantapFPCRFTZDAZMask) ? 1 : 0;
}

inline void quantap_clear_ftz_daz(void) QUANTAP_RT {
    const uint64_t fpcr = quantap_read_fpcr();
    if ((fpcr & kQuantapFPCRFTZDAZMask) != 0) {
        quantap_write_fpcr(fpcr & ~kQuantapFPCRFTZDAZMask);
    }
}

/// Scoped FTZ/DAZ so XCTest/HAL callers restore exact FPCR on exit.
struct QuantapFTZScope {
    uint64_t savedFpcr;
    bool modified;
    QuantapFTZScope() QUANTAP_RT
        : savedFpcr(quantap_read_fpcr()),
          modified((savedFpcr & kQuantapFPCRFTZDAZMask) != kQuantapFPCRFTZDAZMask) {
        if (modified) quantap_write_fpcr(savedFpcr | kQuantapFPCRFTZDAZMask);
    }
    ~QuantapFTZScope() QUANTAP_RT {
        if (modified) quantap_write_fpcr(savedFpcr);
    }
    QuantapFTZScope(const QuantapFTZScope&) = delete;
    QuantapFTZScope& operator=(const QuantapFTZScope&) = delete;
};

/// Clears QoS first so THREAD_TIME_CONSTRAINT takes effect; verifies via `thread_policy_get`.
inline int quantap_time_constraint(double periodMs, double computeMs, const char*, bool fallbackInteractive) {
    pthread_set_qos_class_self_np(QOS_CLASS_UNSPECIFIED, 0);
    mach_timebase_info_data_t info;
    mach_timebase_info(&info);
    auto ticks = [&](double millis) -> uint32_t {
        double nanos = millis * 1.0e6;
        double scale = info.numer == 0 ? 1.0 : (double)info.denom / (double)info.numer;
        double count = nanos * scale;
        if (count < 1.0) count = 1.0;
        if (count > 4.0e9) count = 4.0e9;
        return (uint32_t)count;
    };
    thread_time_constraint_policy_data_t policy{};
    policy.period = ticks(periodMs);
    policy.computation = ticks(computeMs);
    policy.constraint = policy.period;
    policy.preemptible = 1;
    thread_t self = pthread_mach_thread_np(pthread_self());
    kern_return_t setStatus = thread_policy_set(
        self,
        THREAD_TIME_CONSTRAINT_POLICY,
        reinterpret_cast<thread_policy_t>(&policy),
        THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    thread_time_constraint_policy_data_t got{};
    mach_msg_type_number_t count = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
    boolean_t isDefault = FALSE;
    kern_return_t getStatus = thread_policy_get(
        self,
        THREAD_TIME_CONSTRAINT_POLICY,
        reinterpret_cast<thread_policy_t>(&got),
        &count,
        &isDefault);
    int code = 0;
    if (setStatus != KERN_SUCCESS)
        code = 10 + (int)setStatus;
    else if (getStatus != KERN_SUCCESS)
        code = 20 + (int)getStatus;
    else if (isDefault)
        code = 3;
    else if (got.period != policy.period || got.constraint != policy.constraint || !got.preemptible || got.computation < policy.computation) {
        code = 4;
    }
    if (code != 0 && fallbackInteractive) {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    }
    return code;
}

/// 1 ms period (0.5 ms kernel-floored slice) stays under 705.6/768 kHz DAC cycle (5.3-5.8 ms).
inline int quantap_prefer_feeder_time_constraint(void) {
    return quantap_time_constraint(1, 0.5, "feeder", false);
}

inline int quantap_prefer_feeder(void) {
    quantap_prefer_ftz_daz();
    return quantap_prefer_feeder_time_constraint();
}

/// Drops any prior time-constraint and restores denormals for control/capture threads.
inline void quantap_prefer_interactive(void) {
    quantap_clear_ftz_daz();
    thread_standard_policy_data_t standard{};
    (void)thread_policy_set(
        pthread_mach_thread_np(pthread_self()),
        THREAD_STANDARD_POLICY,
        reinterpret_cast<thread_policy_t>(&standard),
        THREAD_STANDARD_POLICY_COUNT);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
}

/// 50 ms preemptible soft RT for blocking workers (ControlLoop, Capture HAL, TAP pack); skips Main.
inline int quantap_prefer_soft_rt(void) {
    if (pthread_main_np() != 0) return -1;
    return quantap_time_constraint(50, 1, "soft", true);
}

/// DSP/FIR/overlap compute workers run 8-25 ms blocks every ~93 ms: keep FTZ/DAZ
/// on and run at USER_INTERACTIVE (standard policy) so pri=97 coreaudiod / DAC
/// IOProcs can always preempt them without 1 ms RT EDF contention.
inline void quantap_prefer_path_worker(void) {
    quantap_prefer_ftz_daz();
    thread_standard_policy_data_t standard{};
    (void)thread_policy_set(
        pthread_mach_thread_np(pthread_self()),
        THREAD_STANDARD_POLICY,
        reinterpret_cast<thread_policy_t>(&standard),
        THREAD_STANDARD_POLICY_COUNT);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
}

inline void quantap_prefer_path_worker_refresh(int* applied) {
    if (applied && *applied == 1) return;
    quantap_prefer_path_worker();
    if (applied) *applied = 1;
}

#include <atomic>
#include <cstdint>

extern "C" void quantap_thread_workgroup_set_enabled(int enabled);
/// Joined workgroups are never released so workers cannot hold a dangling handle.
void quantap_thread_workgroup_publish(os_workgroup_t workgroup);
void quantap_thread_workgroup_clear(void);

extern std::atomic<uint64_t> gQuantapWorkgroupEpoch;

struct QuantapWorkgroupMember {
    os_workgroup_t joined = nullptr;
    os_workgroup_t tried = nullptr;
    uint64_t seenEpoch = UINT64_MAX;
    os_workgroup_join_token_s token{};

    QuantapWorkgroupMember() = default;
    QuantapWorkgroupMember(const QuantapWorkgroupMember&) = delete;
    QuantapWorkgroupMember& operator=(const QuantapWorkgroupMember&) = delete;
    ~QuantapWorkgroupMember() { leave(); }

    void refresh() {
        const uint64_t epoch = gQuantapWorkgroupEpoch.load(std::memory_order_acquire);
        if (epoch == seenEpoch) return;
        refreshSlow(epoch);
    }
    void refreshSlow(uint64_t epoch);
    void leave();
};
