#pragma once

#include "RTHandoff.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

/// Bounded Vyukov MPSC slot ring (RT-safe tryPush/tryPop; N must be power of two).
template <typename T, size_t N>
class LockFreeMPSC {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
    static_assert(std::is_trivially_copyable<T>::value, "T must be POD for RT copy");

  public:
    LockFreeMPSC() {
        reset();
    }

    bool tryPush(const T& value) {
        size_t pos = mEnqueuePos.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = mSlots[pos & (N - 1)];
            const size_t seq = slot.sequence.load(std::memory_order_acquire);
            const std::intptr_t diff = static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos);
            if (diff == 0) {
                if (mEnqueuePos.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                    slot.value = value;
                    slot.sequence.store(pos + 1, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = mEnqueuePos.load(std::memory_order_relaxed);
            }
        }
    }

    bool tryPop(T& out) {
        size_t pos = mDequeuePos.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = mSlots[pos & (N - 1)];
            const size_t seq = slot.sequence.load(std::memory_order_acquire);
            const std::intptr_t diff = static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos + 1);
            if (diff == 0) {
                if (mDequeuePos.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                    out = slot.value;
                    slot.sequence.store(pos + N, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = mDequeuePos.load(std::memory_order_relaxed);
            }
        }
    }

    /// Not concurrent-safe; tests/reset only.
    void clear() {
        reset();
    }

    static constexpr size_t capacity() { return N; }

    size_t size() const {
        const size_t w = mEnqueuePos.load(std::memory_order_acquire);
        const size_t r = mDequeuePos.load(std::memory_order_acquire);
        return w >= r ? (w - r) : 0;
    }

  private:
    struct alignas(kQuantapCacheLineBytes) Slot {
        std::atomic<size_t> sequence{0};
        T value{};
    };

    void reset() {
        for (size_t i = 0; i < N; ++i) {
            mSlots[i].sequence.store(i, std::memory_order_relaxed);
        }
        mEnqueuePos.store(0, std::memory_order_relaxed);
        mDequeuePos.store(0, std::memory_order_release);
    }

    Slot mSlots[N];
    alignas(kQuantapCacheLineBytes) std::atomic<size_t> mEnqueuePos;
    alignas(kQuantapCacheLineBytes) std::atomic<size_t> mDequeuePos;
};
