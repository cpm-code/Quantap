#pragma once

#include "UnfairLock.hpp"

#include <atomic>
#include <cstdint>
#include <sched.h>
#include <utility>

namespace quantap::support {

// Publishes a raw-pointer singleton and drains in-flight lock-free borrows before teardown.
template <typename T>
class QuiescedGlobal {
  public:
    void publish(T* ptr) noexcept { mPtr.store(ptr, std::memory_order_release); }

    bool unpublish(T* expected) noexcept {
        return mPtr.compare_exchange_strong(expected, nullptr, std::memory_order_seq_cst);
    }

    bool unpublishAndWait(T* expected) noexcept {
        const bool unpublished = mPtr.compare_exchange_strong(expected, nullptr, std::memory_order_seq_cst);
        waitQuiesce();
        return unpublished;
    }

    void clearAndWait() noexcept {
        if (mPtr.exchange(nullptr, std::memory_order_seq_cst) != nullptr) {
            waitQuiesce();
        }
    }

    void replaceAndWait(T* next) noexcept {
        if (T* prev = mPtr.exchange(next, std::memory_order_seq_cst); prev != nullptr && prev != next) {
            waitQuiesce();
        }
    }

    template <typename Fn>
    bool withBorrowed(Fn&& fn) const noexcept {
        // Dekker pair with waitQuiesce: increment epoch slot before reading mPtr.
        const uint64_t slot = mEpoch.load(std::memory_order_acquire) & 1u;
        mInFlight[slot].fetch_add(1, std::memory_order_seq_cst);
        T* ptr = mPtr.load(std::memory_order_seq_cst);
        if (ptr != nullptr) {
            std::forward<Fn>(fn)(ptr);
        }
        mInFlight[slot].fetch_sub(1, std::memory_order_release);
        return ptr != nullptr;
    }

    T* peek() const noexcept { return mPtr.load(std::memory_order_acquire); }

  private:
    void waitQuiesce() noexcept {
        UnfairLockGuard guard(mWriterLock);
        for (int pass = 0; pass < 2; ++pass) {
            const uint64_t prev = mEpoch.fetch_add(1, std::memory_order_seq_cst) & 1u;
            while (mInFlight[prev].load(std::memory_order_seq_cst) > 0) {
                sched_yield();
            }
        }
    }

    std::atomic<T*> mPtr{nullptr};
    std::atomic<uint64_t> mEpoch{0};
    mutable std::atomic<uint64_t> mInFlight[2]{};
    UnfairLock mWriterLock;
};

} // namespace quantap::support
