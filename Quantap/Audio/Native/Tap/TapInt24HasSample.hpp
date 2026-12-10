#pragma once

// Silence scan for the two integer layouts bufferHasSample still walked one
// word at a time. Packed int24 is nonzero iff any of its three bytes is.
// Low-aligned 24-in-32 is nonzero iff loadPCMWord's ((w << 8) >> 8) << 8 is.

#include <arm_neon.h>
#include <cstdint>

namespace tap_int24_sample {

inline int packedHasSample(const uint8_t* samples, int count) {
    if (samples == nullptr || count <= 0) return 0;
    const int bytes = count * 3;
    int i = 0;
    for (; i + 16 <= bytes; i += 16) {
        if (vmaxvq_u8(vld1q_u8(samples + i)) != 0) return 1;
    }
    for (; i < bytes; ++i) {
        if (samples[i] != 0) return 1;
    }
    return 0;
}

inline int low24In32HasSample(const int32_t* words, int count) {
    if (words == nullptr || count <= 0) return 0;
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const int32x4_t shifted = vshlq_n_s32(vld1q_s32(words + i), 8);
        if (vmaxvq_u32(vreinterpretq_u32_s32(shifted)) != 0) return 1;
    }
    for (; i < count; ++i) {
        const int32_t w = words[i];
        if ((((w << 8) >> 8) << 8) != 0) return 1;
    }
    return 0;
}

} // namespace tap_int24_sample
