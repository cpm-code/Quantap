#pragma once

#include "QuantapAtomic.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <sched.h>
#include <type_traits>

inline constexpr size_t kQuantapCacheLineBytes = 128;

/// Double-slot seqlock: writer fills inactive slot then flips `mActive` so readers never face an odd seq.
template <typename T>
class Seqlock {
    static_assert(std::is_trivially_copyable<T>::value, "Seqlock<T> needs a POD T");
    static constexpr size_t kWordCount = sizeof(T) == 0 ? 1 : (sizeof(T) + sizeof(uint64_t) - 1) / sizeof(uint64_t);

  public:
    static constexpr int kReadAttempts = 4;

    Seqlock() : Seqlock(T{}) {}
    explicit Seqlock(const T& initial) {
        storeWords(mSlots[0], initial);
        storeWords(mSlots[1], initial);
        mWriterCopy = initial;
    }
    Seqlock(const Seqlock&) = delete;
    Seqlock& operator=(const Seqlock&) = delete;

    void write(const T& value) QUANTAP_RT {
        const uint64_t nextGen = mActive.load(std::memory_order_relaxed) + 1u;
        Slot& slot = mSlots[nextGen & 1u];
        slot.seq.store((nextGen << 1u) - 1u, std::memory_order_relaxed);
        quantap_seqlock_write_fence();
        storeWords(slot, value);
        slot.seq.store(nextGen << 1u, std::memory_order_release);
        mActive.store(nextGen, std::memory_order_release);
        mWriterCopy = value;
        mVersion.fetch_add(1, std::memory_order_release);
    }

    const T& writerView() const QUANTAP_RT { return mWriterCopy; }

    /// Bounded read; leaves `lastGood` untouched on contention.
    bool tryRead(T& lastGood) const QUANTAP_RT {
        uint64_t rawWords[kWordCount]{};
        for (int attempt = 0; attempt < kReadAttempts; ++attempt) {
            const uint64_t gen = mActive.load(std::memory_order_acquire);
            const Slot& slot = mSlots[gen & 1u];
            const uint64_t expectedSeq = gen << 1u;
            const uint64_t a = slot.seq.load(std::memory_order_acquire);
            if (a != expectedSeq) continue;
            for (size_t i = 0; i < kWordCount; ++i) {
                rawWords[i] = slot.words[i].load(std::memory_order_relaxed);
            }
            quantap_seqlock_read_fence();
            const uint64_t b = slot.seq.load(std::memory_order_relaxed);
            if (b == expectedSeq) {
                std::memcpy(static_cast<void*>(&lastGood), rawWords, sizeof(T));
                return true;
            }
        }
        return false;
    }

    /// Control-side blocking read; never call on RT.
    T read() const {
        T out{};
        while (!tryRead(out)) sched_yield();
        return out;
    }

    uint64_t version() const QUANTAP_RT { return mVersion.load(std::memory_order_acquire); }

  private:
    struct alignas(kQuantapCacheLineBytes) Slot {
        std::atomic<uint64_t> seq{0};
        std::atomic<uint64_t> words[kWordCount]{};
    };

    static void storeWords(Slot& slot, const T& value) QUANTAP_RT {
        uint64_t rawWords[kWordCount]{};
        std::memcpy(rawWords, &value, sizeof(T));
        for (size_t i = 0; i < kWordCount; ++i) {
            slot.words[i].store(rawWords[i], std::memory_order_relaxed);
        }
    }

    Slot mSlots[2];
    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> mActive{0};
    std::atomic<uint64_t> mVersion{0};
    alignas(kQuantapCacheLineBytes) T mWriterCopy{};
};

template <typename T, size_t N>
class RTRing {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
    static_assert(std::is_trivially_copyable<T>::value, "RTRing<T> needs a POD T");

  public:
    bool push(const T& value) QUANTAP_RT {
        const size_t w = mWrite.load(std::memory_order_relaxed);
        const size_t r = mRead.load(std::memory_order_acquire);
        if (w - r >= N) return false;
        mSlots[w & (N - 1)] = value;
        mWrite.store(w + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& out) QUANTAP_RT {
        const size_t r = mRead.load(std::memory_order_relaxed);
        const size_t w = mWrite.load(std::memory_order_acquire);
        if (r == w) return false;
        out = mSlots[r & (N - 1)];
        mRead.store(r + 1, std::memory_order_release);
        return true;
    }

    size_t size() const QUANTAP_RT {
        const size_t w = mWrite.load(std::memory_order_acquire);
        const size_t r = mRead.load(std::memory_order_acquire);
        return w - r;
    }
    size_t freeSlots() const QUANTAP_RT { return N - size(); }
    static constexpr size_t capacity() { return N; }

  private:
    T mSlots[N]{};
    alignas(kQuantapCacheLineBytes) std::atomic<size_t> mWrite{0};
    alignas(kQuantapCacheLineBytes) std::atomic<size_t> mRead{0};
};

/// Latest-wins control -> RT pointer handoff with a retire ring back to control.
template <typename T, size_t RetireN = 8>
class RTMailbox {
  public:
    RTMailbox() = default;
    RTMailbox(const RTMailbox&) = delete;
    RTMailbox& operator=(const RTMailbox&) = delete;
    ~RTMailbox() {
        auto pending = std::unique_ptr<T>(mPending.exchange(nullptr, std::memory_order_acq_rel));
        collect();
    }

    void post(T* next) {
        collect();
        auto dropped = std::unique_ptr<T>(mPending.exchange(next, std::memory_order_acq_rel));
    }

    void collect() {
        T* old = nullptr;
        while (mRetired.pop(old)) {
            auto dropped = std::unique_ptr<T>(old);
        }
    }

    /// Control only while RT is stopped.
    void clear() {
        auto pending = std::unique_ptr<T>(mPending.exchange(nullptr, std::memory_order_acq_rel));
        collect();
    }

    /// Refuses if the retire ring is full so `retire()` never drops.
    T* take() QUANTAP_RT {
        if (mPending.load(std::memory_order_relaxed) == nullptr) return nullptr;
        if (mRetired.freeSlots() == 0) return nullptr;
        return mPending.exchange(nullptr, std::memory_order_acq_rel);
    }

    void retire(T* old) QUANTAP_RT {
        if (old != nullptr) (void)mRetired.push(old);
    }

    bool hasPending() const QUANTAP_RT { return mPending.load(std::memory_order_acquire) != nullptr; }

  private:
    std::atomic<T*> mPending{nullptr};
    RTRing<T*, RetireN> mRetired;
};
