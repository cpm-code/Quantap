#pragma once

/// LE 2/3/4-byte PCM codec: left-justified int32 full scale is 2^31.
/// `dither == nullptr` performs exact half-away-from-zero rounding (bit-exact when input fits grid).
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "QuantapAtomic.h"
#include "QuantapDither.hpp"

namespace quantap::pcm {

inline constexpr double kLJUnit = 0x1p-31;

inline constexpr double kInt16FullScale = 0x1p15;
inline constexpr double kInt24FullScale = 0x1p23;
inline constexpr double kInt32FullScale = 0x1p31;
inline constexpr float kInt16FullScaleF = 0x1p15f;
inline constexpr float kInt24FullScaleF = 0x1p23f;
inline constexpr float kInt32FullScaleF = 0x1p31f;
inline constexpr double kInt16Unit = 0x1p-15;
inline constexpr double kInt24Unit = 0x1p-23;
inline constexpr float kInt16UnitF = 0x1p-15f;
inline constexpr float kInt24UnitF = 0x1p-23f;
inline constexpr float kInt32UnitF = 0x1p-31f;
inline constexpr int32_t kInt16Min = -32768;
inline constexpr int32_t kInt16Max = 32767;
inline constexpr int32_t kInt24Min = -8388608;
inline constexpr int32_t kInt24Max = 8388607;
inline constexpr int32_t kInt32Min = INT32_MIN;
inline constexpr int32_t kInt32Max = INT32_MAX;
inline constexpr uint32_t kInt32FullScaleU = 0x80000000u;
inline constexpr double kInt16MinD = static_cast<double>(kInt16Min);
inline constexpr double kInt16MaxD = static_cast<double>(kInt16Max);
inline constexpr float kInt16MinF = static_cast<float>(kInt16Min);
inline constexpr float kInt16MaxF = static_cast<float>(kInt16Max);
inline constexpr double kInt24MinD = static_cast<double>(kInt24Min);
inline constexpr double kInt24MaxD = static_cast<double>(kInt24Max);
inline constexpr float kInt24MinF = static_cast<float>(kInt24Min);
inline constexpr float kInt24MaxF = static_cast<float>(kInt24Max);
inline constexpr double kInt16In24MaxD = static_cast<double>(kInt16Max << 8);
inline constexpr double kInt32MinD = static_cast<double>(kInt32Min);
inline constexpr double kInt32MaxD = static_cast<double>(kInt32Max);

inline constexpr int32_t clampToInt32(size_t v) QUANTAP_RT {
    constexpr size_t kMax = static_cast<size_t>(kInt32Max);
    return v > kMax ? kInt32Max : static_cast<int32_t>(v);
}

inline int32_t loadNative(const uint8_t* p, int bytes) QUANTAP_RT {
    if (bytes <= 2) return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8)));
    if (bytes == 3) {
        const uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
        return static_cast<int32_t>(u << 8) >> 8;
    }
    return static_cast<int32_t>((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

inline int32_t loadNative24(const uint8_t* p, int bytes, int alignedHigh) QUANTAP_RT {
    if (bytes == 3) return loadNative(p, 3);
    const int32_t v = loadNative(p, 4);
    return alignedHigh ? (v >> 8) : static_cast<int32_t>(v << 8) >> 8;
}

inline int32_t loadLJ(const uint8_t* p, int bytes) QUANTAP_RT {
    if (bytes <= 2) return static_cast<int32_t>(static_cast<uint32_t>(p[0] | (p[1] << 8)) << 16);
    if (bytes == 3) return static_cast<int32_t>(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24));
    return loadNative(p, 4);
}

template <int Bytes>
inline int32_t loadLJ(const uint8_t* p) QUANTAP_RT {
    static_assert(Bytes >= 2 && Bytes <= 4, "2, 3 or 4 byte words");
    return loadLJ(p, Bytes);
}

inline constexpr int lowAlignShift32(int bits, int alignedHigh) QUANTAP_RT {
    if (alignedHigh != 0 || bits >= 32) return 0;
    return bits <= 16 ? 16 : 8;
}

inline int32_t loadLJ(const uint8_t* p, int bytes, int bits, int alignedHigh) QUANTAP_RT {
    const int shift = bytes >= 4 ? lowAlignShift32(bits, alignedHigh) : 0;
    if (shift != 0) {
        const int32_t w = loadNative(p, 4);
        return static_cast<int32_t>(static_cast<uint32_t>(w) << shift);
    }
    const int b = bytes < 2 ? 2 : (bytes > 4 ? 4 : bytes);
    return loadLJ(p, b);
}

inline void storeBytes(uint8_t* p, int32_t word, int bytes) QUANTAP_RT {
    const uint32_t u = static_cast<uint32_t>(word);
    p[0] = static_cast<uint8_t>(u);
    if (bytes > 1) p[1] = static_cast<uint8_t>(u >> 8);
    if (bytes > 2) p[2] = static_cast<uint8_t>(u >> 16);
    if (bytes > 3) p[3] = static_cast<uint8_t>(u >> 24);
}

inline float loadUnit(const uint8_t* p, int bytes, int isFloat) QUANTAP_RT {
    if (isFloat && bytes >= 4) {
        float v = 0;
        std::memcpy(&v, p, sizeof(float));
        return v;
    }
    return static_cast<float>(static_cast<double>(loadLJ(p, bytes)) * kLJUnit);
}

inline int32_t roundLJ(int32_t lj, int bits) QUANTAP_RT {
    if (bits >= 32) return lj;
    const int s = 32 - (bits < 2 ? 2 : bits);
    const int64_t v = lj;
    const int64_t half = (int64_t)1 << (s - 1);
    const int64_t r = (v + (v >= 0 ? half : -half)) / ((int64_t)1 << s);
    const int64_t hi = ((int64_t)1 << (31 - s)) - 1;
    const int64_t lo = -((int64_t)1 << (31 - s));
    return static_cast<int32_t>(r > hi ? hi : (r < lo ? lo : r));
}

inline int32_t quantizeGrid(double y, int bits) QUANTAP_RT {
    const int b = bits < 2 ? 2 : (bits > 32 ? 32 : bits);
    const double maxV = (double)((int64_t)1 << (b - 1)) - 1.0;
    const double minV = -((double)((int64_t)1 << (b - 1)));
    const double v = std::isfinite(y) ? std::round(y) : 0.0;
    return static_cast<int32_t>(v > maxV ? maxV : (v < minV ? minV : v));
}

struct WordGrid {
    int bytes = 4;
    int bits = 32;
    int shift = 0;
};

inline WordGrid gridFor(int bytes, int bits, int alignedHigh) QUANTAP_RT {
    if (bytes == 2) return {2, 16, 0};
    if (bytes == 3) return {3, 24, 0};
    if (bits <= 16) return {4, 16, alignedHigh ? 16 : 0};
    if (bits == 24) return {4, 24, alignedHigh ? 8 : 0};
    return {4, 32, 0};
}

inline int32_t loadNativeGrid(const uint8_t* p, int bytes, int bits, int alignedHigh) QUANTAP_RT {
    if (bytes <= 2) return loadNative(p, bytes);
    if (bytes == 3) return loadNative(p, 3);
    const WordGrid grid = gridFor(bytes, bits, alignedHigh);
    const int32_t w = loadNative(p, 4);
    if (grid.shift != 0) return w >> grid.shift;
    if (grid.bits == 16) return static_cast<int16_t>(w);
    if (grid.bits == 24) return static_cast<int32_t>(static_cast<uint32_t>(w) << 8) >> 8;
    return w;
}

inline int32_t toLJ(int32_t native, int bytes) QUANTAP_RT {
    const int b = bytes < 2 ? 2 : (bytes > 4 ? 4 : bytes);
    return static_cast<int32_t>(static_cast<uint32_t>(native) << (32 - 8 * b));
}

inline WordGrid sinkGrid(int bytes, int bits) QUANTAP_RT {
    const int width = 8 * (bytes < 2 ? 2 : (bytes > 4 ? 4 : bytes));
    const int b = bits <= 16 ? 16 : (bits <= 24 ? 24 : 32);
    const int g = b < width ? b : width;
    return {width / 8, g, width - g};
}

inline void storeFromLJ(uint8_t* p, int32_t lj, const WordGrid& grid, HPTPDF* dither, int channel) QUANTAP_RT {
    int32_t native;
    if (dither == nullptr || grid.bits >= 32) {
        native = roundLJ(lj, grid.bits);
    } else {
        const double y = std::ldexp((double)lj, grid.bits - 32) + dither->next(channel);
        native = quantizeGrid(y, grid.bits);
    }
    storeBytes(p, static_cast<int32_t>(static_cast<uint32_t>(native) << grid.shift), grid.bytes);
}

template <int Shift>
inline int64x2_t roundLJHalfAwayPair(int64x2_t v) QUANTAP_RT {
    constexpr int64_t half = int64_t{1} << (Shift - 1);
    constexpr int64_t hi = (int64_t{1} << (31 - Shift)) - 1;
    constexpr int64_t lo = -(int64_t{1} << (31 - Shift));
    const uint64x2_t neg = vcltq_s64(v, vdupq_n_s64(0));
    const int64x2_t halfv = vdupq_n_s64(half);
    const int64x2_t adj = vbslq_s64(neg, vsubq_s64(v, halfv), vaddq_s64(v, halfv));
    const int64x2_t mag = vshrq_n_s64(vabsq_s64(adj), Shift);
    const int64x2_t rounded = vbslq_s64(neg, vnegq_s64(mag), mag);
    const int64x2_t top = vdupq_n_s64(hi);
    const int64x2_t bot = vdupq_n_s64(lo);
    const int64x2_t capped = vbslq_s64(vcgtq_s64(rounded, top), top, rounded);
    return vbslq_s64(vcltq_s64(capped, bot), bot, capped);
}

template <int Bits>
inline int32x4_t roundLJx4(int32x4_t lj) QUANTAP_RT {
    constexpr int shift = 32 - Bits;
    const int64x2_t lo = roundLJHalfAwayPair<shift>(vmovl_s32(vget_low_s32(lj)));
    const int64x2_t hi = roundLJHalfAwayPair<shift>(vmovl_high_s32(lj));
    return vcombine_s32(vqmovn_s64(lo), vqmovn_s64(hi));
}

/// Loads exactly 12 bytes into lanes 0..11 with no over-read and no stack bounce.
inline uint8x16_t loadBytes12(const uint8_t* src) QUANTAP_RT {
    uint32_t hi4 = 0;
    std::memcpy(&hi4, src + 8, 4);
    return vcombine_u8(vld1_u8(src), vreinterpret_u8_u32(vdup_n_u32(hi4)));
}

/// Stores lanes 0..11 (exactly 12 bytes) with no over-write and no stack bounce.
inline void storeBytes12(uint8_t* dst, uint8x16_t v) QUANTAP_RT {
    vst1_u8(dst, vget_low_u8(v));
    const uint32_t hi4 = vgetq_lane_u32(vreinterpretq_u32_u8(v), 2);
    std::memcpy(dst + 8, &hi4, 4);
}

inline void repackBlock(const uint8_t* src, int inBytes, uint8_t* dst, const WordGrid& grid, int count) QUANTAP_RT {
    if (src == nullptr || dst == nullptr || count <= 0 || inBytes <= 0 || grid.bytes <= 0) {
        return;
    }
    const bool alignedNoShift = (grid.shift == 0 && grid.bits == grid.bytes * 8);
    if (alignedNoShift && inBytes == grid.bytes) {
        std::memmove(dst, src, static_cast<size_t>(count) * static_cast<size_t>(inBytes));
        return;
    }
    const size_t inSpan = static_cast<size_t>(count) * static_cast<size_t>(inBytes);
    const size_t outSpan = static_cast<size_t>(count) * static_cast<size_t>(grid.bytes);
    const bool srcOverlapsDst = (dst >= src && dst < src + inSpan);
    const bool anyOverlap = (dst < src + inSpan) && (src < dst + outSpan);
    const bool canNeon = (!anyOverlap || (dst == src && grid.bytes <= inBytes)) &&
                         (inBytes == 2 || inBytes == 3 || inBytes == 4) &&
                         (grid.bytes == 2 || grid.bytes == 3 || grid.bytes == 4) &&
                         (grid.bits == 16 || grid.bits == 24 || grid.bits == 32);
    if (canNeon) {
        alignas(16) constexpr uint8_t kLoad24Idx[16] = {
            0xFF, 0, 1, 2, 0xFF, 3, 4, 5, 0xFF, 6, 7, 8, 0xFF, 9, 10, 11};
        alignas(16) constexpr uint8_t kPack24Idx[16] = {
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 0, 0, 0, 0};
        const uint8x16_t vLoad24 = vld1q_u8(kLoad24Idx);
        const uint8x16_t vPack24 = vld1q_u8(kPack24Idx);
        const int shift = grid.shift;
        int i = 0;
        for (; i + 4 <= count; i += 4) {
            const uint8_t* sp = src + static_cast<size_t>(i) * static_cast<size_t>(inBytes);
            int32x4_t lj;
            if (inBytes == 2) {
                const int16x4_t s16 = vreinterpret_s16_u8(vld1_u8(sp));
                lj = vshlq_n_s32(vmovl_s16(s16), 16);
            } else if (inBytes == 3) {
                const uint8x16_t b = loadBytes12(sp);
                lj = vreinterpretq_s32_u8(vqtbl1q_u8(b, vLoad24));
            } else {
                lj = vreinterpretq_s32_u8(vld1q_u8(sp));
            }
            int32x4_t q;
            if (grid.bits == 16) {
                q = roundLJx4<16>(lj);
            } else if (grid.bits == 24) {
                q = roundLJx4<24>(lj);
            } else {
                q = lj;
            }
            const uint32x4_t shifted = vshlq_u32(vreinterpretq_u32_s32(q), vdupq_n_s32(shift));
            uint8_t* dp = dst + static_cast<size_t>(i) * static_cast<size_t>(grid.bytes);
            if (grid.bytes == 2) {
                vst1_u8(dp, vreinterpret_u8_s16(vmovn_s32(vreinterpretq_s32_u32(shifted))));
            } else if (grid.bytes == 3) {
                storeBytes12(dp, vqtbl1q_u8(vreinterpretq_u8_u32(shifted), vPack24));
            } else {
                vst1q_u8(dp, vreinterpretq_u8_u32(shifted));
            }
        }
        for (; i < count; ++i) {
            storeFromLJ(dst + static_cast<size_t>(i) * static_cast<size_t>(grid.bytes),
                        loadLJ(src + static_cast<size_t>(i) * static_cast<size_t>(inBytes), inBytes),
                        grid, nullptr, 0);
        }
        return;
    }
    if (srcOverlapsDst && grid.bytes > inBytes) {
        for (int i = count - 1; i >= 0; --i) {
            storeFromLJ(dst + static_cast<size_t>(i) * static_cast<size_t>(grid.bytes),
                        loadLJ(src + static_cast<size_t>(i) * static_cast<size_t>(inBytes), inBytes),
                        grid, nullptr, 0);
        }
        return;
    }
    for (int i = 0; i < count; ++i) {
        storeFromLJ(dst + static_cast<size_t>(i) * static_cast<size_t>(grid.bytes),
                    loadLJ(src + static_cast<size_t>(i) * static_cast<size_t>(inBytes), inBytes),
                    grid, nullptr, 0);
    }
}

inline uint16_t loadU16(const uint8_t* p) QUANTAP_RT {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t loadU32(const uint8_t* p) QUANTAP_RT {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline void storeU16(uint8_t* p, uint16_t v) QUANTAP_RT {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

inline void storeU32(uint8_t* p, uint32_t v) QUANTAP_RT {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

inline void storeFourCC(uint8_t* p, const char* ascii) QUANTAP_RT {
    p[0] = static_cast<uint8_t>(ascii[0]);
    p[1] = static_cast<uint8_t>(ascii[1]);
    p[2] = static_cast<uint8_t>(ascii[2]);
    p[3] = static_cast<uint8_t>(ascii[3]);
}

inline void swapSampleEndianness(uint8_t* data, size_t len, int bytesPerSample) QUANTAP_RT {
    if (data == nullptr || len == 0) {
        return;
    }
    if (bytesPerSample == 2) {
        size_t off = 0;
        for (; off + 16 <= len; off += 16) {
            vst1q_u8(data + off, vrev16q_u8(vld1q_u8(data + off)));
        }
        for (; off + 1 < len; off += 2) {
            const uint8_t t = data[off];
            data[off] = data[off + 1];
            data[off + 1] = t;
        }
    } else if (bytesPerSample == 3) {
        alignas(16) constexpr uint8_t kSwap24Idx[16] = {
            2, 1, 0, 5, 4, 3, 8, 7, 6, 11, 10, 9, 0xFF, 0xFF, 0xFF, 0xFF};
        const uint8x16_t idx = vld1q_u8(kSwap24Idx);
        size_t off = 0;
        for (; off + 16 <= len; off += 12) {
            const uint8x16_t swapped = vqtbl1q_u8(vld1q_u8(data + off), idx);
            storeBytes12(data + off, swapped);
        }
        for (; off + 2 < len; off += 3) {
            const uint8_t t = data[off];
            data[off] = data[off + 2];
            data[off + 2] = t;
        }
    } else if (bytesPerSample == 4) {
        size_t off = 0;
        for (; off + 16 <= len; off += 16) {
            vst1q_u8(data + off, vrev32q_u8(vld1q_u8(data + off)));
        }
        for (; off + 3 < len; off += 4) {
            const uint8_t t0 = data[off];
            data[off] = data[off + 3];
            data[off + 3] = t0;
            const uint8_t t1 = data[off + 1];
            data[off + 1] = data[off + 2];
            data[off + 2] = t1;
        }
    }
}

/// Unsigned 16-bit magnitude peak accumulator (INT16_MIN wraps to 0x8000 = 32768u under vabsq_s16).
inline uint16x8_t accumulateAbsPeakS16x8(uint16x8_t acc, int16x8_t v) QUANTAP_RT {
    return vmaxq_u16(acc, vreinterpretq_u16_s16(vabsq_s16(v)));
}

inline int32_t horizontalPeakU16x8(uint16x8_t acc) QUANTAP_RT {
    return static_cast<int32_t>(vmaxvq_u16(acc));
}

/// Packs left-justified int32 samples to LE 16-, 24-, or 32-bit PCM using NEON.
inline void packLJToLE(const int32_t* src, size_t count, int outBps, uint8_t* dst) QUANTAP_RT {
    if (src == nullptr || dst == nullptr || count == 0) {
        return;
    }
    if (outBps == 4) {
        std::memcpy(dst, src, count * sizeof(int32_t));
        return;
    }
    size_t i = 0;
    if (outBps == 2) {
        for (; i + 4 <= count; i += 4) {
            const int32x4_t q = roundLJx4<16>(vld1q_s32(src + i));
            vst1_u8(dst + i * 2, vreinterpret_u8_s16(vqmovn_s32(q)));
        }
        for (; i < count; ++i) {
            storeBytes(dst + i * 2, roundLJ(src[i], 16), 2);
        }
        return;
    }
    if (outBps == 3) {
        alignas(16) constexpr uint8_t kPack24Idx[16] = {
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 0, 0, 0, 0};
        const uint8x16_t idx = vld1q_u8(kPack24Idx);
        for (; i + 4 <= count; i += 4) {
            const int32x4_t q = roundLJx4<24>(vld1q_s32(src + i));
            storeBytes12(dst + i * 3, vqtbl1q_u8(vreinterpretq_u8_s32(q), idx));
        }
        for (; i < count; ++i) {
            storeBytes(dst + i * 3, roundLJ(src[i], 24), 3);
        }
    }
}

/// Unpacks contiguous packed PCM (16/24/32-bit LE/BE or float32 LE/BE) to left-justified int32 using NEON.
inline void unpackPCMToLJ(
    const uint8_t* src,
    size_t count,
    int inBps,
    bool littleEndian,
    bool isFloat,
    int32_t* dst) QUANTAP_RT {
    if (src == nullptr || dst == nullptr || count == 0) {
        return;
    }
    size_t i = 0;
    if (isFloat && inBps == 4) {
        const uint32x4_t vAbsMask = vdupq_n_u32(0x7FFFFFFFu);
        const uint32x4_t vInfBits = vdupq_n_u32(0x7F800000u);
        const float32x4_t vNeg1F = vdupq_n_f32(-1.0f);
        const float32x4_t vPos1F = vdupq_n_f32(1.0f);
        const float32x4_t vZeroF = vdupq_n_f32(0.0f);
        const float64x2_t vScale = vdupq_n_f64(kInt32MaxD);
        const int32x4_t vInt32Min = vdupq_n_s32(kInt32Min);
        const int32x4_t vInt32Max = vdupq_n_s32(kInt32Max);
        for (; i + 4 <= count; i += 4) {
            uint8x16_t raw = vld1q_u8(src + i * 4);
            if (!littleEndian) {
                raw = vrev32q_u8(raw);
            }
            const float32x4_t vf = vreinterpretq_f32_u8(raw);
            const uint32x4_t finiteMask = vcltq_u32(vandq_u32(vreinterpretq_u32_f32(vf), vAbsMask), vInfBits);
            const uint32x4_t leNeg1 = vandq_u32(finiteMask, vcleq_f32(vf, vNeg1F));
            const uint32x4_t gePos1 = vandq_u32(finiteMask, vcgeq_f32(vf, vPos1F));
            const float32x4_t safeF = vbslq_f32(finiteMask, vminq_f32(vPos1F, vmaxq_f32(vNeg1F, vf)), vZeroF);
            const float64x2_t dLo = vcvt_f64_f32(vget_low_f32(safeF));
            const float64x2_t dHi = vcvt_high_f64_f32(safeF);
            const int64x2_t qLo = vcvtq_s64_f64(vrndaq_f64(vmulq_f64(dLo, vScale)));
            const int64x2_t qHi = vcvtq_s64_f64(vrndaq_f64(vmulq_f64(dHi, vScale)));
            int32x4_t res = vcombine_s32(vmovn_s64(qLo), vmovn_s64(qHi));
            res = vbslq_s32(leNeg1, vInt32Min, res);
            res = vbslq_s32(gePos1, vInt32Max, res);
            vst1q_s32(dst + i, res);
        }
        for (; i < count; ++i) {
            const uint8_t* s = src + i * 4;
            const uint32_t bits = littleEndian
                                      ? loadU32(s)
                                      : ((static_cast<uint32_t>(s[0]) << 24) | (static_cast<uint32_t>(s[1]) << 16) |
                                         (static_cast<uint32_t>(s[2]) << 8) | static_cast<uint32_t>(s[3]));
            float f = 0.0f;
            std::memcpy(&f, &bits, 4);
            if (!std::isfinite(f)) {
                dst[i] = 0;
            } else if (f <= -1.0f) {
                dst[i] = kInt32Min;
            } else if (f >= 1.0f) {
                dst[i] = kInt32Max;
            } else {
                dst[i] = static_cast<int32_t>(std::llround(static_cast<double>(f) * kInt32MaxD));
            }
        }
        return;
    }
    if (inBps == 2) {
        for (; i + 8 <= count; i += 8) {
            uint8x16_t raw = vld1q_u8(src + i * 2);
            if (!littleEndian) {
                raw = vrev16q_u8(raw);
            }
            const int16x8_t s16 = vreinterpretq_s16_u8(raw);
            vst1q_s32(dst + i, vshlq_n_s32(vmovl_s16(vget_low_s16(s16)), 16));
            vst1q_s32(dst + i + 4, vshlq_n_s32(vmovl_high_s16(s16), 16));
        }
        for (; i < count; ++i) {
            const uint8_t* s = src + i * 2;
            const uint32_t u = littleEndian
                                   ? static_cast<uint32_t>(loadU16(s))
                                   : ((static_cast<uint32_t>(s[0]) << 8) | static_cast<uint32_t>(s[1]));
            dst[i] = static_cast<int32_t>(u << 16);
        }
        return;
    }
    if (inBps == 3) {
        alignas(16) constexpr uint8_t kLE24ToLJ[16] = {
            0xFF, 0, 1, 2, 0xFF, 3, 4, 5, 0xFF, 6, 7, 8, 0xFF, 9, 10, 11};
        alignas(16) constexpr uint8_t kBE24ToLJ[16] = {
            0xFF, 2, 1, 0, 0xFF, 5, 4, 3, 0xFF, 8, 7, 6, 0xFF, 11, 10, 9};
        const uint8x16_t idx = vld1q_u8(littleEndian ? kLE24ToLJ : kBE24ToLJ);
        for (; i + 4 <= count; i += 4) {
            vst1q_s32(dst + i, vreinterpretq_s32_u8(vqtbl1q_u8(loadBytes12(src + i * 3), idx)));
        }
        for (; i < count; ++i) {
            const uint8_t* s = src + i * 3;
            const uint32_t u = littleEndian
                                   ? (static_cast<uint32_t>(s[0]) | (static_cast<uint32_t>(s[1]) << 8) |
                                      (static_cast<uint32_t>(s[2]) << 16))
                                   : ((static_cast<uint32_t>(s[0]) << 16) | (static_cast<uint32_t>(s[1]) << 8) |
                                      static_cast<uint32_t>(s[2]));
            dst[i] = static_cast<int32_t>(u << 8);
        }
        return;
    }
    if (inBps == 4) {
        if (littleEndian) {
            std::memcpy(dst, src, count * sizeof(int32_t));
        } else {
            for (; i + 4 <= count; i += 4) {
                vst1q_s32(dst + i, vreinterpretq_s32_u8(vrev32q_u8(vld1q_u8(src + i * 4))));
            }
            for (; i < count; ++i) {
                const uint8_t* s = src + i * 4;
                dst[i] = static_cast<int32_t>((static_cast<uint32_t>(s[0]) << 24) | (static_cast<uint32_t>(s[1]) << 16) |
                                              (static_cast<uint32_t>(s[2]) << 8) | static_cast<uint32_t>(s[3]));
            }
        }
    }
}

/// Applies optional HP-TPDF dithered gain in-place to packed LE 16/24/32-bit PCM using NEON.
inline void scalePackedPCMDithered(
    uint8_t* data,
    size_t len,
    int bps,
    int channels,
    double gain,
    HPTPDF* dither) QUANTAP_RT {
    if (data == nullptr || len == 0 || bps < 2 || bps > 4) {
        return;
    }
    const size_t totalSamples = len / static_cast<size_t>(bps);
    if (totalSamples == 0) {
        return;
    }
    const int chCount = channels > 0 ? channels : 2;
    const double lo = bps == 2 ? kInt16MinD : (bps == 3 ? kInt24MinD : kInt32MinD);
    const double hi = bps == 2 ? kInt16MaxD : (bps == 3 ? kInt24MaxD : kInt32MaxD);
    const float64x2_t vGain = vdupq_n_f64(gain);
    const float64x2_t vLo = vdupq_n_f64(lo);
    const float64x2_t vHi = vdupq_n_f64(hi);
    const bool addDither = (dither != nullptr) && bps < 4;
    size_t i = 0;

    auto quant4 = [&](int32x4_t words, size_t baseIdx) -> int32x4_t {
        float64x2_t dLo = vdupq_n_f64(0.0);
        float64x2_t dHi = vdupq_n_f64(0.0);
        if (addDither) {
            const double d0 = dither->next(static_cast<int>(baseIdx % static_cast<size_t>(chCount)) & 1);
            const double d1 = dither->next(static_cast<int>((baseIdx + 1) % static_cast<size_t>(chCount)) & 1);
            const double d2 = dither->next(static_cast<int>((baseIdx + 2) % static_cast<size_t>(chCount)) & 1);
            const double d3 = dither->next(static_cast<int>((baseIdx + 3) % static_cast<size_t>(chCount)) & 1);
            dLo = float64x2_t{d0, d1};
            dHi = float64x2_t{d2, d3};
        }
        const float64x2_t sLo = vcvtq_f64_s64(vmovl_s32(vget_low_s32(words)));
        const float64x2_t sHi = vcvtq_f64_s64(vmovl_high_s32(words));
        const float64x2_t yLo = vrndaq_f64(vfmaq_f64(dLo, sLo, vGain));
        const float64x2_t yHi = vrndaq_f64(vfmaq_f64(dHi, sHi, vGain));
        const int64x2_t qLo = vcvtq_s64_f64(vminq_f64(vHi, vmaxq_f64(vLo, yLo)));
        const int64x2_t qHi = vcvtq_s64_f64(vminq_f64(vHi, vmaxq_f64(vLo, yHi)));
        return vcombine_s32(vmovn_s64(qLo), vmovn_s64(qHi));
    };

    if (bps == 2) {
        for (; i + 4 <= totalSamples; i += 4) {
            const int32x4_t q = quant4(vmovl_s16(vreinterpret_s16_u8(vld1_u8(data + i * 2))), i);
            vst1_u8(data + i * 2, vreinterpret_u8_s16(vmovn_s32(q)));
        }
    } else if (bps == 3) {
        alignas(16) constexpr uint8_t kUnpack24LJ[16] = {
            0xFF, 0, 1, 2, 0xFF, 3, 4, 5, 0xFF, 6, 7, 8, 0xFF, 9, 10, 11};
        alignas(16) constexpr uint8_t kPack24[16] = {
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 0, 0, 0, 0};
        const uint8x16_t uIdx = vld1q_u8(kUnpack24LJ);
        const uint8x16_t pIdx = vld1q_u8(kPack24);
        for (; i + 4 <= totalSamples; i += 4) {
            const int32x4_t words = vshrq_n_s32(vreinterpretq_s32_u8(vqtbl1q_u8(loadBytes12(data + i * 3), uIdx)), 8);
            const int32x4_t q = quant4(words, i);
            storeBytes12(data + i * 3, vqtbl1q_u8(vreinterpretq_u8_s32(q), pIdx));
        }
    } else {
        for (; i + 4 <= totalSamples; i += 4) {
            const int32x4_t q = quant4(vreinterpretq_s32_u8(vld1q_u8(data + i * 4)), i);
            vst1q_u8(data + i * 4, vreinterpretq_u8_s32(q));
        }
    }
    for (; i < totalSamples; ++i) {
        const size_t off = i * static_cast<size_t>(bps);
        const int32_t word = loadNative(data + off, bps);
        const double d = addDither ? dither->next(static_cast<int>(i % static_cast<size_t>(chCount)) & 1) : 0.0;
        const double scaled = std::round(static_cast<double>(word) * gain + d);
        const int32_t next = static_cast<int32_t>(std::clamp(scaled, lo, hi));
        storeBytes(data + off, next, bps);
    }
}

/// Returns true iff any packed LE integer sample in `packed` has non-zero bits below `targetBits`.
inline bool hasPrecisionBelowBits(
    const uint8_t* packed,
    size_t sampleCount,
    int pipeBPS,
    int targetBits) QUANTAP_RT {
    if (packed == nullptr || sampleCount == 0 || pipeBPS < 2 || pipeBPS > 4) {
        return false;
    }
    const int pipeBits = 8 * pipeBPS;
    if (targetBits >= pipeBits) {
        return false;
    }
    const int dropBits = pipeBits - std::max(targetBits, 0);
    const uint32_t mask = dropBits >= 32 ? 0xFFFFFFFFu : ((1u << dropBits) - 1u);
    size_t i = 0;
    if (pipeBPS == 4) {
        const uint32x4_t vMask = vdupq_n_u32(mask);
        for (; i + 16 <= sampleCount; i += 16) {
            const uint32x4_t a0 = vorrq_u32(
                vreinterpretq_u32_u8(vld1q_u8(packed + i * 4)),
                vreinterpretq_u32_u8(vld1q_u8(packed + (i + 4) * 4)));
            const uint32x4_t a1 = vorrq_u32(
                vreinterpretq_u32_u8(vld1q_u8(packed + (i + 8) * 4)),
                vreinterpretq_u32_u8(vld1q_u8(packed + (i + 12) * 4)));
            if (vmaxvq_u32(vandq_u32(vorrq_u32(a0, a1), vMask)) != 0) {
                return true;
            }
        }
        uint32x4_t acc = vdupq_n_u32(0);
        for (; i + 4 <= sampleCount; i += 4) {
            acc = vorrq_u32(acc, vreinterpretq_u32_u8(vld1q_u8(packed + i * 4)));
        }
        if (vmaxvq_u32(vandq_u32(acc, vMask)) != 0) {
            return true;
        }
        for (; i < sampleCount; ++i) {
            uint32_t w = 0;
            std::memcpy(&w, packed + i * 4, 4);
            if ((w & mask) != 0) return true;
        }
        return false;
    }
    if (pipeBPS == 3) {
        if (dropBits == 8) {
            for (; i + 16 <= sampleCount; i += 16) {
                const uint8x16x3_t v = vld3q_u8(packed + i * 3);
                if (vmaxvq_u8(v.val[0]) != 0) {
                    return true;
                }
            }
        } else {
            const uint8_t b0 = static_cast<uint8_t>(mask & 0xFFu);
            const uint8_t b1 = static_cast<uint8_t>((mask >> 8) & 0xFFu);
            const uint8_t b2 = static_cast<uint8_t>((mask >> 16) & 0xFFu);
            const uint8x16_t m0 = vdupq_n_u8(b0);
            const uint8x16_t m1 = vdupq_n_u8(b1);
            const uint8x16_t m2 = vdupq_n_u8(b2);
            for (; i + 16 <= sampleCount; i += 16) {
                const uint8x16x3_t v = vld3q_u8(packed + i * 3);
                uint8x16_t acc = (b0 == 0xFFu) ? v.val[0] : vandq_u8(v.val[0], m0);
                if (b1 != 0) {
                    acc = vorrq_u8(acc, (b1 == 0xFFu) ? v.val[1] : vandq_u8(v.val[1], m1));
                    if (b2 != 0) {
                        acc = vorrq_u8(acc, (b2 == 0xFFu) ? v.val[2] : vandq_u8(v.val[2], m2));
                    }
                }
                if (vmaxvq_u8(acc) != 0) {
                    return true;
                }
            }
        }
        for (; i < sampleCount; ++i) {
            const uint8_t* p = packed + i * 3;
            const uint32_t w = static_cast<uint32_t>(p[0]) |
                               (static_cast<uint32_t>(p[1]) << 8) |
                               (static_cast<uint32_t>(p[2]) << 16);
            if ((w & mask) != 0) return true;
        }
        return false;
    }
    const uint16x8_t vMask = vdupq_n_u16(static_cast<uint16_t>(mask));
    for (; i + 32 <= sampleCount; i += 32) {
        const uint16x8_t a0 = vorrq_u16(
            vreinterpretq_u16_u8(vld1q_u8(packed + i * 2)),
            vreinterpretq_u16_u8(vld1q_u8(packed + (i + 8) * 2)));
        const uint16x8_t a1 = vorrq_u16(
            vreinterpretq_u16_u8(vld1q_u8(packed + (i + 16) * 2)),
            vreinterpretq_u16_u8(vld1q_u8(packed + (i + 24) * 2)));
        if (vmaxvq_u16(vandq_u16(vorrq_u16(a0, a1), vMask)) != 0) {
            return true;
        }
    }
    uint16x8_t acc = vdupq_n_u16(0);
    for (; i + 8 <= sampleCount; i += 8) {
        acc = vorrq_u16(acc, vreinterpretq_u16_u8(vld1q_u8(packed + i * 2)));
    }
    if (vmaxvq_u16(vandq_u16(acc, vMask)) != 0) {
        return true;
    }
    for (; i < sampleCount; ++i) {
        uint16_t w = 0;
        std::memcpy(&w, packed + i * 2, 2);
        if ((w & mask) != 0) return true;
    }
    return false;
}

inline constexpr uint32_t kFourCCRiff = 0x46464952u; // "RIFF"
inline constexpr uint32_t kFourCCWave = 0x45564157u; // "WAVE"
inline constexpr uint32_t kFourCCFmt = 0x20746d66u;  // "fmt "
inline constexpr uint32_t kFourCCData = 0x61746164u; // "data"

} // namespace quantap::pcm
