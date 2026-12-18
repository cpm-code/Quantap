#pragma once

#include <arm_neon.h>
#include <cstddef>
#include <cstdint>

namespace quantap::pcm {

inline bool floatSpansOverlap(const void* a, size_t aBytes, const void* b, size_t bBytes) {
    if (a == nullptr || b == nullptr || aBytes == 0 || bBytes == 0) {
        return false;
    }
    const uintptr_t aa = reinterpret_cast<uintptr_t>(a);
    const uintptr_t bb = reinterpret_cast<uintptr_t>(b);
    const uintptr_t aEnd = aa + aBytes;
    const uintptr_t bEnd = bb + bBytes;
    if (aEnd < aa || bEnd < bb) {
        return true;
    }
    return aa < bEnd && bb < aEnd;
}

inline void stridedFloatSpan(
    const float* samples, int stride, int frames, const void** start, size_t* bytes) {
    if (start == nullptr || bytes == nullptr) {
        return;
    }
    if (samples == nullptr || frames <= 0) {
        *start = samples;
        *bytes = 0;
        return;
    }
    if (stride == 0) {
        *start = samples;
        *bytes = sizeof(float);
        return;
    }
    const float* last = samples + (frames - 1) * stride;
    if (last >= samples) {
        *start = samples;
        *bytes = static_cast<size_t>(last - samples + 1) * sizeof(float);
    } else {
        *start = last;
        *bytes = static_cast<size_t>(samples - last + 1) * sizeof(float);
    }
}

inline float32x4_t loadStrided4(const float* src, int stride) {
    float32x4_t v = vdupq_n_f32(0.0f);
    v = vld1q_lane_f32(src, v, 0);
    v = vld1q_lane_f32(src + stride, v, 1);
    v = vld1q_lane_f32(src + 2 * stride, v, 2);
    v = vld1q_lane_f32(src + 3 * stride, v, 3);
    return v;
}

/// Interleaves non-overlapping planar L/R float buffers into stereo `dest` without null/overlap checks.
inline void interleavePlanarStereo(
    const float* left,
    const float* right,
    int frames,
    float* dest) {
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

/// Interleaved L/R dest from two strided float sources. Same floats as a
/// one-frame loop. Falls back to one frame at a time when dest overlaps a source.
inline void gatherStridedStereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    float* dest) {
    if (left == nullptr || right == nullptr || dest == nullptr || frames <= 0) {
        return;
    }
    const void* leftStart = nullptr;
    const void* rightStart = nullptr;
    size_t leftBytes = 0;
    size_t rightBytes = 0;
    stridedFloatSpan(left, leftStride, frames, &leftStart, &leftBytes);
    stridedFloatSpan(right, rightStride, frames, &rightStart, &rightBytes);
    const size_t destBytes = static_cast<size_t>(frames) * 2 * sizeof(float);
    const bool overlap = floatSpansOverlap(leftStart, leftBytes, dest, destBytes) ||
                         floatSpansOverlap(rightStart, rightBytes, dest, destBytes);
    int i = 0;
    if (!overlap) {
        if (leftStride == 2 && rightStride == 2 && right == left + 1) {
            std::memcpy(dest, left, destBytes);
            return;
        }
        if (leftStride == 1 && rightStride == 1) {
            interleavePlanarStereo(left, right, frames, dest);
            return;
        } else {
            for (; i + 4 <= frames; i += 4) {
                float32x4x2_t pair;
                pair.val[0] = loadStrided4(left + i * leftStride, leftStride);
                pair.val[1] = loadStrided4(right + i * rightStride, rightStride);
                vst2q_f32(dest + i * 2, pair);
            }
        }
    }
    for (; i < frames; ++i) {
        dest[i * 2] = left[i * leftStride];
        dest[i * 2 + 1] = right[i * rightStride];
    }
}

} // namespace quantap::pcm
