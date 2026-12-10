#pragma once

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
        // Wait if we unpublished it or if it was already nullptr from an earlier non-blocking unpublish.
        if (unpublished || expected == nullptr) {
            while (mInFlight.load(std::memory_order_seq_cst) > 0) {
                sched_yield();
            }
        }
        return unpublished;
    }

    template <typename Fn>
    bool withBorrowed(Fn&& fn) const noexcept {
        // Dekker pair with unpublishAndWait: increment in-flight before reading mPtr.
        mInFlight.fetch_add(1, std::memory_order_seq_cst);
        T* ptr = mPtr.load(std::memory_order_seq_cst);
        if (ptr != nullptr) {
            std::forward<Fn>(fn)(ptr);
        }
        mInFlight.fetch_sub(1, std::memory_order_release);
        return ptr != nullptr;
    }

    T* peek() const noexcept { return mPtr.load(std::memory_order_acquire); }

  private:
    std::atomic<T*> mPtr{nullptr};
    mutable std::atomic<uint64_t> mInFlight{0};
};

} // namespace quantap::support
