#pragma once

#include "DSPQuantizer.h"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace dsp_native_test {

constexpr uint32_t kQuantizerSeed = 0x12345678u;
constexpr double kScale24 = 8388608.0;
constexpr double kScale32 = 2147483648.0;

inline std::vector<uint8_t> bytesFromHex(const char* hex) {
    std::vector<uint8_t> out;
    const size_t n = std::strlen(hex);
    for (size_t i = 0; i + 1 < n; i += 2) {
        const char pair[3] = {hex[i], hex[i + 1], '\0'};
        out.push_back((uint8_t)std::strtoul(pair, nullptr, 16));
    }
    return out;
}

inline void packStereo(
    QuantapDitherMode mode,
    bool wide,
    const std::vector<double>& left,
    const std::vector<double>& right,
    std::vector<uint8_t>& dest,
    float* peakL,
    float* peakR) {
    QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(kQuantizerSeed);
    const int frames = (int)left.size();
    const int stride = wide ? 8 : 6;
    dest.assign((size_t)frames * stride, 0);
    quantap_dsp_quantizer_state_set_dither(q, mode);
    if (wide) {
        quantap_dsp_quantizer_state_pack_stereo32(q, left.data(), right.data(), frames, dest.data(), peakL, peakR);
    } else {
        quantap_dsp_quantizer_state_pack_stereo24(q, left.data(), right.data(), frames, dest.data(), peakL, peakR);
    }
    quantap_dsp_quantizer_state_destroy(q);
}

inline void expectPackedBytesEqual(const std::vector<uint8_t>& actual, const std::vector<uint8_t>& expected) {
    if (actual.size() != expected.size()) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QUANTAP_NATIVE_EXPECT(std::memcmp(actual.data(), expected.data(), actual.size()) == 0);
}

inline void assertStoredCode(
    const uint8_t* bytes,
    int frame,
    int channel,
    int32_t code,
    int bits) {
    const int bpp = bits >= 32 ? 4 : 3;
    uint8_t want[4] = {};
    quantap_synthetic_store_packed(code, bits, want);
    const int off = (frame * 2 + channel) * bpp;
    QUANTAP_NATIVE_EXPECT(std::memcmp(bytes + off, want, bpp) == 0);
}

} // namespace dsp_native_test
