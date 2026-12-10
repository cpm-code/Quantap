#pragma once

#include <stdbool.h>
#include <stdint.h>

/// RT-contract annotation (`[[clang::nonblocking]]` + `noexcept`); linted by `scripts/check-rt-contract.py`.
/// `__has_cpp_attribute` guard skips cppcheck.
#if defined(__cplusplus) && defined(__has_cpp_attribute) && !defined(__CPPCHECK__)
#if __has_cpp_attribute(clang::nonblocking)
#define QUANTAP_RT noexcept [[clang::nonblocking]]
#endif
#endif
#if defined(__cplusplus) && !defined(QUANTAP_RT)
#define QUANTAP_RT noexcept
#endif
#ifndef QUANTAP_RT
#define QUANTAP_RT
#endif

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Swift-readable atomics (macOS 14.2 target predates `Synchronization.Atomic`; `p` must outlive readers).

/// Seqlock fences order data writes after odd-seq store and data reads before seq re-read.
static inline void quantap_seqlock_write_fence(void) {
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

static inline void quantap_seqlock_read_fence(void) {
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
}

static inline uint32_t quantap_atomic_load32(const uint32_t* _Nonnull p) {
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static inline void quantap_atomic_store32(uint32_t* _Nonnull p, uint32_t value) {
    __atomic_store_n(p, value, __ATOMIC_RELEASE);
}

static inline uint32_t quantap_atomic_exchange32(uint32_t* _Nonnull p, uint32_t value) {
    return __atomic_exchange_n(p, value, __ATOMIC_ACQ_REL);
}

static inline uint64_t quantap_atomic_load64(const uint64_t* _Nonnull p) {
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static inline void quantap_atomic_store64(uint64_t* _Nonnull p, uint64_t value) {
    __atomic_store_n(p, value, __ATOMIC_RELEASE);
}

QUANTAP_C_BRIDGE_END
