#pragma once

#include "RTHandoff.hpp"
#include "UnfairLock.hpp"

#include <type_traits>

namespace quantapSharedBuffer {

/// Lock-serialized-writer, multi-reader lock-free seqlock snapshot backed by `Seqlock<T>`.
template <typename T>
class AtomicSeqlockSlot {
    static_assert(std::is_trivially_copyable_v<T>);

  public:
    AtomicSeqlockSlot() noexcept = default;

    void store(const T& value) noexcept {
        mSlot.write(value);
    }

    bool load(T& out) const noexcept {
        return mSlot.tryRead(out);
    }

  private:
    Seqlock<T> mSlot;
};

template <typename T>
struct TryPublishSlot {
    T live{};
    AtomicSeqlockSlot<T> cached;

    void seed(const T& initial) noexcept {
        live = initial;
        cached.store(initial);
    }

    bool tryPublish(quantap::support::UnfairLock& l, const T& value) noexcept {
        if (!l.tryLock()) {
            return false;
        }
        live = value;
        cached.store(value);
        l.unlock();
        return true;
    }

    void trySnapshot(quantap::support::UnfairLock& l, T& out, const T& fallback = T{}) noexcept {
        if (l.tryLock()) {
            out = live;
            l.unlock();
        } else if (!cached.load(out)) {
            out = fallback;
        }
    }
};

} // namespace quantapSharedBuffer
