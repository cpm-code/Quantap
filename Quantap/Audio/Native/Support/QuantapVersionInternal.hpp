#pragma once

#include "QuantapVersionBridge.h"
#include <cstring>

namespace quantap::versionInternal {

inline constexpr int kComponentMax = 999'999'999;

inline bool isASCIIDigits(const char* raw) {
    if (raw == nullptr || raw[0] == '\0') return false;
    for (const char* p = raw; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return false;
    }
    return true;
}

inline int parseComponent(const char* raw) {
    if (!isASCIIDigits(raw)) return -1;
    if (std::strlen(raw) > 1 && raw[0] == '0') return -1;
    long value = 0;
    for (const char* p = raw; *p != '\0'; ++p) {
        value = value * 10 + (*p - '0');
        if (value > kComponentMax) return -1;
    }
    return value >= 0 && value <= kComponentMax ? static_cast<int>(value) : -1;
}

inline int maturityCode(const char* raw) {
    if (raw == nullptr) return -1;
    if (std::strcmp(raw, "alpha") == 0) return quantapQuantapMaturityAlpha;
    if (std::strcmp(raw, "beta") == 0) return quantapQuantapMaturityBeta;
    if (std::strcmp(raw, "gold") == 0) return quantapQuantapMaturityGold;
    return -1;
}

} // namespace quantap::versionInternal
