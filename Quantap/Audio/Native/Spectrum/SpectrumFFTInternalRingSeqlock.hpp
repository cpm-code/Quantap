#pragma once

#include "AudioDeadlineShared.h"
#include "QuantapAtomic.h"
#include "SpectrumFFT.h"

namespace quantapSpectrumRingDetail {

inline bool spectrumSeqlockIsStable(uint32_t s) { return (s & 1u) == 0u; }
inline bool spectrumSeqlockAccept(uint32_t before, uint32_t after) {
    return before == after && spectrumSeqlockIsStable(before);
}

inline void spectrumAtomicWriteSamples(uint32_t* dst, const float* src, size_t floatCount) {
    for (size_t i = 0; i < floatCount; ++i) {
        uint32_t bits = 0;
        std::memcpy(&bits, src + i, sizeof(uint32_t));
        __atomic_store_n(dst + i, bits, __ATOMIC_RELAXED);
    }
}

inline void spectrumAtomicReadSamples(float* dst, const uint32_t* src, size_t floatCount) {
    for (size_t i = 0; i < floatCount; ++i) {
        const uint32_t bits = __atomic_load_n(src + i, __ATOMIC_RELAXED);
        std::memcpy(dst + i, &bits, sizeof(float));
    }
}

inline bool spectrumRingClearPending(const QuantapSpectrumRing* ring) {
    return quantap_atomic_load32(&ring->clearEpoch) != quantap_atomic_load32(&ring->seenClearEpoch);
}

inline void spectrumRingFlushPendingClear(QuantapSpectrumRing* ring) {
    const uint32_t req = quantap_atomic_load32(&ring->clearEpoch);
    if (req == quantap_atomic_load32(&ring->seenClearEpoch)) return;
    quantap_atomic_store32(&ring->writeIndex, 0);
    quantap_atomic_store32(&ring->filled, 0);
    quantap_atomic_store64(&ring->framesWritten, 0);
    quantap_atomic_store64(&ring->sourceCursor, 0);
    quantap_atomic_store32(&ring->stampIndex, 0);
    quantap_atomic_store32(&ring->stampCount, 0);
    quantap_atomic_store32(&ring->seenClearEpoch, req);
}

/// Single-writer seqlock (feeder RT publish); readers spin on `seq` only, with no `os_unfair_lock` on this path.
template <typename Body>
inline void spectrumRingMutate(QuantapSpectrumRing* ring, Body&& body) {
    const uint32_t s = quantap_atomic_load32(&ring->seq);
    const uint32_t odd = (s & 1u) == 0u ? (s + 1u) : s;
    quantap_atomic_store32(&ring->seq, odd);
    quantap_seqlock_write_fence();
    spectrumRingFlushPendingClear(ring);
    body();
    quantap_atomic_store32(&ring->seq, odd + 1u);
}

inline void spectrumRingAppendSamples(
    QuantapSpectrumRing* ring, const float* src, int frames, double sampleRate) {
    if (frames <= 0 || src == nullptr) return;
    int index = static_cast<int>(quantap_atomic_load32(&ring->writeIndex));
    int fill = static_cast<int>(quantap_atomic_load32(&ring->filled));
    if (std::isfinite(sampleRate) && sampleRate >= kPCMMinRate) {
        const uint64_t prevBits = quantap_atomic_load64(&ring->rateBits);
        double prevRate = 0.0;
        std::memcpy(&prevRate, &prevBits, sizeof(uint64_t));
        if (std::isfinite(prevRate) && prevRate >= kPCMMinRate &&
            std::fabs(prevRate - sampleRate) / sampleRate > 0.002) {
            index = 0;
            fill = 0;
            quantap_atomic_store32(&ring->stampIndex, 0u);
            quantap_atomic_store32(&ring->stampCount, 0u);
        }
        uint64_t bits = 0;
        std::memcpy(&bits, &sampleRate, sizeof(uint64_t));
        quantap_atomic_store64(&ring->rateBits, bits);
    }
    uint64_t written = quantap_atomic_load64(&ring->framesWritten);
    const int cap = ring->capacity;
    int remaining = frames;
    const float* p = src;
    uint32_t* dstBase = ring->samples.data();
    while (remaining > 0) {
        const int room = cap - index;
        const int chunk = std::min(remaining, room);
        spectrumAtomicWriteSamples(
            dstBase + static_cast<size_t>(index) * 2,
            p,
            static_cast<size_t>(chunk) * 2);
        index = (index + chunk) % cap;
        fill = std::min(cap, fill + chunk);
        written += static_cast<uint64_t>(chunk);
        remaining -= chunk;
        p += static_cast<size_t>(chunk) * 2;
    }
    quantap_atomic_store32(&ring->writeIndex, static_cast<uint32_t>(index));
    quantap_atomic_store32(&ring->filled, static_cast<uint32_t>(fill));
    quantap_atomic_store64(&ring->framesWritten, written);
}

inline void spectrumRingCommitStamp(
    QuantapSpectrumRing* ring, int framesWritten, int hasSourceCursorEnd, uint64_t sourceCursorEnd) {
    const int wrote = std::max(framesWritten, 0);
    if (wrote <= 0) return;
    const uint64_t framesEnd = quantap_atomic_load64(&ring->framesWritten);
    const uint64_t prev = quantap_atomic_load64(&ring->sourceCursor);
    const uint64_t sourceEnd = hasSourceCursorEnd != 0
                                   ? sourceCursorEnd
                                   : (prev + static_cast<uint64_t>(wrote));
    quantap_atomic_store64(&ring->sourceCursor, sourceEnd);
    constexpr int cap = QuantapSpectrumRing::kStampCapacity;
    int idx = static_cast<int>(quantap_atomic_load32(&ring->stampIndex));
    quantap_atomic_store64(&ring->stampFrames[idx], framesEnd);
    quantap_atomic_store64(&ring->stampSource[idx], sourceEnd);
    idx = (idx + 1) % cap;
    quantap_atomic_store32(&ring->stampIndex, static_cast<uint32_t>(idx));
    const int count = static_cast<int>(quantap_atomic_load32(&ring->stampCount));
    if (count < cap) {
        quantap_atomic_store32(&ring->stampCount, static_cast<uint32_t>(count + 1));
    }
}

template <typename ConvertFn>
inline void spectrumRingAppendConverted(
    QuantapSpectrumRing* ring, int frames, double sampleRate, ConvertFn&& convert) {
    const int total = std::min(std::max(frames, 0), ring->capacity);
    if (total <= 0) return;
    const int skip = frames - total;
    int done = 0;
    float* scratch = ring->scratch.data();
    while (done < total) {
        const int n = std::min(ring->maxWriteFrames, total - done);
        convert(scratch, skip + done, n);
        spectrumRingAppendSamples(ring, scratch, n, sampleRate);
        done += n;
    }
}

inline uint64_t spectrumRingSourceCursorAt(const QuantapSpectrumRing* ring, uint64_t end) {
    if (ring == nullptr) return 0;
    constexpr int cap = QuantapSpectrumRing::kStampCapacity;
    for (int attempt = 0; attempt < QuantapSpectrumRing::kSeqlockAttempts; ++attempt) {
        const uint32_t before = quantap_atomic_load32(&ring->seq);
        if (!spectrumSeqlockIsStable(before)) continue;
        if (spectrumRingClearPending(ring)) {
            quantap_seqlock_read_fence();
            if (spectrumSeqlockAccept(before, quantap_atomic_load32(&ring->seq))) return 0;
            continue;
        }
        const uint64_t written = quantap_atomic_load64(&ring->framesWritten);
        const uint64_t headSource = quantap_atomic_load64(&ring->sourceCursor);
        const int count = static_cast<int>(quantap_atomic_load32(&ring->stampCount));
        const int idx = static_cast<int>(quantap_atomic_load32(&ring->stampIndex));
        uint64_t out = 0;
        if (written > 0) {
            const uint64_t cursor = end > written ? written : end;
            if (cursor == written) {
                out = headSource;
            } else if (count <= 0) {
                out = cursor;
            } else {
                uint64_t beforeFrames = 0, beforeSource = 0, afterFrames = 0, afterSource = 0;
                bool hasBefore = false, hasAfter = false;
                for (int i = 0; i < count; ++i) {
                    const int slot = (idx - 1 - i + cap * 4) % cap;
                    const uint64_t f = quantap_atomic_load64(&ring->stampFrames[slot]);
                    const uint64_t s = quantap_atomic_load64(&ring->stampSource[slot]);
                    if (f <= cursor) {
                        if (!hasBefore || f >= beforeFrames) {
                            beforeFrames = f;
                            beforeSource = s;
                            hasBefore = true;
                        }
                    } else if (!hasAfter || f < afterFrames) {
                        afterFrames = f;
                        afterSource = s;
                        hasAfter = true;
                    }
                }
                if (hasBefore && beforeFrames == cursor) {
                    out = beforeSource;
                } else {
                    uint64_t hiFrames = 0, hiSource = 0;
                    bool hasHi = false;
                    if (hasAfter) {
                        hiFrames = afterFrames;
                        hiSource = afterSource;
                        hasHi = true;
                    } else if (written > beforeFrames) {
                        hiFrames = written;
                        hiSource = headSource;
                        hasHi = hasBefore;
                    }
                    if (hasBefore && hasHi && hiFrames > beforeFrames) {
                        const uint64_t span = hiFrames - beforeFrames;
                        const uint64_t num = cursor - beforeFrames;
                        out = hiSource >= beforeSource
                                  ? beforeSource + (num / span) * (hiSource - beforeSource) +
                                        ((num % span) * (hiSource - beforeSource)) / span
                                  : beforeSource;
                    } else if (hasBefore) {
                        out = beforeSource;
                    } else if (headSource == written) {
                        out = cursor;
                    } else {
                        uint64_t oldestS = quantap_atomic_load64(&ring->stampSource[(idx - 1 + cap * 4) % cap]);
                        uint64_t oldestF = quantap_atomic_load64(&ring->stampFrames[(idx - 1 + cap * 4) % cap]);
                        for (int i = 0; i < count; ++i) {
                            const int slot = (idx - 1 - i + cap * 4) % cap;
                            const uint64_t f = quantap_atomic_load64(&ring->stampFrames[slot]);
                            if (f < oldestF) {
                                oldestF = f;
                                oldestS = quantap_atomic_load64(&ring->stampSource[slot]);
                            }
                        }
                        out = oldestS;
                    }
                }
            }
        }
        quantap_seqlock_read_fence();
        if (spectrumSeqlockAccept(before, quantap_atomic_load32(&ring->seq))) {
            return out;
        }
    }
    return 0;
}

inline void spectrumRingClearImpl(QuantapSpectrumRing* ring) {
    if (ring == nullptr) return;
    __atomic_add_fetch(&ring->clearEpoch, 1u, __ATOMIC_ACQ_REL);
}

inline void spectrumRingWriteInterleavedImpl(
    QuantapSpectrumRing* ring, const float* src, int frames, double sampleRate,
    int hasSourceCursorEnd, uint64_t sourceCursorEnd) {
    if (ring == nullptr || src == nullptr || frames <= 0 || quantap_atomic_load32(&ring->armedFlag) == 0) return;
    const int n = std::min(frames, ring->capacity);
    const float* start = src + static_cast<size_t>(frames - n) * 2;
    spectrumRingMutate(ring, [&]() {
        spectrumRingAppendSamples(ring, start, n, sampleRate);
        spectrumRingCommitStamp(ring, n, hasSourceCursorEnd, sourceCursorEnd);
    });
}

inline void spectrumRingWritePlanarDoubleImpl(
    QuantapSpectrumRing* ring, const double* left, const double* right, int frames,
    double sampleRate, int hasSourceCursorEnd, uint64_t sourceCursorEnd) {
    if (ring == nullptr || left == nullptr || right == nullptr || frames <= 0 || quantap_atomic_load32(&ring->armedFlag) == 0) return;
    spectrumRingMutate(ring, [&]() {
        spectrumRingAppendConverted(ring, frames, sampleRate, [&](float* dst, int offset, int n) {
            vDSP_vdpsp(left + offset, 1, dst, 2, static_cast<vDSP_Length>(n));
            vDSP_vdpsp(right + offset, 1, dst + 1, 2, static_cast<vDSP_Length>(n));
        });
        spectrumRingCommitStamp(ring, std::min(frames, ring->capacity), hasSourceCursorEnd, sourceCursorEnd);
    });
}

inline double spectrumRingPublishedSampleRateImpl(const QuantapSpectrumRing* ring) {
    if (ring == nullptr) return kPCMMinRate;
    const uint64_t bits = quantap_atomic_load64(&ring->rateBits);
    double rate = kPCMMinRate;
    std::memcpy(&rate, &bits, sizeof(double));
    return rate;
}

inline int spectrumRingCopyLatestImpl(
    const QuantapSpectrumRing* ring, float* dest, int maxFrames,
    double* outSampleRate, uint64_t* outSeq) {
    if (ring == nullptr || dest == nullptr) {
        if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
        if (outSeq) *outSeq = 0;
        return 0;
    }
    const int cap = ring->capacity;
    const uint32_t* src = ring->samples.data();
    for (int attempt = 0; attempt < QuantapSpectrumRing::kSeqlockAttempts; ++attempt) {
        const uint32_t before = quantap_atomic_load32(&ring->seq);
        if (!spectrumSeqlockIsStable(before)) continue;
        if (spectrumRingClearPending(ring)) {
            if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
            if (outSeq) *outSeq = 0;
            return 0;
        }
        const int writeIdx = static_cast<int>(quantap_atomic_load32(&ring->writeIndex));
        const int filled = static_cast<int>(quantap_atomic_load32(&ring->filled));
        const uint64_t written = quantap_atomic_load64(&ring->framesWritten);
        const uint64_t rBits = quantap_atomic_load64(&ring->rateBits);
        double rate = kPCMMinRate;
        std::memcpy(&rate, &rBits, sizeof(double));
        const int n = std::min(std::max(maxFrames, 0), filled);
        if (n > 0) {
            const int start = (writeIdx - n + cap) % cap;
            const int first = std::min(n, cap - start);
            spectrumAtomicReadSamples(dest, src + static_cast<size_t>(start) * 2, static_cast<size_t>(first) * 2);
            if (first < n) {
                spectrumAtomicReadSamples(dest + static_cast<size_t>(first) * 2, src, static_cast<size_t>(n - first) * 2);
            }
        }
        quantap_seqlock_read_fence();
        const uint32_t after = quantap_atomic_load32(&ring->seq);
        if (spectrumSeqlockAccept(before, after)) {
            if (outSampleRate) *outSampleRate = rate;
            if (outSeq) *outSeq = written;
            return n;
        }
    }
    if (outSampleRate) *outSampleRate = spectrumRingPublishedSampleRateImpl(ring);
    if (outSeq) *outSeq = 0;
    return 0;
}

} // namespace quantapSpectrumRingDetail
