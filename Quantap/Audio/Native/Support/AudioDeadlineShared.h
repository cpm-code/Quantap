#pragma once

#include <stdint.h>
#include <stddef.h>

#include "AudioDeadlinePolicy.h"

#ifdef __cplusplus
#include <cstdint>
#include <cstring>
#include <cmath>

/// Integer Hz aliases of `quantapPCMIntRate*`. Doubles below are these values
/// converted at compile time.
inline constexpr int kPCMIntRate44100 = quantapPCMIntRate44100;
inline constexpr int kPCMIntRate48000 = quantapPCMIntRate48000;
inline constexpr int kPCMIntRate88200 = quantapPCMIntRate88200;
inline constexpr int kPCMIntRate96000 = quantapPCMIntRate96000;
inline constexpr int kPCMIntRate176400 = quantapPCMIntRate176400;
inline constexpr int kPCMIntRate192000 = quantapPCMIntRate192000;
inline constexpr int kPCMIntRate352800 = quantapPCMIntRate352800;
inline constexpr int kPCMIntRate384000 = quantapPCMIntRate384000;
inline constexpr int kPCMIntRate705600 = quantapPCMIntRate705600;
inline constexpr int kPCMIntRate768000 = quantapPCMIntRate768000;
inline constexpr int kPCMIntMinRate = quantapPCMIntMinRate;
inline constexpr int kPCMIntMaxRate = quantapPCMIntMaxRate;

/// Standard PCM clocks, 44.1 kHz through 768 kHz, 44.1 and 48 families.
inline constexpr double kPCMRate44100 = kPCMIntRate44100;
inline constexpr double kPCMRate48000 = kPCMIntRate48000;
inline constexpr double kPCMRate88200 = kPCMIntRate88200;
inline constexpr double kPCMRate96000 = kPCMIntRate96000;
inline constexpr double kPCMRate176400 = kPCMIntRate176400;
inline constexpr double kPCMRate192000 = kPCMIntRate192000;
inline constexpr double kPCMRate352800 = kPCMIntRate352800;
inline constexpr double kPCMRate384000 = kPCMIntRate384000;
inline constexpr double kPCMRate705600 = kPCMIntRate705600;
inline constexpr double kPCMRate768000 = kPCMIntRate768000;

/// One PCM floor. Pack, preroll, labels, hunt, and SRC all read this.
/// 44.1 kHz inclusive. Below this is not a Music / Source / DAC clock.
inline constexpr double kPCMMinRate = kPCMRate44100;
inline constexpr double kPCMMaxRate = kPCMRate768000;

inline constexpr double kPCMRates[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000,
    kPCMRate176400, kPCMRate192000, kPCMRate352800, kPCMRate384000,
    kPCMRate705600, kPCMRate768000};
inline constexpr int kPCMRateCount = 10;
/// Hunt / persisted rate codes cover the first six (through 192 kHz).
inline constexpr int kPCMHuntRateCount = 6;
/// Shared 2% cadence tolerance: absorbs clock jitter while rejecting adjacent grid rates.
inline constexpr double kPCMCadenceTolerance = 0.02;
inline constexpr uint64_t kCadenceMilliMask = (1ull << 40) - 1;
inline constexpr uint64_t kCadenceLostBit = 1ull << 40;

inline void decodeCadenceWord(uint64_t word, double* hz, int* lost) noexcept {
    if (hz != nullptr) *hz = static_cast<double>(word & kCadenceMilliMask) / 1000.0;
    if (lost != nullptr) *lost = (word & kCadenceLostBit) != 0 ? 1 : 0;
}

inline bool pcmRateLive(double rate) noexcept {
    return std::isfinite(rate) && rate >= kPCMMinRate;
}

inline bool pcmMeasuredCadenceLive(double rate) noexcept {
    return std::isfinite(rate) && rate >= kPCMMinRate * (1.0 - kPCMCadenceTolerance);
}

inline bool pcmRatesMatch(double have, double want) noexcept {
    // Two non-finite rates match (`fabs(NaN - NaN)` is NaN and would otherwise mismatch).
    if (!std::isfinite(have) || !std::isfinite(want)) {
        return !std::isfinite(have) && !std::isfinite(want);
    }
    return std::fabs(have - want) < 1.0;
}

inline constexpr int kMaxSliceFrames = 4096;
inline constexpr int kMaxScratchFrames = 8192;
inline constexpr int kMaxBytesPerFrame = 32;
inline constexpr int kScratchBytes = kMaxScratchFrames * kMaxBytesPerFrame;

inline int32_t signExtend24(int32_t v) {
    return (v << 8) >> 8;
}

/// Apple Silicon hardware page size is 16 KB.
inline constexpr size_t kQuantapPageBytes = 16384;

inline void prefaultBytes(void* p, size_t n) {
    if (p == nullptr || n == 0) return;
    volatile auto* page = static_cast<volatile uint8_t*>(p);
    for (size_t i = 0; i < n; i += kQuantapPageBytes) page[i] = 0;
    page[n - 1] = 0;
}
#endif
