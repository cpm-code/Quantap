#pragma once

#include "SharedBufferTryLock.hpp"

#include <atomic>
#include <cstdint>
#include <sched.h>
#include <type_traits>

/// Single-writer seqlock over trivially copyable T backed by `AtomicSeqlockSlot<T>`.
namespace quantap {
namespace control {

template <typename T>
class PublishedSnapshot {
    static_assert(std::is_trivially_copyable_v<T>, "snapshot must be trivially copyable");
    static_assert(sizeof(T) % sizeof(uint64_t) == 0, "snapshot must be whole words");

  public:
    void publish(const T& value) {
        mSlot.store(value);
        mPublishes.fetch_add(1, std::memory_order_release);
    }

    T read() const {
        T out{};
        while (!mSlot.load(out)) {
            sched_yield();
        }
        return out;
    }

    uint64_t publishes() const { return mPublishes.load(std::memory_order_acquire); }

  private:
    quantapSharedBuffer::AtomicSeqlockSlot<T> mSlot;
    std::atomic<uint64_t> mPublishes{0};
};

} // namespace control
} // namespace quantap
