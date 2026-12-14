#include "SpectrumSharedBufferDoor.h"
#include "SpectrumSharedBufferDoorInternal.hpp"

#include "SpectrumPresentClock.hpp"
#include "SpectrumPumpPublishDoorInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <os/lock.h>
#include <time.h>

// Store locking and interpolated lane copies for `SpectrumPresentClock`.

namespace {

constexpr int kLaneCount = quantapSpectrumLaneCount;
constexpr int kSlots = quantapSharedBuffer::kFrameSlots;

using quantapSharedBuffer::FrameSlot;
using quantapSharedBuffer::SpectrumLaneBuf;

int slotAt(const QuantapSpectrumStore& store, int age) {
    return ((store.newest - age) % kSlots + kSlots) % kSlots;
}

bool sameLayout(const SpectrumLaneBuf& a, const SpectrumLaneBuf& b) {
    return a.fftSize == b.fftSize && a.sampleRate == b.sampleRate && a.db.size() == b.db.size() &&
           !a.db.empty();
}

void blendPlane(
    const std::vector<float>& a,
    const std::vector<float>& b,
    float weight,
    float* out,
    int cap,
    int* count,
    int* total) {
    const int n = static_cast<int>(b.size());
    *total = n;
    if (out == nullptr) {
        *count = n;
        return;
    }
    if (cap <= 0 || n <= 0) {
        *count = 0;
        return;
    }
    const int copy = std::min(n, cap);
    if (a.size() == b.size()) {
        quantapSpectrumPresent::lerpBins(a.data(), b.data(), copy, weight, out);
    } else {
        std::copy(b.begin(), b.begin() + copy, out);
    }
    *count = copy;
}

/// Layout change (rate/FFT/bins/visibility) cuts cleanly to `newer` without re-mapping bins.
void copyLaneMasked(
    const SpectrumLaneBuf& src,
    bool wantPrimary,
    bool wantSecondary,
    QuantapSpectrumLaneOut* out) {
    if (!wantPrimary && !wantSecondary) {
        out->dbCount = 0;
        out->dbTotal = 0;
        out->dbSecondaryCount = 0;
        out->dbSecondaryTotal = 0;
        out->sampleRate = 0;
        out->fftSize = 0;
        return;
    }
    if (wantSecondary) {
        quantapSharedBuffer::fillLaneOut(src, out);
        return;
    }
    out->sampleRate = src.sampleRate;
    out->fftSize = src.fftSize;
    const int n = static_cast<int>(src.db.size());
    out->dbTotal = n;
    if (out->db != nullptr && out->dbCap > 0 && n > 0) {
        const int copy = std::min(n, out->dbCap);
        std::copy(src.db.begin(), src.db.begin() + copy, out->db);
        out->dbCount = copy;
    } else {
        out->dbCount = out->db == nullptr ? n : 0;
    }
    out->dbSecondaryCount = 0;
    out->dbSecondaryTotal = 0;
}

void blendLaneOut(
    const SpectrumLaneBuf& older,
    const SpectrumLaneBuf& newer,
    float weight,
    bool wantPrimary,
    bool wantSecondary,
    QuantapSpectrumLaneOut* out) {
    if (!wantPrimary && !wantSecondary) {
        copyLaneMasked(newer, false, false, out);
        return;
    }
    if (weight <= 0.0f) {
        copyLaneMasked(older, wantPrimary, wantSecondary, out);
        return;
    }
    if (weight >= 1.0f || !sameLayout(older, newer)) {
        copyLaneMasked(newer, wantPrimary, wantSecondary, out);
        return;
    }
    out->sampleRate = newer.sampleRate;
    out->fftSize = newer.fftSize;
    if (wantPrimary) {
        blendPlane(older.db, newer.db, weight, out->db, out->dbCap, &out->dbCount, &out->dbTotal);
    } else {
        out->dbCount = 0;
        out->dbTotal = 0;
    }
    if (wantSecondary) {
        blendPlane(
            older.dbSecondary,
            newer.dbSecondary,
            weight,
            out->dbSecondary,
            out->dbSecondaryCap,
            &out->dbSecondaryCount,
            &out->dbSecondaryTotal);
    } else {
        out->dbSecondaryCount = 0;
        out->dbSecondaryTotal = 0;
    }
}

void copySlotLocked(
    const FrameSlot& slot,
    uint32_t laneMask,
    uint32_t secMask,
    QuantapSpectrumLaneOut* lanes,
    QuantapSpectrumFrameScalars* scalars) {
    for (int i = 0; i < kLaneCount; ++i) {
        const uint32_t bit = 1u << i;
        copyLaneMasked(slot.lanes[i], (laneMask & bit) != 0, (secMask & bit) != 0, &lanes[i]);
    }
    *scalars = slot.scalars;
}

bool presentFor(const QuantapSpectrumStore& store, uint64_t seq, double* present) {
    if (!store.sampler.running) {
        return false;
    }
    *present = store.presented;
    if (seq == 0) {
        return true;
    }
    for (const auto& mark : store.marks) {
        if (mark.seq == seq) {
            *present = mark.present;
            break;
        }
    }
    return true;
}

void copyPresentLocked(
    const QuantapSpectrumStore& store,
    uint64_t seq,
    uint32_t laneMask,
    uint32_t secMask,
    QuantapSpectrumLaneOut* lanes,
    QuantapSpectrumFrameScalars* scalars) {
    double present = 0;
    if (store.count <= 1 || !presentFor(store, seq, &present)) {
        copySlotLocked(store.slots[store.newest], laneMask, secMask, lanes, scalars);
        return;
    }
    double stamps[kSlots]{};
    int index[kSlots]{};
    for (int age = store.count - 1, i = 0; age >= 0; --age, ++i) {
        index[i] = slotAt(store, age);
        stamps[i] = store.slots[index[i]].stamp;
    }
    const quantapSpectrumPresent::Bracket b =
        quantapSpectrumPresent::bracketAt(stamps, store.count, present);
    if (b.older < 0 || b.newer < 0) {
        copySlotLocked(store.slots[store.newest], laneMask, secMask, lanes, scalars);
        return;
    }
    const FrameSlot& older = store.slots[index[b.older]];
    const FrameSlot& newer = store.slots[index[b.newer]];
    for (int i = 0; i < kLaneCount; ++i) {
        const uint32_t bit = 1u << i;
        blendLaneOut(
            older.lanes[i], newer.lanes[i], b.weight, (laneMask & bit) != 0, (secMask & bit) != 0, &lanes[i]);
    }
    *scalars = b.weight > 0.0f ? newer.scalars : older.scalars;
}

} // namespace

double quantapSharedBuffer::hostSeconds() {
    return static_cast<double>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) * 1e-9;
}

void quantapSharedBuffer::publishStamped(
    QuantapSpectrumStore* store,
    const QuantapSpectrumLaneIn* lanes,
    const QuantapSpectrumFrameScalars* scalars,
    double contentSeconds,
    double hostNow) {
    if (store == nullptr || lanes == nullptr || scalars == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard pubGuard(store->publishLock);
    for (int i = 0; i < kLaneCount; ++i) {
        store->staging.lanes[i].assignFrom(lanes[i]);
    }
    store->staging.scalars = *scalars;
    QuantapSpectrumChrome stagedChrome{};
    deriveChrome(store->staging, &stagedChrome);

    quantap::support::UnfairLockGuard guard(store->lock);
    if (scalars->hopSeq == 0) {
        store->count = 0;
        store->clock.reset();
        store->sampler.reset();
    }
    const bool sameHop = store->count > 0 && store->slots[store->newest].scalars.hopSeq == scalars->hopSeq;
    if (!sameHop) {
        store->newest = store->count == 0 ? 0 : (store->newest + 1) % kSlots;
        store->count = std::min(store->count + 1, kSlots);
        const double stamp = store->clock.stamp(contentSeconds, hostNow);
        store->slots[store->newest].stamp = stamp;
        store->sampler.noteFrame(stamp, hostNow);
    }
    FrameSlot& slot = store->slots[store->newest];
    for (int i = 0; i < kLaneCount; ++i) {
        std::swap(slot.lanes[i], store->staging.lanes[i]);
    }
    slot.scalars = *scalars;
    store->cachedHopSeq.store(scalars->hopSeq, std::memory_order_release);
    store->chrome = stagedChrome;
    store->cachedChrome.store(store->chrome);
    store->generation += 1;
}

uint64_t quantap_spectrum_store_present_tick(
    QuantapSpectrumStore* store,
    double targetHostSeconds,
    QuantapSpectrumPresentTick* out) {
    if (store == nullptr) {
        return 0;
    }
    quantap::support::UnfairLockGuard guard(store->lock);
    if (std::isfinite(targetHostSeconds) && targetHostSeconds > 0.0) {
        const double present = store->sampler.tick(targetHostSeconds);
        const bool moved = store->sampler.running && present != store->presented;
        if (moved || store->generation != store->presentedGeneration) {
            store->presentSeq += 1;
            store->presented = present;
            store->presentedGeneration = store->generation;
            store->marks[store->nextMark] = {store->presentSeq, present};
            store->nextMark = (store->nextMark + 1) % quantapSharedBuffer::kPresentMarks;
        }
    }
    const uint64_t seq = store->presentSeq;
    if (out != nullptr) {
        out->presentSeq = seq;
        out->presentSeconds = store->presented;
        out->latencySeconds = store->sampler.latency();
        out->newestSeconds = store->count > 0 ? store->slots[store->newest].stamp : 0.0;
        out->running = store->sampler.running ? 1 : 0;
    }
    return seq;
}

void quantap_spectrum_store_copy_present_masked(
    QuantapSpectrumStore* store,
    uint64_t presentSeq,
    uint32_t laneMask,
    uint32_t secMask,
    QuantapSpectrumLaneOut* lanes,
    QuantapSpectrumFrameScalars* scalars) {
    if (store == nullptr || lanes == nullptr || scalars == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard guard(store->lock);
    copyPresentLocked(*store, presentSeq, laneMask, secMask, lanes, scalars);
}

void quantap_spectrum_store_copy_present(
    QuantapSpectrumStore* store,
    uint64_t presentSeq,
    QuantapSpectrumLaneOut* lanes,
    QuantapSpectrumFrameScalars* scalars) {
    quantap_spectrum_store_copy_present_masked(store, presentSeq, ~0u, ~0u, lanes, scalars);
}
