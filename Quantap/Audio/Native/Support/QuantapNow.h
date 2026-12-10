#pragma once

#include "QuantapTestHooks.h"

#include <stdint.h>
#include <time.h>

#ifdef __cplusplus

#include <atomic>

extern "C" {
#endif

#if QUANTAP_TEST_HOOKS
void quantap_now_test_enable(int on);
void quantap_now_test_set(uint64_t ns);
uint64_t quantap_now_test_get(void);
#endif

#ifdef __cplusplus
}

#if QUANTAP_TEST_HOOKS

inline std::atomic<int>& quantap_now_test_on_storage() {
    static std::atomic<int> g{0};
    return g;
}

inline std::atomic<uint64_t>& quantap_now_test_ns_storage() {
    static std::atomic<uint64_t> g{0};
    return g;
}

inline uint64_t quantap_now_ns_hooked(void) {
    if (quantap_now_test_on_storage().load(std::memory_order_relaxed) != 0) {
        return quantap_now_test_ns_storage().load(std::memory_order_relaxed);
    }
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

extern "C" inline void quantap_now_test_enable(int on) {
    quantap_now_test_on_storage().store(on != 0 ? 1 : 0, std::memory_order_relaxed);
}

extern "C" inline void quantap_now_test_set(uint64_t ns) {
    quantap_now_test_ns_storage().store(ns, std::memory_order_relaxed);
}

extern "C" inline uint64_t quantap_now_test_get(void) {
    return quantap_now_test_ns_storage().load(std::memory_order_relaxed);
}

#endif /* QUANTAP_TEST_HOOKS */

inline uint64_t quantap_now_ns(void) {
#if QUANTAP_TEST_HOOKS
    return quantap_now_ns_hooked();
#else
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#endif
}

inline double quantap_now_sec(void) {
    return (double)quantap_now_ns() * 1e-9;
}

#endif /* __cplusplus */
