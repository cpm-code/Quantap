#pragma once

#include "SharedBufferTryLock.hpp"
#include "SpectrumPresentClock.hpp"
#include "SpectrumPumpPublishBridgeInternal.hpp"
#include "SpectrumSharedBufferBridge.h"
#include "UnfairLock.hpp"

#include <atomic>
#include <cstdint>

namespace quantapSharedBuffer {

/// Kept for presentation (kMaxLatencySeconds = 100 ms ≈ 12 frames at 120 Hz).
inline constexpr int kFrameSlots = 12;
/// Remembered presentation ticks so all panes for one refresh read the same time.
inline constexpr int kPresentMarks = 8;

struct FrameSlot {
    SpectrumLaneBuf lanes[quantapSpectrumLaneCount];
    QuantapSpectrumFrameScalars scalars{};
    double stamp = 0;
};

struct PresentMark {
    uint64_t seq = 0;
    double present = 0;
};

/// Null `db`/`dbSecondary` reports count only; short cap truncates.
void fillLaneOut(const SpectrumLaneBuf& src, QuantapSpectrumLaneOut* out);

void deriveChrome(
    const FrameSlot& slot,
    QuantapSpectrumChrome* out);

/// Publish under store lock; repeated `hopSeq` updates the newest frame in place.
void publishStamped(
    QuantapSpectrumStore* store,
    const QuantapSpectrumLaneIn* lanes,
    const QuantapSpectrumFrameScalars* scalars,
    double contentSeconds,
    double hostSeconds);

/// Host clock seconds (`mach_absolute_time`, the `CACurrentMediaTime` base).
double hostSeconds();

} // namespace quantapSharedBuffer

struct QuantapSpectrumStore {
    quantap::support::UnfairLock publishLock;
    quantapSharedBuffer::FrameSlot staging;
    quantap::support::UnfairLock lock;
    quantapSharedBuffer::FrameSlot slots[quantapSharedBuffer::kFrameSlots];
    int newest = 0;
    int count = 0;
    QuantapSpectrumChrome chrome{};
    std::atomic<uint64_t> cachedHopSeq{0};
    quantapSharedBuffer::AtomicSeqlockSlot<QuantapSpectrumChrome> cachedChrome;
    quantapSpectrumPresent::FrameClock clock;
    quantapSpectrumPresent::Sampler sampler;
    uint64_t generation = 0;
    uint64_t presentedGeneration = 0;
    uint64_t presentSeq = 0;
    double presented = 0;
    quantapSharedBuffer::PresentMark marks[quantapSharedBuffer::kPresentMarks];
    int nextMark = 0;
};
