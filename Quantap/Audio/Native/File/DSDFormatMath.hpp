#pragma once

#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <array>
#include <arm_neon.h>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace quantap::file {

inline constexpr uint8_t kDSDSilenceByte = 0x69u;
inline constexpr uint8_t kDSDSilenceByteRev = 0x96u;

inline double besselI0(double x) {
    const double t = 0.25 * x * x;
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 200; ++k) {
        const double kd = static_cast<double>(k);
        term *= t / (kd * kd);
        sum += term;
        if (term <= sum * 1e-16) {
            break;
        }
    }
    return sum;
}

inline uint8_t reverseDSDBits(uint8_t b) {
    static const std::array<uint8_t, 256> kTable = [] {
        std::array<uint8_t, 256> t{};
        for (size_t i = 0; i < 256; ++i) {
            uint8_t v = static_cast<uint8_t>(i);
            uint8_t r = 0;
            for (int bit = 0; bit < 8; ++bit) {
                r = static_cast<uint8_t>((r << 1u) | (v & 1u));
                v = static_cast<uint8_t>(v >> 1u);
            }
            t[i] = r;
        }
        return t;
    }();
    return kTable[b];
}

inline void reverseDSDBitsBlock(uint8_t* dst, const uint8_t* src, size_t count) {
    size_t i = 0;
    for (; i + 16u <= count; i += 16u) {
        vst1q_u8(dst + i, vrbitq_u8(vld1q_u8(src + i)));
    }
    for (; i < count; ++i) {
        dst[i] = reverseDSDBits(src[i]);
    }
}

inline uint32_t dsdDecimationRatio(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
    case 3072000u:
    case 5644800u:
    case 6144000u:
        return 16u;
    case 11289600u:
    case 12288000u:
        return 32u;
    case 22579200u:
    case 24576000u:
        return 64u;
    default:
        return 0u;
    }
}

inline uint32_t dsdDoPCarrierRate(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
        return 176400u;
    case 3072000u:
        return 192000u;
    case 5644800u:
        return 352800u;
    case 6144000u:
        return 384000u;
    case 11289600u:
        return 705600u;
    case 12288000u:
        return 768000u;
    default:
        return 0u;
    }
}

inline const char* dsdCodecName(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
    case 3072000u:
        return "DSD64";
    case 5644800u:
    case 6144000u:
        return "DSD128";
    case 11289600u:
    case 12288000u:
        return "DSD256";
    case 22579200u:
    case 24576000u:
        return "DSD512";
    default:
        return "";
    }
}

/// Packs two MSB-first DSD bytes into a DoP 1.1 left-justified 24-bit word inside int32_t.
inline int32_t packDoP11Sample(uint8_t firstByte, uint8_t secondByte, bool markerToggle) {
    const uint32_t marker = markerToggle ? 0xFAu : 0x05u;
    const uint32_t word = (marker << 24u) |
                          (static_cast<uint32_t>(firstByte) << 16u) |
                          (static_cast<uint32_t>(secondByte) << 8u);
    return static_cast<int32_t>(word);
}

inline int32_t floatToLeftJustifiedS24(double sample) {
    const double clamped = std::clamp(sample, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt24MaxD);
    const int32_t s24 = static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt24Min), static_cast<int64_t>(quantap::pcm::kInt24Max)));
    return static_cast<int32_t>(static_cast<uint32_t>(s24) << 8u);
}

inline int32_t quantizeToLeftJustifiedS24(double sample, quantap::HPTPDF& dither, int channel) {
    constexpr double kInvS24Max = 1.0 / quantap::pcm::kInt24MaxD;
    const double d = dither.next(channel) * kInvS24Max;
    const double clamped = std::clamp(sample + d, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt24MaxD);
    const int32_t s24 = static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt24Min), static_cast<int64_t>(quantap::pcm::kInt24Max)));
    return static_cast<int32_t>(static_cast<uint32_t>(s24) << 8u);
}

inline int32_t quantizeToS32(double sample) {
    const double clamped = std::clamp(sample, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt32MaxD);
    return static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt32Min), static_cast<int64_t>(quantap::pcm::kInt32Max)));
}

inline int32_t decodeDSDLowPassHz(int32_t encodedLowPassHz, bool& outMinimumPhase) {
    if (encodedLowPassHz == -1) {
        outMinimumPhase = true;
        return 0;
    }
    if (encodedLowPassHz < -1) {
        outMinimumPhase = true;
        return -encodedLowPassHz;
    }
    outMinimumPhase = false;
    return encodedLowPassHz;
}

inline double resolveDSDCutoffHz(double pcmRate, int32_t lowPassHz) {
    bool unusedMinPhase = false;
    const int32_t effectiveLP = decodeDSDLowPassHz(lowPassHz, unusedMinPhase);
    if (effectiveLP <= 0) {
        return pcmRate > 250000.0 ? 45000.0 : 32000.0;
    }
    const double upper = std::max(20000.0, pcmRate * 0.42);
    return std::clamp(static_cast<double>(effectiveLP), 20000.0, upper);
}

inline double resolveDSDLinearGain(int32_t gainDb) {
    const int32_t clamped = std::clamp<int32_t>(gainDb, 0, 6);
    if (clamped == 0) {
        return 1.0;
    }
    return std::pow(10.0, static_cast<double>(clamped) / 20.0);
}

} // namespace quantap::file
