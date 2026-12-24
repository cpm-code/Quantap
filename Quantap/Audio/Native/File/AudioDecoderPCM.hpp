#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace quantap::file {

inline uint32_t readLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline int32_t floatToS32(float f) {
    if (!std::isfinite(f)) {
        return 0;
    }
    const double clamped = std::max(-1.0, std::min(1.0, static_cast<double>(f)));
    if (clamped <= -1.0) {
        return INT32_MIN;
    }
    if (clamped >= 1.0) {
        return INT32_MAX;
    }
    return static_cast<int32_t>(std::llround(clamped * 2147483647.0));
}

} // namespace quantap::file
