#pragma once

#include <cstdint>
#include <cstring>

namespace quantap::host {

inline void copyCapped(char* dst, int cap, const char* src) {
    if (dst == nullptr || cap <= 0) {
        return;
    }
    dst[0] = '\0';
    if (src == nullptr) {
        return;
    }
    std::strncpy(dst, src, static_cast<size_t>(cap - 1));
    dst[cap - 1] = '\0';
}

inline int copyDoubles(double* dst, int cap, const double* src, int32_t count) {
    if (dst == nullptr || src == nullptr || cap <= 0 || count <= 0) {
        return 0;
    }
    const int n = count < cap ? static_cast<int>(count) : cap;
    std::memcpy(dst, src, sizeof(double) * static_cast<size_t>(n));
    return n;
}

inline int copyInts(int* dst, int cap, const int32_t* src, int32_t count) {
    if (dst == nullptr || src == nullptr || cap <= 0 || count <= 0) {
        return 0;
    }
    const int n = count < cap ? static_cast<int>(count) : cap;
    std::memcpy(dst, src, sizeof(int) * static_cast<size_t>(n));
    return n;
}

} // namespace quantap::host
