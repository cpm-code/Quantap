#include "LockFreePCMRingBuffer.hpp"
#include <memory>
#include "LockFreePCMRingBuffer.h"
#include <cstdint>
#include <new>
#include "QuantapAtomic.h"
#include "QuantapWake.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sched.h>

extern "C" {

static size_t clampSize(intptr_t value) {
    return value > 0 ? static_cast<size_t>(value) : 0;
}

QuantapPCMRing* quantap_pcm_ring_storage_create(intptr_t physicalCapacityBytes) {
    auto ring = std::unique_ptr<LockFreePCMRingBuffer>(
        new (std::nothrow) LockFreePCMRingBuffer(clampSize(physicalCapacityBytes)));
    return reinterpret_cast<QuantapPCMRing*>(ring.release());
}

void quantap_pcm_ring_storage_destroy(QuantapPCMRing* ring) {
    auto owned = std::unique_ptr<LockFreePCMRingBuffer>(reinterpret_cast<LockFreePCMRingBuffer*>(ring));
}

void* quantap_pcm_ring_storage_raw(QuantapPCMRing* ring) {
    return reinterpret_cast<LockFreePCMRingBuffer*>(ring);
}

static LockFreePCMRingBuffer* asCpp(QuantapPCMRing* ring) {
    return reinterpret_cast<LockFreePCMRingBuffer*>(ring);
}

static const LockFreePCMRingBuffer* asCppC(const QuantapPCMRing* ring) {
    return reinterpret_cast<const LockFreePCMRingBuffer*>(ring);
}

size_t quantap_pcm_ring_storage_write(QuantapPCMRing* ring, const void* data, intptr_t length) {
    if (!ring || !data) return 0;
    return asCpp(ring)->write(data, clampSize(length));
}

size_t quantap_pcm_ring_storage_read(QuantapPCMRing* ring, void* dest, intptr_t maxLength) {
    if (!ring || !dest) return 0;
    return asCpp(ring)->read(dest, clampSize(maxLength));
}

size_t quantap_pcm_ring_storage_drop(QuantapPCMRing* ring, intptr_t length) {
    if (!ring) return 0;
    return asCpp(ring)->drop(clampSize(length));
}

size_t quantap_pcm_ring_storage_discard_newest(QuantapPCMRing* ring, intptr_t length) {
    if (!ring) return 0;
    return asCpp(ring)->discardNewest(clampSize(length));
}

void quantap_pcm_ring_storage_wipe(QuantapPCMRing* ring) {
    if (ring) asCpp(ring)->wipe();
}

void quantap_pcm_ring_storage_reset_generation(QuantapPCMRing* ring) {
    if (ring) (void)asCpp(ring)->admitGeneration(0);
}

size_t quantap_pcm_ring_storage_available(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->availableBytes() : 0;
}

size_t quantap_pcm_ring_storage_published(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->publishedBytes() : 0;
}

size_t quantap_pcm_ring_storage_free_space(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->freeSpace() : 0;
}

size_t quantap_pcm_ring_storage_capacity(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->capacity() : 0;
}

size_t quantap_pcm_ring_storage_physical_capacity(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->physicalCapacity() : 0;
}

size_t quantap_pcm_ring_storage_set_capacity(QuantapPCMRing* ring, intptr_t capacityBytes) {
    if (!ring) return 0;
    return asCpp(ring)->setCapacity(clampSize(capacityBytes));
}

uint64_t quantap_pcm_ring_producer_epoch(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->producerEpoch() : 0;
}

int quantap_pcm_ring_io_busy(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->ioBusy() : 0;
}

void quantap_pcm_ring_storage_set_producer_ceiling(QuantapPCMRing* ring, int bytes) {
    if (ring) asCpp(ring)->setProducerCeiling(bytes);
}

void quantap_pcm_ring_set_consumer_floor(QuantapPCMRing* ring, int bytes) {
    if (ring) asCpp(ring)->setConsumerFloor(bytes);
}

int quantap_pcm_ring_storage_producer_ceiling(const QuantapPCMRing* ring) {
    return ring ? asCppC(ring)->producerCeiling() : 0;
}

void quantap_pcm_ring_set_format(QuantapPCMRing* ring, QuantapPCMRingFormat format) {
    if (!ring) return;
    LockFreePCMRingBuffer::Format next;
    next.sampleRate = format.sampleRate;
    next.bitDepth = format.bitDepth;
    next.channels = format.channels;
    next.mIsFloat = format.isFloat;
    asCpp(ring)->setFormat(next);
}

QuantapPCMRingFormat quantap_pcm_ring_load_format(const QuantapPCMRing* ring) {
    LockFreePCMRingBuffer::Format src =
        ring ? asCppC(ring)->loadFormat() : LockFreePCMRingBuffer::Format{};
    QuantapPCMRingFormat out{};
    out.sampleRate = src.sampleRate;
    out.bitDepth = src.bitDepth;
    out.channels = src.channels;
    out.isFloat = src.mIsFloat;
    return out;
}

uint64_t quantap_pcm_ring_stale_refused(const QuantapPCMRing* ring) { return ring ? asCppC(ring)->staleRefused() : 0; }
uint64_t quantap_pcm_ring_total_written(const QuantapPCMRing* ring) { return ring ? asCppC(ring)->totalWritten() : 0; }
uint64_t quantap_pcm_ring_total_consumed(const QuantapPCMRing* ring) { return ring ? asCppC(ring)->totalConsumed() : 0; }

} // extern "C"

LockFreePCMRingBuffer::LockFreePCMRingBuffer(size_t physicalCapacityBytes)
    : mStorage(nullptr),
      mPhysical(0),
      mCapacity(0) {
    if (physicalCapacityBytes > 0) {
        mStorage = static_cast<uint8_t*>(std::calloc(physicalCapacityBytes, 1));
        if (mStorage != nullptr) {
            mPhysical = physicalCapacityBytes;
            prefaultBytes(mStorage, mPhysical);
        }
    }
    mCapacity.store(mPhysical, std::memory_order_relaxed);
    mWrite.store(0, std::memory_order_relaxed);
    mClaim.store(0, std::memory_order_relaxed);
    mConsumed.store(0, std::memory_order_relaxed);
    mReading.store(false, std::memory_order_relaxed);
    mEpochIdle.open();
}

LockFreePCMRingBuffer::~LockFreePCMRingBuffer() {
    mEpochIdle.close();
    std::free(mStorage);
}

void LockFreePCMRingBuffer::setConsumerWake(QuantapWake* wake, std::atomic<int>* asleep) {
    quantap::support::UnfairLockGuard lock(mConsumerWakeLock);
    QuantapWake* old = mConsumerWake.load(std::memory_order_relaxed);
    std::atomic<int>* oldAsleep = mConsumerAsleep.load(std::memory_order_relaxed);
    if (old == wake && oldAsleep == asleep) return;
    if (old != nullptr) {
        mConsumerWake.store(nullptr, std::memory_order_seq_cst);
        // Dekker pair with endProducerWrite: it sees the waiter, or we see the new epoch.
        mEpochWaiters.fetch_add(1, std::memory_order_seq_cst);
        uint64_t epoch = mProducerEpoch.load(std::memory_order_seq_cst);
        while ((epoch & 1ull) != 0ull) {
            if (mEpochIdle)
                mEpochIdle.wait();
            else
                sched_yield();
            epoch = mProducerEpoch.load(std::memory_order_seq_cst);
        }
        mEpochWaiters.fetch_sub(1, std::memory_order_acq_rel);
    }
    mConsumerAsleep.store(asleep, std::memory_order_release);
    if (wake != nullptr) {
        mConsumerWake.store(wake, std::memory_order_release);
    }
}

#if QUANTAP_TEST_HOOKS
void (*quantapPCMRingTestBeforeCommit)(LockFreePCMRingBuffer*) = nullptr;
#endif
size_t LockFreePCMRingBuffer::writeBytes(const void* data, size_t size) QUANTAP_RT {
    mProducerEpoch.fetch_add(1, std::memory_order_seq_cst); // odd: discardNewest / setCapacity refuse
    if (mResizing.load(std::memory_order_seq_cst)) {
        endProducerWrite();
        return 0;
    }
    bool refused = false;
    const size_t n = copyCommit(data, size, false, 0, &refused);
    endProducerWrite();
    return n;
}

size_t LockFreePCMRingBuffer::copyCommit(
    const void* data, size_t size, bool tagged, uint32_t gen, bool* refused) QUANTAP_RT {
    const size_t cap = mCapacity.load(std::memory_order_acquire);
    if (size == 0 || cap == 0 || data == nullptr || mStorage == nullptr) return 0;
    const uint64_t w = mWrite.load(std::memory_order_relaxed);
    const uint64_t c = mConsumed.load(std::memory_order_acquire);
    const uint64_t used = w >= c ? w - c : 0;
    const size_t freeBytes = used >= cap ? 0 : static_cast<size_t>(cap - used);
    const size_t toWrite = std::min(size, freeBytes);
    if (toWrite == 0) return 0;
    quantapPCMRingCopyIn(mStorage, w, static_cast<const uint8_t*>(data), toWrite, cap);
#if QUANTAP_TEST_HOOKS
    if (quantapPCMRingTestBeforeCommit != nullptr) quantapPCMRingTestBeforeCommit(this);
#endif
    // Commit check: a generation admitted after entry keeps these bytes invisible.
    if (tagged && !admits(gen)) {
        mStaleRefused.fetch_add(1, std::memory_order_relaxed);
        *refused = true;
        return 0;
    }
    QuantapWake* wake = mConsumerWake.load(std::memory_order_acquire);
    if (wake == nullptr) {
        mWrite.store(w + toWrite, std::memory_order_release);
    } else {
        std::atomic<int>* asleep = mConsumerAsleep.load(std::memory_order_relaxed);
        if (asleep == nullptr) {
            mWrite.store(w + toWrite, std::memory_order_release);
            wake->signal();
        } else {
            // Dekker pair with consumer sleep: seq_cst mWrite then seq_cst asleep check.
            mWrite.store(w + toWrite, std::memory_order_seq_cst);
            if (asleep->load(std::memory_order_seq_cst) != 0 &&
                asleep->exchange(0, std::memory_order_seq_cst) != 0) {
                wake->signal();
            }
        }
    }
    return toWrite;
}

size_t LockFreePCMRingBuffer::drop(size_t size) {
    const size_t cap = mCapacity.load(std::memory_order_acquire);
    if (size == 0 || cap == 0) return 0;

    uint64_t claim = mClaim.load(std::memory_order_acquire);
    size_t toDrop = 0;
    // RT-BOUND: CAS retry; claim only moves forward and write bounds it.
    for (;;) {
        const uint64_t w = mWrite.load(std::memory_order_acquire);
        if (w <= claim) {
            if (!mReading.load(std::memory_order_seq_cst)) advanceConsumed(claim);
            return 0;
        }
        const uint64_t available = w - claim;
        toDrop = static_cast<size_t>(std::min<uint64_t>(size, available));
        if (toDrop > cap) toDrop = cap;
        if (toDrop == 0) return 0;
        if (mClaim.compare_exchange_weak(claim, claim + toDrop,
                                         std::memory_order_seq_cst,
                                         std::memory_order_acquire)) {
            break;
        }
    }

    // Dekker pair with finishRead(): either we see !mReading and advance mConsumed,
    // or finishRead() sees our mClaim increment after clearing mReading.
    if (!mReading.load(std::memory_order_seq_cst)) {
        advanceConsumed(claim + toDrop);
    }
    return toDrop;
}

size_t LockFreePCMRingBuffer::discardNewest(size_t size) {
    if (size == 0) return 0;
    bool expected = false;
    if (!mResizing.compare_exchange_strong(expected, true, std::memory_order_seq_cst)) {
        return 0;
    }
    // Dekker pair with writeBytes/writeDropOldestGen (mProducerEpoch) and claimRead (mReading).
    const uint64_t epoch = mProducerEpoch.load(std::memory_order_seq_cst);
    const bool reading = mReading.load(std::memory_order_seq_cst);
    if ((epoch & 1ull) != 0ull || reading) {
        mResizing.store(false, std::memory_order_release);
        return 0;
    }
    clearOrigin();
    size_t dropped = 0;
    uint64_t write = mWrite.load(std::memory_order_acquire);
    for (;;) {
        const uint64_t claim = mClaim.load(std::memory_order_acquire);
        if (write <= claim) break;
        const uint64_t available = write - claim;
        const size_t n = static_cast<size_t>(std::min<uint64_t>(size, available));
        if (n == 0) break;
        const uint64_t target = write - n;
        if (mWrite.compare_exchange_weak(write, target,
                                         std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
            uint64_t claimAfter = mClaim.load(std::memory_order_acquire);
            uint64_t published = target;
            while (claimAfter > published) {
                if (mWrite.compare_exchange_weak(published, claimAfter,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_acquire)) {
                    published = claimAfter;
                    break;
                }
                claimAfter = mClaim.load(std::memory_order_acquire);
            }
            const uint64_t kept = published > target ? published - target : 0;
            dropped = n > kept ? static_cast<size_t>(n - kept) : 0;
            break;
        }
    }
    mResizing.store(false, std::memory_order_release);
    return dropped;
}

void LockFreePCMRingBuffer::wipe() {
    clearOrigin();
    const uint64_t w = mWrite.load(std::memory_order_acquire);
    const uint64_t claim = mClaim.load(std::memory_order_acquire);
    if (w > claim) {
        drop(static_cast<size_t>(w - claim));
    } else if (w >= claim && !mReading.load(std::memory_order_seq_cst)) {
        advanceConsumed(claim);
    }
}

size_t LockFreePCMRingBuffer::setCapacity(size_t capacityBytes) {
    const size_t effective = std::min(capacityBytes, mPhysical);
    if (effective == 0) return mCapacity.load(std::memory_order_acquire);
    bool expected = false;
    if (!mResizing.compare_exchange_strong(expected, true, std::memory_order_seq_cst)) {
        return mCapacity.load(std::memory_order_acquire);
    }
    const uint64_t epoch = mProducerEpoch.load(std::memory_order_seq_cst);
    const bool reading = mReading.load(std::memory_order_seq_cst);
    if ((epoch & 1ull) != 0ull || reading) {
        mResizing.store(false, std::memory_order_release);
        return mCapacity.load(std::memory_order_acquire);
    }
    mCapacity.store(effective, std::memory_order_seq_cst);
    wipe();
    mResizing.store(false, std::memory_order_release);
    return effective;
}

size_t LockFreePCMRingBuffer::claimRead(size_t size, ReadSpans& spans) QUANTAP_RT {
    spans = ReadSpans{};
    if (size == 0 || mStorage == nullptr) return 0;

    mReading.store(true, std::memory_order_seq_cst);
    if (mResizing.load(std::memory_order_seq_cst)) {
        mReading.store(false, std::memory_order_seq_cst);
        advanceConsumed(mClaim.load(std::memory_order_seq_cst));
        return 0;
    }
    const size_t cap = mCapacity.load(std::memory_order_acquire);
    if (cap == 0) {
        mReading.store(false, std::memory_order_seq_cst);
        advanceConsumed(mClaim.load(std::memory_order_seq_cst));
        return 0;
    }

    uint64_t claim = mClaim.load(std::memory_order_acquire);
    size_t toRead = 0;
    // RT-BOUND: CAS retry; claim only moves forward and write bounds it.
    for (;;) {
        const uint64_t w = mWrite.load(std::memory_order_acquire);
        if (w <= claim) {
            mReading.store(false, std::memory_order_seq_cst);
            advanceConsumed(mClaim.load(std::memory_order_seq_cst));
            return 0;
        }
        toRead = static_cast<size_t>(std::min<uint64_t>(size, w - claim));
        if (toRead > cap) toRead = cap;
        if (toRead == 0) {
            mReading.store(false, std::memory_order_seq_cst);
            advanceConsumed(mClaim.load(std::memory_order_seq_cst));
            return 0;
        }
        if (mClaim.compare_exchange_weak(claim, claim + toRead,
                                         std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
            break;
        }
    }
    const size_t start = ringOffset(claim, cap);
    const size_t tillEnd = cap - start;
    spans.claim = claim;
    mLastReadAt = spans.claim;
    spans.total = toRead;
    spans.first = mStorage + start;
    spans.firstBytes = std::min(toRead, tillEnd);
    if (toRead > tillEnd) {
        spans.second = mStorage;
        spans.secondBytes = toRead - tillEnd;
    }
    return toRead;
}

void LockFreePCMRingBuffer::finishRead(const ReadSpans& spans) QUANTAP_RT {
    if (spans.total == 0) return;
    advanceConsumed(spans.claim + spans.total);
    // Dekker pair with drop(): publish !mReading before reloading mClaim to catch concurrent drops.
    mReading.store(false, std::memory_order_seq_cst);
    const uint64_t claimNow = mClaim.load(std::memory_order_seq_cst);
    if (claimNow > mConsumed.load(std::memory_order_relaxed)) {
        advanceConsumed(claimNow);
    }
}

size_t LockFreePCMRingBuffer::read(void* dest, size_t size) {
    if (dest == nullptr) return 0;
    ReadSpans spans;
    const size_t n = claimRead(size, spans);
    if (n == 0) return 0;
    auto* out = static_cast<uint8_t*>(dest);
    std::memcpy(out, spans.first, spans.firstBytes);
    if (spans.secondBytes > 0) std::memcpy(out + spans.firstBytes, spans.second, spans.secondBytes);
    finishRead(spans);
    return n;
}

size_t LockFreePCMRingBuffer::writeDropOldestGen(
    const void* data, size_t size, int bytesPerFrame, int ceiling, uint32_t gen, bool tagged, bool* dropped,
    bool* refused) QUANTAP_RT {
    if (dropped != nullptr) *dropped = false;
    if (refused != nullptr) *refused = false;
    if (data == nullptr || size == 0 || bytesPerFrame <= 0) return 0;
    const size_t bpf = static_cast<size_t>(bytesPerFrame);
    const size_t aligned = (size / bpf) * bpf;
    if (aligned == 0) return 0;
    // Odd before any drop: admitGeneration waits out this whole write.
    mProducerEpoch.fetch_add(1, std::memory_order_seq_cst);
    if (mResizing.load(std::memory_order_seq_cst)) {
        endProducerWrite();
        if (refused != nullptr) *refused = true;
        return 0;
    }
    bool lost = false;
    size_t wrote = 0;
    if (tagged && !admitsFast(gen)) {
        mStaleRefused.fetch_add(1, std::memory_order_relaxed);
        lost = true;
    } else {
        bool didDrop = false;
        const size_t ringCap = mCapacity.load(std::memory_order_acquire);
        const uint64_t w = mWrite.load(std::memory_order_relaxed);
        uint64_t c = mConsumed.load(std::memory_order_acquire);
        const auto freeFrom = [ringCap, w](uint64_t consumed) {
            const uint64_t used = w >= consumed ? w - consumed : 0;
            return used >= ringCap ? size_t{0} : static_cast<size_t>(ringCap - used);
        };
        const size_t freeFrames = (freeFrom(c) / bpf) * bpf;
        if (freeFrames < aligned) {
            drop(aligned - freeFrames);
            c = mConsumed.load(std::memory_order_acquire);
            didDrop = true;
        }
        const int cap = effectiveCeiling(ceiling);
        if (cap > 0) {
            const uint64_t claim = mClaim.load(std::memory_order_acquire);
            const size_t avail = w <= claim ? size_t{0} : std::min(static_cast<size_t>(w - claim), ringCap);
            if (avail + aligned > static_cast<size_t>(cap)) {
                const size_t over = avail + aligned - static_cast<size_t>(cap);
                const size_t toDrop = std::min(((over + bpf - 1) / bpf) * bpf, avail);
                if (toDrop > 0) {
                    drop(toDrop);
                    c = mConsumed.load(std::memory_order_acquire);
                    didDrop = true;
                }
            }
        }
        const size_t writable = (freeFrom(c) / bpf) * bpf;
        const size_t toWrite = std::min(aligned, writable);
        if (toWrite < aligned) didDrop = true;
        if (didDrop) markDiscontinuity();
        if (dropped != nullptr) *dropped = didDrop;
        if (toWrite > 0) wrote = copyCommit(data, toWrite, tagged, gen, &lost);
    }
    endProducerWrite();
    if (refused != nullptr) *refused = lost;
    return wrote;
}
