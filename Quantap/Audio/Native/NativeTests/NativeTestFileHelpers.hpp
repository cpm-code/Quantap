#pragma once

#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

namespace quantap::native_test {

inline std::string writeTempTestFile(const char* prefix, const std::vector<uint8_t>& bytes, const char* ext) {
    char tmpl[128]{};
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/%sXXXXXX", prefix);
    const int fd = mkstemp(tmpl);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    if (fd >= 0) {
        close(fd);
    }
    std::string path = std::string(tmpl) + ext;
    std::rename(tmpl, path.c_str());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(f != nullptr);
    if (f != nullptr) {
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
    }
    return path;
}

inline std::vector<uint8_t> generateSDM2Sine(
    uint32_t dsdRate, double freqHz, double amp, size_t numBytes, bool msbFirst = true) {
    constexpr double kPi = 3.14159265358979323846;
    std::vector<uint8_t> out(numBytes, 0);
    double int1 = 0.0;
    double int2 = 0.0;
    double prev = -1.0;
    size_t sampleIdx = 0;
    for (size_t b = 0; b < numBytes; ++b) {
        uint8_t byte = 0;
        for (uint32_t bit = 0; bit < 8u; ++bit) {
            const double t = static_cast<double>(sampleIdx++) / static_cast<double>(dsdRate);
            const double x = amp * std::sin(2.0 * kPi * freqHz * t);
            int1 += 0.5 * (x - prev);
            int2 += 0.5 * (int1 - prev);
            const bool one = int2 >= 0.0;
            prev = one ? 1.0 : -1.0;
            if (one) {
                byte |= static_cast<uint8_t>(1u << (msbFirst ? (7u - bit) : bit));
            }
        }
        out[b] = byte;
    }
    return out;
}

} // namespace quantap::native_test
