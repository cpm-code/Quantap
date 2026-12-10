#pragma once

#include "NativeTestAssert.hpp"

#include <cstdint>
#include <cstring>

namespace quantap::native_test::tap_pack {

inline int32_t scalarWord24(const uint8_t* p, int container, bool high) {
    if (container == 3) {
        const int32_t v = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) |
                          (static_cast<int32_t>(p[2]) << 16);
        return (v << 8) >> 8;
    }
    int32_t v = 0;
    std::memcpy(&v, p, 4);
    return high ? (v >> 8) : ((v << 8) >> 8);
}

inline float scalarPeak24(int32_t v) {
    if (v == -8388608) return 1.0f;
    return static_cast<float>(v < 0 ? -v : v) * (1.0f / 8388608.0f);
}

inline void storeWord24(int32_t i24, int outBPS, uint8_t* dest) {
    const uint32_t u =
        outBPS == 3 ? static_cast<uint32_t>(i24) & 0x00FFFFFFu : (static_cast<uint32_t>(i24) << 8);
    dest[0] = static_cast<uint8_t>(u);
    dest[1] = static_cast<uint8_t>(u >> 8);
    dest[2] = static_cast<uint8_t>(u >> 16);
    if (outBPS == 4) dest[3] = static_cast<uint8_t>(u >> 24);
}

inline int32_t scalarWordIngress(const uint8_t* p, int container, int bits, int alignedHigh) {
    if (container >= 4) {
        int32_t w = 0;
        std::memcpy(&w, p, 4);
        if (bits >= 32 || alignedHigh) return w;
        return ((w << 8) >> 8) << 8;
    }
    if (container == 3) {
        int value = static_cast<int>(p[0]) | (static_cast<int>(p[1]) << 8) |
                    (static_cast<int>(p[2]) << 16);
        if (value & 0x800000) value |= ~0xFFFFFF;
        return static_cast<int32_t>(value) << 8;
    }
    int16_t s = 0;
    std::memcpy(&s, p, 2);
    return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint16_t>(s)) << 16);
}

inline float scalarPeakIngress(int32_t w) {
    return std::fabs(static_cast<float>(w) / 2147483648.f);
}

inline void expectFloatBits(float got, float want) {
    uint32_t g = 0;
    uint32_t w = 0;
    std::memcpy(&g, &got, 4);
    std::memcpy(&w, &want, 4);
    QUANTAP_NATIVE_EXPECT_EQ(g, w);
}

} // namespace quantap::native_test::tap_pack
