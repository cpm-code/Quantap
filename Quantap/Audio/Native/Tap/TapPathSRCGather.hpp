#pragma once

#include <arm_neon.h>
#include <cstdint>
#include <cstring>

#include "QuantapPCMGather.hpp"

// Non-music resampler input. Same floats as the one-sample gather.
// Planar stride 1, already-interleaved stereo, and a mono duplicate
// move four frames at a time. Any other stride uses the shared 4-wide gather.
namespace tap_src_gather {

inline bool byteSpansOverlap(const void* a, size_t aBytes, const void* b, size_t bBytes) {
    if (a == nullptr || b == nullptr || aBytes == 0 || bBytes == 0) return false;
    const uintptr_t aa = reinterpret_cast<uintptr_t>(a);
    const uintptr_t bb = reinterpret_cast<uintptr_t>(b);
    const uintptr_t aEnd = aa + aBytes;
    const uintptr_t bEnd = bb + bBytes;
    if (aEnd < aa || bEnd < bb) return true;
    return aa < bEnd && bb < aEnd;
}

inline void gatherPlanar(const float* left, const float* right, int frames, float* dest) {
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        float32x4x2_t pair;
        pair.val[0] = vld1q_f32(left + i);
        pair.val[1] = vld1q_f32(right + i);
        vst2q_f32(dest + i * 2, pair);
    }
    for (; i < frames; ++i) {
        dest[i * 2] = left[i];
        dest[i * 2 + 1] = right[i];
    }
}

inline void gatherMono(const float* left, int frames, float* dest) {
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4_t v = vld1q_f32(left + i);
        float32x4x2_t pair;
        pair.val[0] = v;
        pair.val[1] = v;
        vst2q_f32(dest + i * 2, pair);
    }
    for (; i < frames; ++i) {
        const float s = left[i];
        dest[i * 2] = s;
        dest[i * 2 + 1] = s;
    }
}

inline void gatherInterleaved(const float* left, int frames, float* dest) {
    const size_t bytes = static_cast<size_t>(frames) * 2 * sizeof(float);
    if (!byteSpansOverlap(left, bytes, dest, bytes)) {
        std::memcpy(dest, left, bytes);
        return;
    }
    for (int i = 0; i < frames; ++i) {
        dest[i * 2] = left[i * 2];
        dest[i * 2 + 1] = left[i * 2 + 1];
    }
}

inline void gather(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    float* dest) {
    if (left == nullptr || dest == nullptr || frames <= 0) return;
    if (right == nullptr) {
        right = left;
        rightStride = leftStride;
    }
    if (leftStride == 1 && rightStride == 1 && right == left) {
        gatherMono(left, frames, dest);
        return;
    }
    if (leftStride == 1 && rightStride == 1) {
        gatherPlanar(left, right, frames, dest);
        return;
    }
    if (leftStride == 2 && rightStride == 2 && right == left + 1) {
        gatherInterleaved(left, frames, dest);
        return;
    }
    quantap::pcm::gatherStridedStereo(left, leftStride, right, rightStride, frames, dest);
}

} // namespace tap_src_gather
