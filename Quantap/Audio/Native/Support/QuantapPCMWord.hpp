#pragma once

/// LE 2/3/4-byte PCM codec: left-justified int32 full scale is 2^31.
/// `dither == nullptr` performs exact half-away-from-zero rounding (bit-exact when input fits grid).
#include <cmath>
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
inline constexpr uint32_t kInt32FullScaleU = 0x80000000u;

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

inline void repackBlock(const uint8_t* src, int inBytes, uint8_t* dst, const WordGrid& grid, int count) QUANTAP_RT {
    for (int i = 0; i < count; ++i) {
        storeFromLJ(dst + (size_t)i * (size_t)grid.bytes, loadLJ(src + (size_t)i * (size_t)inBytes, inBytes), grid, nullptr, 0);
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
        for (size_t off = 0; off + 1 < len; off += 2) {
            const uint8_t t = data[off];
            data[off] = data[off + 1];
            data[off + 1] = t;
        }
    } else if (bytesPerSample == 3) {
        for (size_t off = 0; off + 2 < len; off += 3) {
            const uint8_t t = data[off];
            data[off] = data[off + 2];
            data[off + 2] = t;
        }
    } else if (bytesPerSample == 4) {
        for (size_t off = 0; off + 3 < len; off += 4) {
            const uint8_t t0 = data[off];
            data[off] = data[off + 3];
            data[off + 3] = t0;
            const uint8_t t1 = data[off + 1];
            data[off + 1] = data[off + 2];
            data[off + 2] = t1;
        }
    }
}

inline constexpr uint32_t kFourCCRiff = 0x46464952u; // "RIFF"
inline constexpr uint32_t kFourCCWave = 0x45564157u; // "WAVE"
inline constexpr uint32_t kFourCCFmt = 0x20746d66u;  // "fmt "
inline constexpr uint32_t kFourCCData = 0x61746164u; // "data"

} // namespace quantap::pcm
