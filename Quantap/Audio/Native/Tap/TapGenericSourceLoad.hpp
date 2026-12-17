#pragma once

#include "AudioDeadlineShared.h"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoInt24.hpp"
#include "TapGrid.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>

namespace tap_generic_source {

enum class Kind { kF32,
                  kF64,
                  kI16,
                  kI24,
                  kI32,
                  kI32As24,
                  kI32As16 };
enum class Layout { kMono,
                    kStereo,
                    kDuplicate,
                    kLeftOfPair };

inline bool kindOf(const QuantapTapSourceFormat& format, Kind* kind) {
    if (format.isFloat != 0) {
        if (format.containerBytes == 4) {
            *kind = Kind::kF32;
            return true;
        }
        if (format.containerBytes == 8) {
            *kind = Kind::kF64;
            return true;
        }
        return false;
    }
    if (format.containerBytes == 2) {
        *kind = Kind::kI16;
        return true;
    }
    if (format.containerBytes == 3) {
        *kind = Kind::kI24;
        return true;
    }
    if (format.containerBytes == 4) {
        if (format.bitsPerChannel <= 16) {
            *kind = Kind::kI32As16;
            return true;
        }
        *kind = format.bitsPerChannel == 24 ? Kind::kI32As24 : Kind::kI32;
        return true;
    }
    return false;
}

inline int containerOf(Kind kind) {
    if (kind == Kind::kF64) return 8;
    if (kind == Kind::kI16) return 2;
    if (kind == Kind::kI24) return 3;
    return 4;
}

inline double denomOf(Kind kind) {
    if (kind == Kind::kI16 || kind == Kind::kI32As16) return quantap::pcm::kInt16FullScale;
    if (kind == Kind::kI24 || kind == Kind::kI32As24) return quantap::pcm::kInt24FullScale;
    return quantap::pcm::kInt32FullScale;
}

inline int32x4_t extend16(int32x4_t w, bool alignedHigh) {
    if (alignedHigh) return vshrq_n_s32(w, 16);
    return vshrq_n_s32(vshlq_n_s32(w, 16), 16);
}

inline int32x4_t extend24(int32x4_t w, bool alignedHigh) {
    if (alignedHigh) return vshrq_n_s32(w, 8);
    return vshrq_n_s32(vshlq_n_s32(w, 8), 8);
}

inline const uint8_t* sampleByte(
    bool planar,
    const uint8_t* left,
    const uint8_t* right,
    const uint8_t* interleaved,
    int srcChannels,
    int container,
    int frame,
    int channel) {
    if (planar) {
        const uint8_t* plane = channel == 0 ? left : (right != nullptr ? right : left);
        if (plane == nullptr) return nullptr;
        return plane + (ptrdiff_t)frame * container;
    }
    if (interleaved == nullptr) return nullptr;
    const int src = std::max(srcChannels, 1);
    const int index = frame * src + std::min(channel, src - 1);
    return interleaved + (ptrdiff_t)index * container;
}

inline double readAt(Kind kind, bool alignedHigh, const uint8_t* p) {
    if (p == nullptr) return 0;
    if (kind == Kind::kF32) {
        float v = 0;
        std::memcpy(&v, p, sizeof(float));
        return (double)v;
    }
    if (kind == Kind::kF64) {
        double v = 0;
        std::memcpy(&v, p, sizeof(double));
        return v;
    }
    if (kind == Kind::kI16) {
        return (double)quantap::pcm::loadNative(p, 2) / quantap::pcm::kInt16FullScale;
    }
    if (kind == Kind::kI24) {
        return (double)quantap::pcm::loadNative(p, 3) / quantap::pcm::kInt24FullScale;
    }
    if (kind == Kind::kI32As16) {
        return (double)quantap::pcm::loadNativeGrid(p, 4, 16, alignedHigh ? 1 : 0) / quantap::pcm::kInt16FullScale;
    }
    if (kind == Kind::kI32As24) {
        return (double)quantap::pcm::loadNative24(p, 4, alignedHigh ? 1 : 0) / quantap::pcm::kInt24FullScale;
    }
    return (double)quantap::pcm::loadNative(p, 4) / quantap::pcm::kInt32FullScale;
}

inline float64x2_t divPair(int32x2_t w, double denom) {
    return vdivq_f64(vcvtq_f64_s64(vmovl_s32(w)), vdupq_n_f64(denom));
}

inline void storeI32(double* dest, int frame, Layout layout, int32x4_t left, int32x4_t right, double denom) {
    if (layout == Layout::kMono || layout == Layout::kLeftOfPair) {
        vst1q_f64(dest + frame, divPair(vget_low_s32(left), denom));
        vst1q_f64(dest + frame + 2, divPair(vget_high_s32(left), denom));
        return;
    }
    float64x2_t l0 = divPair(vget_low_s32(left), denom);
    float64x2_t l1 = divPair(vget_high_s32(left), denom);
    float64x2_t r0 = layout == Layout::kDuplicate ? l0 : divPair(vget_low_s32(right), denom);
    float64x2_t r1 = layout == Layout::kDuplicate ? l1 : divPair(vget_high_s32(right), denom);
    float64x2x2_t a, b;
    a.val[0] = l0;
    a.val[1] = r0;
    b.val[0] = l1;
    b.val[1] = r1;
    vst2q_f64(dest + frame * 2, a);
    vst2q_f64(dest + (frame + 2) * 2, b);
}

inline void storeF32(double* dest, int frame, Layout layout, float32x4_t left, float32x4_t right) {
    const float64x2_t l0 = vcvt_f64_f32(vget_low_f32(left));
    const float64x2_t l1 = vcvt_f64_f32(vget_high_f32(left));
    if (layout == Layout::kMono || layout == Layout::kLeftOfPair) {
        vst1q_f64(dest + frame, l0);
        vst1q_f64(dest + frame + 2, l1);
        return;
    }
    const float64x2_t r0 = layout == Layout::kDuplicate ? l0 : vcvt_f64_f32(vget_low_f32(right));
    const float64x2_t r1 = layout == Layout::kDuplicate ? l1 : vcvt_f64_f32(vget_high_f32(right));
    float64x2x2_t a, b;
    a.val[0] = l0;
    a.val[1] = r0;
    b.val[0] = l1;
    b.val[1] = r1;
    vst2q_f64(dest + frame * 2, a);
    vst2q_f64(dest + (frame + 2) * 2, b);
}

inline void storeF64(double* dest, int frame, Layout layout, float64x2_t left, float64x2_t right) {
    if (layout == Layout::kMono || layout == Layout::kLeftOfPair) {
        vst1q_f64(dest + frame, left);
        return;
    }
    float64x2x2_t z;
    z.val[0] = left;
    z.val[1] = layout == Layout::kDuplicate ? left : right;
    vst2q_f64(dest + frame * 2, z);
}

inline int32x4_t prep32(int32x4_t w, Kind kind, bool alignedHigh) {
    if (kind == Kind::kI32As16) return extend16(w, alignedHigh);
    if (kind == Kind::kI32As24) return extend24(w, alignedHigh);
    return w;
}

inline bool loadGroup(
    Kind kind,
    Layout layout,
    bool packedPairs,
    bool alignedHigh,
    const uint8_t* left,
    const uint8_t* right,
    int frame,
    double* dest) {
    const bool twoPlanes = layout == Layout::kStereo && !packedPairs;
    if (kind == Kind::kF32) {
        const auto* l = reinterpret_cast<const float*>(left);
        const auto* r = reinterpret_cast<const float*>(right);
        float32x4_t lv;
        float32x4_t rv = vdupq_n_f32(0);
        if (packedPairs) {
            const float32x4x2_t z = vld2q_f32(l + frame * 2);
            lv = z.val[0];
            rv = z.val[1];
        } else {
            lv = vld1q_f32(l + frame);
            if (twoPlanes) rv = vld1q_f32(r + frame);
        }
        storeF32(dest, frame, layout, lv, rv);
        return true;
    }
    if (kind == Kind::kF64) {
        const auto* l = reinterpret_cast<const double*>(left);
        const auto* r = reinterpret_cast<const double*>(right);
        float64x2_t lv;
        float64x2_t rv = vdupq_n_f64(0);
        if (packedPairs) {
            const float64x2x2_t z = vld2q_f64(l + frame * 2);
            lv = z.val[0];
            rv = z.val[1];
        } else {
            lv = vld1q_f64(l + frame);
            if (twoPlanes) rv = vld1q_f64(r + frame);
        }
        storeF64(dest, frame, layout, lv, rv);
        return true;
    }
    int32x4_t lv;
    int32x4_t rv = vdupq_n_s32(0);
    if (kind == Kind::kI16) {
        const auto* l = reinterpret_cast<const int16_t*>(left);
        const auto* r = reinterpret_cast<const int16_t*>(right);
        if (packedPairs) {
            const int16x4x2_t z = vld2_s16(l + frame * 2);
            lv = vmovl_s16(z.val[0]);
            rv = vmovl_s16(z.val[1]);
        } else {
            lv = vmovl_s16(vld1_s16(l + frame));
            if (twoPlanes) rv = vmovl_s16(vld1_s16(r + frame));
        }
    } else if (kind == Kind::kI24) {
        if (packedPairs) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(left + frame * 6);
            lv = z.left;
            rv = z.right;
        } else {
            lv = loadPlanarInt24x4(left + frame * 3);
            if (twoPlanes) rv = loadPlanarInt24x4(right + frame * 3);
        }
    } else {
        const auto* l = reinterpret_cast<const int32_t*>(left);
        const auto* r = reinterpret_cast<const int32_t*>(right);
        if (packedPairs) {
            const int32x4x2_t z = vld2q_s32(l + frame * 2);
            lv = prep32(z.val[0], kind, alignedHigh);
            rv = prep32(z.val[1], kind, alignedHigh);
        } else {
            lv = prep32(vld1q_s32(l + frame), kind, alignedHigh);
            if (twoPlanes) rv = prep32(vld1q_s32(r + frame), kind, alignedHigh);
        }
    }
    storeI32(dest, frame, layout, lv, rv, denomOf(kind));
    return true;
}

/// Dense mono/stereo source → full-scale doubles. Same values as `tapSourceRead`.
/// Returns false for a layout this widen does not own; the caller keeps the scalar walk.
inline bool loadDoubles(
    const QuantapTapSourceFormat& format,
    const void* leftPtr,
    const void* rightPtr,
    const void* interleavedPtr,
    int frames,
    int outChannels,
    double* dest) {
    if (dest == nullptr || frames <= 0 || (outChannels != 1 && outChannels != 2)) return false;
    Kind kind;
    if (!kindOf(format, &kind)) return false;
    const bool planar = format.isNonInterleaved != 0;
    const int srcCh = std::max(format.channels, 1);
    const uint8_t* left = nullptr;
    const uint8_t* right = nullptr;
    Layout layout = Layout::kMono;
    if (planar) {
        if (leftPtr == nullptr) return false;
        left = static_cast<const uint8_t*>(leftPtr);
        if (outChannels == 2 && rightPtr != nullptr) {
            right = static_cast<const uint8_t*>(rightPtr);
            layout = Layout::kStereo;
        } else if (outChannels == 2) {
            right = left;
            layout = Layout::kDuplicate;
        }
    } else {
        if (interleavedPtr == nullptr || srcCh > 2) return false;
        left = static_cast<const uint8_t*>(interleavedPtr);
        right = left;
        if (outChannels == 2 && srcCh == 1)
            layout = Layout::kDuplicate;
        else if (outChannels == 2)
            layout = Layout::kStereo;
        else if (srcCh == 2)
            layout = Layout::kLeftOfPair;
    }
    const bool alignedHigh = format.alignedHigh != 0;
    const bool packedPairs = !planar && (layout == Layout::kStereo || layout == Layout::kLeftOfPair);
    const int step = kind == Kind::kF64 ? 2 : 4;
    int frame = 0;
    for (; frame + step <= frames; frame += step) {
        loadGroup(kind, layout, packedPairs, alignedHigh, left, right, frame, dest);
    }
    const int container = containerOf(kind);
    const uint8_t* inter = planar ? nullptr : left;
    for (; frame < frames; frame++) {
        for (int ch = 0; ch < outChannels; ch++) {
            const uint8_t* p = sampleByte(planar, left, right, inter, srcCh, container, frame, ch);
            dest[frame * outChannels + ch] = readAt(kind, alignedHigh, p);
        }
    }
    return true;
}

} // namespace tap_generic_source
