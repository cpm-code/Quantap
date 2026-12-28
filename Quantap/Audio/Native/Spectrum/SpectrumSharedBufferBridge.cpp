#include "SpectrumSharedBufferBridge.h"
#include <memory>
#include "SpectrumSharedBufferBridgeInternal.hpp"
#include "SpectrumPumpPublishBridgeInternal.hpp"

#include "AudioDeadlineShared.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <os/lock.h>

static_assert(sizeof(QuantapSpectrumPublishScalarsIn) == sizeof(QuantapSpectrumFrameScalars));

namespace {

constexpr int kLaneCount = quantapSpectrumLaneCount;

using SpectrumLaneBuf = quantapSharedBuffer::SpectrumLaneBuf;
using quantapSharedBuffer::fillLaneOut;

void copyFloatSlice(const std::vector<float>& src, float* dst, int cap, int* count, int* total) {
    const int nSrc = static_cast<int>(src.size());
    *total = nSrc;
    if (dst != nullptr && cap > 0 && nSrc > 0) {
        const int n = std::min(nSrc, cap);
        std::memcpy(dst, src.data(), static_cast<size_t>(n) * sizeof(float));
        *count = n;
    } else {
        *count = (dst == nullptr) ? nSrc : 0;
    }
}

} // namespace

void quantapSharedBuffer::fillLaneOut(const SpectrumLaneBuf& src, QuantapSpectrumLaneOut* out) {
    out->sampleRate = src.sampleRate;
    out->fftSize = src.fftSize;
    copyFloatSlice(src.db, out->db, out->dbCap, &out->dbCount, &out->dbTotal);
    copyFloatSlice(
        src.dbSecondary, out->dbSecondary, out->dbSecondaryCap, &out->dbSecondaryCount, &out->dbSecondaryTotal);
}

namespace {

double nyquistOf(const SpectrumLaneBuf& lane) {
    if (!pcmRateLive(lane.sampleRate) || lane.fftSize <= 0 || lane.db.empty()) {
        return 0.0;
    }
    return lane.sampleRate * 0.5;
}

double overlayNyquistOf(const SpectrumLaneBuf lanes[kLaneCount], double dspPipeSampleRate) {
    const double pipeN = pcmRateLive(dspPipeSampleRate) ? dspPipeSampleRate * 0.5 : 0.0;
    const double dspSide = std::max({
        pipeN,
        nyquistOf(lanes[quantapSpectrumLaneDSP]),
        nyquistOf(lanes[quantapSpectrumLaneShaped]),
        nyquistOf(lanes[quantapSpectrumLaneShapedPipe]),
        nyquistOf(lanes[quantapSpectrumLaneDelta]),
        nyquistOf(lanes[quantapSpectrumLaneBypassHold]),
        nyquistOf(lanes[quantapSpectrumLaneSoloDelta]),
    });
    return dspSide > 0.0 ? dspSide : nyquistOf(lanes[quantapSpectrumLaneTap]);
}

} // namespace

void quantapSharedBuffer::deriveChrome(const FrameSlot& slot, QuantapSpectrumChrome* out) {
    const SpectrumLaneBuf* lanes = slot.lanes;
    const QuantapSpectrumFrameScalars& s = slot.scalars;
    std::memset(out, 0, sizeof(*out));
    out->hopSeq = s.hopSeq;
    out->tapSampleRate = lanes[quantapSpectrumLaneTap].sampleRate;
    out->tapNyquist = nyquistOf(lanes[quantapSpectrumLaneTap]);
    out->overlayNyquist = overlayNyquistOf(lanes, s.dspPipeSampleRate);
    out->dspLive = s.dspLive;
    out->dspPipeSampleRate = s.dspPipeSampleRate;
    out->abLive = s.abLive;
    out->holdLive = s.holdLive;
    out->hold = s.hold;
    out->deltaKind = s.deltaKind;
    std::memcpy(out->deltaTitle, s.deltaTitle, sizeof(out->deltaTitle));
    out->combKind = s.combKind;
    out->lastStage = s.lastStage;
    out->tapLive = lanes[quantapSpectrumLaneTap].db.empty() ? 0 : 1;
    out->dspTraceLive =
        (s.dspLive != 0 || !lanes[quantapSpectrumLaneDSP].db.empty()) ? 1 : 0;
    out->bypassHoldLive = lanes[quantapSpectrumLaneBypassHold].db.empty() ? 0 : 1;
    out->toneLive = lanes[quantapSpectrumLaneTone].db.empty() ? 0 : 1;
    out->soloLive = lanes[quantapSpectrumLaneSoloDelta].db.empty() ? 0 : 1;
    out->shapedLive =
        (!lanes[quantapSpectrumLaneShaped].db.empty() ||
         !lanes[quantapSpectrumLaneShapedPipe].db.empty())
            ? 1
            : 0;
    out->meters = s.meters;
    out->sourceOutBits = s.sourceOutBits;
    out->recordingFloorDb = s.recordingFloorDb;
}

QuantapSpectrumMeters quantap_spectrum_meters_silent(void) {
    QuantapSpectrumMeters m{};
    m.rmsDb = -INFINITY;
    m.truePeakDb = -INFINITY;
    m.lufsIntegrated = -INFINITY;
    m.crestDb = 0;
    m.clipCount = 0;
    m.truePeakClipCount = 0;
    return m;
}

QuantapSpectrumFrameScalars quantap_spectrum_frame_scalars_silent(void) {
    QuantapSpectrumFrameScalars s{};
    s.hold = 0;
    s.dspLive = 0;
    s.dspPipeSampleRate = 0;
    s.abLive = 0;
    s.holdLive = 0;
    s.deltaKind = 0;
    s.deltaTitle[0] = '\0';
    s.combKind = 0;
    s.lastStage = 0;
    s.hopSeq = 0;
    s.sourceOutBits = 0;
    s.recordingFloorDb = -INFINITY;
    s.meters = quantap_spectrum_meters_silent();
    return s;
}

QuantapSpectrumChrome quantap_spectrum_chrome_silent(void) {
    QuantapSpectrumChrome c{};
    c.hopSeq = 0;
    c.meters = quantap_spectrum_meters_silent();
    c.recordingFloorDb = -INFINITY;
    return c;
}

QuantapSpectrumStore* quantap_spectrum_store_create(void) {
    auto store = std::make_unique<QuantapSpectrumStore>();
    store->slots[0].scalars = quantap_spectrum_frame_scalars_silent();
    store->chrome = quantap_spectrum_chrome_silent();
    store->cachedHopSeq.store(store->slots[0].scalars.hopSeq, std::memory_order_relaxed);
    store->cachedChrome.store(store->chrome);
    return store.release();
}

void quantap_spectrum_store_destroy(QuantapSpectrumStore* store) {
    auto owned = std::unique_ptr<QuantapSpectrumStore>(store);
}

void quantap_spectrum_store_reset(QuantapSpectrumStore* store) {
    if (store == nullptr) {
        return;
    }
    QuantapSpectrumLaneIn empty[kLaneCount]{};
    QuantapSpectrumFrameScalars silent = quantap_spectrum_frame_scalars_silent();
    quantap_spectrum_store_publish(store, empty, &silent);
}

void quantap_spectrum_store_publish(
    QuantapSpectrumStore* store,
    const QuantapSpectrumLaneIn* lanes,
    const QuantapSpectrumFrameScalars* scalars) {
    quantapSharedBuffer::publishStamped(
        store, lanes, scalars, 0.0, quantapSharedBuffer::hostSeconds());
}

void quantap_spectrum_store_copy_frame(
    QuantapSpectrumStore* store,
    QuantapSpectrumLaneOut* lanes,
    QuantapSpectrumFrameScalars* scalars) {
    if (store == nullptr || lanes == nullptr || scalars == nullptr) {
        return;
    }
    {
        quantap::support::UnfairLockGuard guard(store->lock);
        const quantapSharedBuffer::FrameSlot& slot = store->slots[store->newest];
        for (int i = 0; i < kLaneCount; ++i) {
            fillLaneOut(slot.lanes[i], &lanes[i]);
        }
        *scalars = slot.scalars;
    }
}

void quantap_spectrum_store_snapshot_chrome(
    QuantapSpectrumStore* store,
    QuantapSpectrumChrome* out) {
    if (store == nullptr || out == nullptr) {
        return;
    }
    if (store->lock.tryLock()) {
        *out = store->chrome;
        store->lock.unlock();
    } else if (!store->cachedChrome.load(*out)) {
        *out = quantap_spectrum_chrome_silent();
    }
}

uint64_t quantap_spectrum_store_hop_seq(QuantapSpectrumStore* store) {
    if (store == nullptr) {
        return 0;
    }
    if (store->lock.tryLock()) {
        const uint64_t hop = store->slots[store->newest].scalars.hopSeq;
        store->lock.unlock();
        return hop;
    }
    return store->cachedHopSeq.load(std::memory_order_acquire);
}

extern "C" {

void quantap_spectrum_store_display_publish(
    QuantapSpectrumStore* store,
    const QuantapSpectrumLaneIn* lanes,
    const QuantapSpectrumPublishScalarsIn* scalarsIn) {
    if (store == nullptr || lanes == nullptr || scalarsIn == nullptr) {
        return;
    }
    QuantapSpectrumFrameScalars scalars{};
    std::memcpy(&scalars, scalarsIn, sizeof(scalars));
    quantap_spectrum_store_publish(store, lanes, &scalars);
}

} // extern "C"
