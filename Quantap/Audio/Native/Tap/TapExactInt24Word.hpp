#pragma once

#include "TapGridConvertInternal.hpp"
#include "QuantapPCMWord.hpp"

inline int32_t loadInt24Word(const uint8_t* p, int containerBytes, bool alignedHigh) {
    return quantap::pcm::loadNative24(p, containerBytes, alignedHigh ? 1 : 0);
}

/// Peak of one int24 sample on a full scale of 1 (INT24_MIN → 1).
inline float peakOfInt24(int32_t v) {
    if (v == quantap::pcm::kInt24Min) return 1.0f;
    return (float)(v < 0 ? -v : v) * (quantap::pcm::kInt24UnitF);
}

inline void storeInt24Pipe(int32_t i24, int outBPS, uint8_t* dest) {
    if (outBPS == 3) {
        writeWord(i24 & 0x00FFFFFF, 3, dest);
    } else {
        writeWord((int32_t)((uint32_t)i24 << 8), 4, dest);
    }
}
