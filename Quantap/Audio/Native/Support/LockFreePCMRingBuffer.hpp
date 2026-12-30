#pragma once

#include <atomic>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#include "PolicyTables.h"
#include "QuantapDither.hpp"
#include "RTHandoff.hpp"
#include "AudioDeadlineShared.h"
#include "QuantapWake.hpp"
#include "UnfairLock.hpp"

struct PCMRingReadSpans {
    const uint8_t* first = nullptr;
    size_t firstBytes = 0;
    const uint8_t* second = nullptr;
    size_t secondBytes = 0;
    uint64_t claim = 0;
    size_t total = 0;
};

/// SPSC-style byte ring with multi-thread droppers: consumed <= claim <= write.
/// `drop` advances `consumed` only when `!mReading`; reader catches `consumed` up to `claim`.
/// Storage is allocated once at physicalCapacityBytes; `setCapacity` only adjusts the logical modulus.
class LockFreePCMRingBuffer {
  public:
    explicit LockFreePCMRingBuffer(size_t physicalCapacityBytes);
    ~LockFreePCMRingBuffer();

    LockFreePCMRingBuffer(const LockFreePCMRingBuffer&) = delete;
    LockFreePCMRingBuffer& operator=(const LockFreePCMRingBuffer&) = delete;

    size_t write(const void* data, size_t size) { return writeBytes(data, size); }
    size_t writeDropOldest(const void* data, size_t size, int bytesPerFrame, int ceiling, bool* dropped = nullptr) QUANTAP_RT {
        return writeDropOldestGen(data, size, bytesPerFrame, ceiling, 0, false, dropped, nullptr);
    }
    /// Tagged write: refuses without copying if ring admits another generation (re-checked at commit).
    size_t writeDropOldestGen(const void* data, size_t size, int bytesPerFrame, int ceiling, uint32_t gen, bool tagged,
                              bool* dropped, bool* refused) QUANTAP_RT;
    bool admits(uint32_t gen) const QUANTAP_RT {
        const uint32_t admitted = mAdmitGen.load(std::memory_order_seq_cst);
        return admitted == 0 || admitted == gen;
    }
    bool admitsFast(uint32_t gen) const QUANTAP_RT {
        const uint32_t admitted = mAdmitGen.load(std::memory_order_acquire);
        return admitted == 0 || admitted == gen;
    }
    uint32_t admittedGeneration() const { return mAdmitGen.load(std::memory_order_acquire); }
    uint64_t staleRefused() const { return mStaleRefused.load(std::memory_order_relaxed); }
    uint64_t totalWritten() const { return mWrite.load(std::memory_order_acquire); }
    uint64_t totalConsumed() const { return mConsumed.load(std::memory_order_acquire); }
    /// Admit only `gen`: wait out any in-flight write (10 ms cap), then wipe.
    int admitGeneration(uint32_t gen) {
        mAdmitGen.store(gen, std::memory_order_seq_cst);
        // Dekker pair with the producer: it sees `gen` at commit, or we see its odd epoch and wait for it.
        const uint64_t epoch = mProducerEpoch.load(std::memory_order_seq_cst);
        int rc = 0;
        if ((epoch & 1ull) != 0ull) {
            const uint64_t deadline = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + 10'000'000ULL;
            mEpochWaiters.fetch_add(1, std::memory_order_seq_cst);
            while (mProducerEpoch.load(std::memory_order_seq_cst) == epoch) {
                const uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
                if (now >= deadline) {
                    rc = -1;
                    break;
                }
                if (mEpochIdle) {
                    (void)mEpochIdle.waitFor(static_cast<long long>(deadline - now));
                } else {
                    sched_yield();
                }
            }
            mEpochWaiters.fetch_sub(1, std::memory_order_seq_cst);
        }
        wipe();
        return rc;
    }
    size_t read(void* dest, size_t size);

    using ReadSpans = PCMRingReadSpans;
    size_t claimRead(size_t size, ReadSpans& spans) QUANTAP_RT;
    void finishRead(const ReadSpans& spans) QUANTAP_RT;

    void markDiscontinuity() QUANTAP_RT {
        mDiscontinuity.store(true, std::memory_order_release);
    }
    bool takeDiscontinuity() QUANTAP_RT {
        if (!mDiscontinuity.load(std::memory_order_relaxed)) return false;
        return mDiscontinuity.exchange(false, std::memory_order_acq_rel);
    }
    double* consumerLastFrame() QUANTAP_RT { return mConsumerLast; }

    /// Timing carry: single-slot seqlock-like stamp at byte position `pos`.
    void offerOrigin(uint64_t pos, uint64_t ns) QUANTAP_RT {
        const uint32_t s = mOriginSeq.load(std::memory_order_acquire);
        if ((s & 1u) != 0u) return;
        mOriginPos.store(pos, std::memory_order_relaxed);
        mOriginNs.store(ns, std::memory_order_relaxed);
        mOriginSeq.store(s + 1u, std::memory_order_release);
    }
    bool takeOrigin(uint64_t from, uint64_t to, uint64_t* pos, uint64_t* ns) QUANTAP_RT {
        uint32_t s = mOriginSeq.load(std::memory_order_acquire);
        if ((s & 1u) == 0u) return false;
        const uint64_t p = mOriginPos.load(std::memory_order_relaxed);
        const uint64_t n = mOriginNs.load(std::memory_order_relaxed);
        if (p >= to) return false;
        if (!mOriginSeq.compare_exchange_strong(s, s + 1u, std::memory_order_acq_rel)) return false;
        if (p < from || pos == nullptr || ns == nullptr) return false;
        *pos = p;
        *ns = n;
        return true;
    }
    void clearOrigin() QUANTAP_RT {
        uint32_t s = mOriginSeq.load(std::memory_order_acquire);
        if ((s & 1u) != 0u) (void)mOriginSeq.compare_exchange_strong(s, s + 1u, std::memory_order_acq_rel);
    }
    uint64_t lastReadAt() const QUANTAP_RT { return mLastReadAt; }

    /// Clearing `wake` waits until no in-flight write holds the old pointer.
    void setConsumerWake(QuantapWake* wake, std::atomic<int>* asleep = nullptr);
    size_t drop(size_t size);
    /// Stop the producer before calling `discardNewest`.
    size_t discardNewest(size_t size);
    /// Odd while `write` is in flight.
    uint64_t producerEpoch() const {
        return mProducerEpoch.load(std::memory_order_acquire);
    }
    int ioBusy() const {
        const uint64_t epoch = mProducerEpoch.load(std::memory_order_acquire);
        if ((epoch & 1ull) != 0ull) return 1;
        if (mReading.load(std::memory_order_acquire)) return 1;
        return 0;
    }
    void wipe();

    size_t availableBytes() const {
        const size_t cap = mCapacity.load(std::memory_order_acquire);
        const uint64_t w = mWrite.load(std::memory_order_acquire);
        const uint64_t claim = mClaim.load(std::memory_order_acquire);
        if (w <= claim) return 0;
        const uint64_t available = w - claim;
        return available > cap ? cap : static_cast<size_t>(available);
    }
    /// Relaxed read for UI/meter polling without barrier traffic.
    size_t publishedBytes() const {
        const size_t cap = mCapacity.load(std::memory_order_relaxed);
        const uint64_t w = mWrite.load(std::memory_order_relaxed);
        const uint64_t claim = mClaim.load(std::memory_order_relaxed);
        if (w <= claim) return 0;
        const uint64_t available = w - claim;
        return available > cap ? cap : static_cast<size_t>(available);
    }
    size_t freeSpace() const {
        const size_t cap = mCapacity.load(std::memory_order_acquire);
        const uint64_t w = mWrite.load(std::memory_order_acquire);
        const uint64_t c = mConsumed.load(std::memory_order_acquire);
        const uint64_t used = w >= c ? w - c : 0;
        return used >= cap ? 0 : static_cast<size_t>(cap - used);
    }

    size_t capacity() const { return mCapacity.load(std::memory_order_acquire); }
    size_t physicalCapacity() const { return mPhysical; }
    size_t setCapacity(size_t capacityBytes);
    void setProducerCeiling(int bytes) {
        mProducerCeiling.store(bytes > 0 ? bytes : 0, std::memory_order_release);
    }
    int producerCeiling() const {
        return effectiveCeiling(mProducerCeiling.load(std::memory_order_acquire));
    }
    /// Minimum ceiling published by consumer so fill cap never sits below consumer's lead+read+IOProc gate.
    void setConsumerFloor(int bytes) {
        const int v = bytes > 0 ? bytes : 0;
        if (mConsumerFloor.load(std::memory_order_relaxed) != v) {
            mConsumerFloor.store(v, std::memory_order_release);
        }
    }
    void setConsumerFloorFor(int leadFrames, int readFrames, int bytesPerFrame) {
        setConsumerFloor(quantap_ring_consumer_floor_frames(leadFrames, readFrames) * bytesPerFrame);
    }
    int effectiveCeiling(int ceiling) const {
        if (ceiling <= 0) return 0;
        const int floor = mConsumerFloor.load(std::memory_order_acquire);
        return ceiling > floor ? ceiling : floor;
    }

    /// Seqlock-published PCM format snapshot.
    struct Format {
        double sampleRate = kPCMMinRate;
        int32_t bitDepth = 16;
        int32_t channels = 2;
        int32_t mIsFloat = 0;
    };
    void setFormat(const Format& format) {
        quantap::support::UnfairLockGuard lock(mFormatGate);
        mFormat.write(format);
        mFormatGen.fetch_add(1, std::memory_order_release);
        mFormatPublished.store(true, std::memory_order_release);
    }
    bool hasPublishedFormat() const QUANTAP_RT {
        return mFormatPublished.load(std::memory_order_acquire);
    }
    uint32_t formatGeneration() const QUANTAP_RT {
        return mFormatGen.load(std::memory_order_acquire);
    }
    quantap::HPTPDF& sinkDither() QUANTAP_RT { return mSinkDither; }
    quantap::Psycho16Shaper& sinkPsycho16() QUANTAP_RT { return mSinkPsycho16; }
    // Consumer-thread-only sink format/shaper sync (resets Psycho16 on format change or splice).
    double sinkConsumerSampleRate(bool spliced) QUANTAP_RT {
        const uint32_t gen = formatGeneration();
        if (gen != mSinkFormatGen || spliced) {
            mSinkFormatGen = gen;
            mSinkPsycho16.resetPsycho16();
            (void)mFormat.tryRead(mSinkCachedFormat);
        }
        return mSinkCachedFormat.sampleRate;
    }
    Format loadFormat() const { return mFormat.read(); }
    bool tryLoadFormat(Format& lastGood) const QUANTAP_RT { return mFormat.tryRead(lastGood); }

    static size_t ringOffset(uint64_t pos, size_t cap) QUANTAP_RT {
        if (cap == 0) return 0;
        if (pos < static_cast<uint64_t>(cap)) return static_cast<size_t>(pos);
        if ((cap & (cap - 1)) == 0) return static_cast<size_t>(pos) & (cap - 1);
        return static_cast<size_t>(pos % cap);
    }

  private:
    size_t writeBytes(const void* data, size_t size) QUANTAP_RT;
    size_t copyCommit(const void* data, size_t size, bool tagged, uint32_t gen, bool* refused) QUANTAP_RT;
    void advanceConsumed(uint64_t target) QUANTAP_RT {
        uint64_t current = mConsumed.load(std::memory_order_acquire);
        while (current < target) {
            if (mConsumed.compare_exchange_weak(
                    current, target, std::memory_order_acq_rel, std::memory_order_acquire)) {
                return;
            }
        }
    }

    void endProducerWrite() QUANTAP_RT {
        mProducerEpoch.fetch_add(1, std::memory_order_seq_cst);
        if (mEpochWaiters.load(std::memory_order_seq_cst) != 0) mEpochIdle.signal();
    }

    // Read-mostly geometry/state shared across cores without dirtying RT claim/write lines.
    uint8_t* mStorage;
    size_t mPhysical;
    std::atomic<size_t> mCapacity;
    std::atomic<bool> mResizing{false};
    std::atomic<int> mConsumerFloor{0};

    // Apple Silicon coherency granule is 128 B: isolate producer-hot, consumer
    // claim-hot, consumer finish-hot, control, and sink-dither lines.
    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> mWrite;
    std::atomic<uint64_t> mProducerEpoch{0};
    std::atomic<int> mEpochWaiters{0};
    std::atomic<uint32_t> mAdmitGen{0};
    std::atomic<uint64_t> mStaleRefused{0};
    std::atomic<int> mProducerCeiling{0};
    std::atomic<QuantapWake*> mConsumerWake{nullptr};
    std::atomic<std::atomic<int>*> mConsumerAsleep{nullptr};
    QuantapWake mEpochIdle;

    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> mClaim;
    std::atomic<bool> mReading;

    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> mConsumed;

    alignas(kQuantapCacheLineBytes) std::atomic<bool> mDiscontinuity{false};
    double mConsumerLast[8] = {};
    uint64_t mLastReadAt = 0;

    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> mOriginSeq{0};
    std::atomic<uint64_t> mOriginPos{0};
    std::atomic<uint64_t> mOriginNs{0};

    alignas(kQuantapCacheLineBytes) Seqlock<Format> mFormat{Format{}};
    std::atomic<bool> mFormatPublished{false};
    std::atomic<uint32_t> mFormatGen{0};
    quantap::support::UnfairLock mFormatGate;
    quantap::support::UnfairLock mConsumerWakeLock;

    alignas(kQuantapCacheLineBytes) quantap::HPTPDF mSinkDither{0x51A7D17Eu};
    quantap::Psycho16Shaper mSinkPsycho16{};
    Format mSinkCachedFormat{};
    uint32_t mSinkFormatGen{0};
};

#if QUANTAP_TEST_HOOKS
extern void (*quantapPCMRingTestBeforeCommit)(LockFreePCMRingBuffer* ring);
#endif

inline void quantapPCMRingCopyIn(
    uint8_t* storage, uint64_t pos, const uint8_t* src, size_t size, size_t cap) {
    if (storage == nullptr || src == nullptr || size == 0 || cap == 0) return;
    if (size > cap) size = cap;
    const size_t start = LockFreePCMRingBuffer::ringOffset(pos, cap);
    const size_t tillEnd = cap - start;
    if (size <= tillEnd) {
        std::memcpy(storage + start, src, size);
    } else {
        std::memcpy(storage + start, src, tillEnd);
        std::memcpy(storage, src + tillEnd, size - tillEnd);
    }
}

void quantapRingDeclickRead(
    LockFreePCMRingBuffer* pcm, uint8_t* dest, int n, int bpf, int channels, int isFloat, bool spliced) QUANTAP_RT;
