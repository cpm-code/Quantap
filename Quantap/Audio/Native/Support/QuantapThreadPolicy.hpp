#pragma once

// DSP and FIR workers may join the DAC output IO workgroup; the TAP IOProc never joins.
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <os/workgroup.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdint.h>
#include <stdio.h>
#if defined(__SSE__)
#include <xmmintrin.h>
#include <pmmintrin.h>
#endif

inline void quantap_prefer_ftz_daz(void) {
#if defined(__aarch64__)
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ull << 24) | (1ull << 25); // FZ, DN
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#elif defined(__SSE__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
}

inline int quantap_ftz_daz_enabled(void) {
#if defined(__aarch64__)
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    const uint64_t mask = (1ull << 24) | (1ull << 25);
    return ((fpcr & mask) == mask) ? 1 : 0;
#elif defined(__SSE__)
    const unsigned mxcsr = _mm_getcsr();
    return ((mxcsr & (_MM_FLUSH_ZERO_MASK | _MM_DENORMALS_ZERO_MASK)) == (_MM_FLUSH_ZERO_MASK | _MM_DENORMALS_ZERO_MASK))
               ? 1
               : 0;
#else
    return 1;
#endif
}

inline void quantap_clear_ftz_daz(void) {
#if defined(__aarch64__)
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr &= ~((1ull << 24) | (1ull << 25));
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#elif defined(__SSE__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_OFF);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_OFF);
#endif
}

/// Scoped FTZ/DAZ so XCTest/HAL callers restore denormal handling on exit.
struct QuantapFTZScope {
    int hadFtz;
    QuantapFTZScope() : hadFtz(quantap_ftz_daz_enabled()) { quantap_prefer_ftz_daz(); }
    ~QuantapFTZScope() {
        if (!hadFtz) quantap_clear_ftz_daz();
    }
    QuantapFTZScope(const QuantapFTZScope&) = delete;
    QuantapFTZScope& operator=(const QuantapFTZScope&) = delete;
};

/// Clears QoS first so THREAD_TIME_CONSTRAINT takes effect; verifies via `thread_policy_get`.
inline int quantap_time_constraint(double periodMs, double computeMs, const char* label, bool fallbackInteractive) {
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
    fprintf(stderr,
            "Quantap %s realtime %s set=%d get=%d default=%d period=%u computation=%u "
            "constraint=%u preemptible=%u\n",
            label, code == 0 ? "on" : "off",
            (int)setStatus, (int)getStatus, (int)isDefault,
            got.period, got.computation, got.constraint, (unsigned)got.preemptible);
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

extern "C" void quantap_thread_workgroup_set_enabled(int enabled);
extern "C" int quantap_thread_workgroup_enabled(void);
/// Joined workgroups are never released so workers cannot hold a dangling handle.
void quantap_thread_workgroup_publish(uint32_t device, os_workgroup_t workgroup);
void quantap_thread_workgroup_clear(void);

struct QuantapWorkgroupMember {
    os_workgroup_t joined = nullptr;
    os_workgroup_t tried = nullptr;
    os_workgroup_join_token_s token{};

    QuantapWorkgroupMember() = default;
    QuantapWorkgroupMember(const QuantapWorkgroupMember&) = delete;
    QuantapWorkgroupMember& operator=(const QuantapWorkgroupMember&) = delete;
    ~QuantapWorkgroupMember() { leave(); }

    void refresh();
    void leave();
};
