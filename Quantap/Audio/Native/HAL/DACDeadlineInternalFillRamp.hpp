#pragma once

#include "DACDeadlineInternal.hpp"
#include "QuantapStereoInt24.hpp"

#include <arm_neon.h>

namespace fill_float_ramp {

/// `(float)((double)word * scale)` for two different per-sample scales.
inline float32x2_t scalePair(int32_t a, int32_t b, double s0, double s1) {
    alignas(8) int32_t pair[2] = {a, b};
    float64x2_t d = vcvtq_f64_s64(vmovl_s32(vld1_s32(pair)));
    alignas(16) double scale[2] = {s0, s1};
    d = vmulq_f64(d, vld1q_f64(scale));
    return vcvt_f32_f64(d);
}

inline double gainScale(double from, double to, int n, int i, double inv) {
    return gainAt(from, to, n, i) * inv;
}

/// Four contiguous little-endian int24 words. Copies 12 bytes, then sign-extends.
inline int32x4_t loadMonoInt24x4(const uint8_t* s) {
    alignas(16) uint8_t tmp[16] = {};
    std::memcpy(tmp, s, 12);
    alignas(16) constexpr uint8_t idx[16] = {
        0, 1, 2, 0xFF, 3, 4, 5, 0xFF, 6, 7, 8, 0xFF, 9, 10, 11, 0xFF};
    const int32x4_t w = vreinterpretq_s32_u8(vqtbl1q_u8(vld1q_u8(tmp), vld1q_u8(idx)));
    return vshrq_n_s32(vshlq_n_s32(w, 8), 8);
}

inline void note4(int32x4_t w, int32_t& peak) {
    peak = std::max(peak, absPeakS32x4(w));
}

inline void storeWords(int32x4_t w, int32_t* out) {
    vst1q_s32(out, w);
}

inline bool loadStereo4(const uint8_t* packed, int frame, int pipeBPS, int32_t* left, int32_t* right, int32_t& peakL, int32_t& peakR) {
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        const int16x4x2_t z = vld2_s16(src + frame * 2);
        const int32x4_t l = vmovl_s16(z.val[0]);
        const int32x4_t r = vmovl_s16(z.val[1]);
        note4(l, peakL);
        note4(r, peakR);
        storeWords(l, left);
        storeWords(r, right);
        return true;
    }
    if (pipeBPS == 3) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + frame * 6);
        note4(z.left, peakL);
        note4(z.right, peakR);
        storeWords(z.left, left);
        storeWords(z.right, right);
        return true;
    }
    if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        const int32x4x2_t z = vld2q_s32(src + frame * 2);
        note4(z.val[0], peakL);
        note4(z.val[1], peakR);
        storeWords(z.val[0], left);
        storeWords(z.val[1], right);
        return true;
    }
    return false;
}

inline bool loadMono4(const uint8_t* packed, int frame, int pipeBPS, int32_t* words, int32_t& peakL, int32_t& peakR) {
    int32x4_t w;
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        w = vmovl_s16(vld1_s16(src + frame));
    } else if (pipeBPS == 3) {
        w = loadMonoInt24x4(packed + frame * 3);
    } else if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        w = vld1q_s32(src + frame);
    } else {
        return false;
    }
    note4(w, peakL);
    note4(w, peakR);
    storeWords(w, words);
    return true;
}

inline void scales4(double from, double to, int n, int i, double inv, double* s) {
    s[0] = gainScale(from, to, n, i, inv);
    s[1] = gainScale(from, to, n, i + 1, inv);
    s[2] = gainScale(from, to, n, i + 2, inv);
    s[3] = gainScale(from, to, n, i + 3, inv);
}

inline void storePlanar4(float* left, float* right, const int32_t* lw, const int32_t* rw, const double* s, int i) {
    vst1_f32(left + i, scalePair(lw[0], lw[1], s[0], s[1]));
    vst1_f32(left + i + 2, scalePair(lw[2], lw[3], s[2], s[3]));
    vst1_f32(right + i, scalePair(rw[0], rw[1], s[0], s[1]));
    vst1_f32(right + i + 2, scalePair(rw[2], rw[3], s[2], s[3]));
}

inline void storeInterleavedStereo4(float* dest, const int32_t* lw, const int32_t* rw, const double* s, int i) {
    vst1_f32(dest + i * 2, scalePair(lw[0], rw[0], s[0], s[0]));
    vst1_f32(dest + i * 2 + 2, scalePair(lw[1], rw[1], s[1], s[1]));
    vst1_f32(dest + i * 2 + 4, scalePair(lw[2], rw[2], s[2], s[2]));
    vst1_f32(dest + i * 2 + 6, scalePair(lw[3], rw[3], s[3], s[3]));
}

inline void storeMonoPlanar4(float* left, float* right, const int32_t* w, const double* s, int i) {
    const float32x2_t a = scalePair(w[0], w[1], s[0], s[1]);
    const float32x2_t b = scalePair(w[2], w[3], s[2], s[3]);
    vst1_f32(left + i, a);
    vst1_f32(left + i + 2, b);
    vst1_f32(right + i, a);
    vst1_f32(right + i + 2, b);
}

inline void storeMonoInterleaved4(float* dest, int outCh, const int32_t* w, const double* s, int i) {
    if (outCh == 1) {
        vst1_f32(dest + i, scalePair(w[0], w[1], s[0], s[1]));
        vst1_f32(dest + i + 2, scalePair(w[2], w[3], s[2], s[3]));
        return;
    }
    for (int k = 0; k < 4; k++) {
        vst1_f32(dest + (i + k) * 2, scalePair(w[k], w[k], s[k], s[k]));
    }
}

inline void rampPlanarStereo(
    float* left,
    float* right,
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR) {
    if (got <= 0) return;
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t lw[4];
        alignas(16) int32_t rw[4];
        if (!loadStereo4(packed, i, pipeBPS, lw, rw, peakL, peakR)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        storePlanar4(left, right, lw, rw, s, i);
    }
    for (; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double s = gainScale(from, to, n, i, inv);
        left[i] = (float)((double)l * s);
        right[i] = (float)((double)r * s);
    }
}

inline void rampInterleavedStereo(
    float* dest,
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR) {
    if (got <= 0) return;
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t lw[4];
        alignas(16) int32_t rw[4];
        if (!loadStereo4(packed, i, pipeBPS, lw, rw, peakL, peakR)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        storeInterleavedStereo4(dest, lw, rw, s, i);
    }
    for (; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double s = gainScale(from, to, n, i, inv);
        dest[i * 2] = (float)((double)l * s);
        dest[i * 2 + 1] = (float)((double)r * s);
    }
}

inline void rampPlanarMono(
    float* left,
    float* right,
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR) {
    if (got <= 0) return;
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t w[4];
        if (!loadMono4(packed, i, pipeBPS, w, peakL, peakR)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        storeMonoPlanar4(left, right, w, s, i);
    }
    for (; i < got; i++) {
        const int32_t w = sampleWord(packed + i * pipeBPS, 0, 0, pipeBPS);
        peakL = std::max(peakL, magnitude(w));
        peakR = std::max(peakR, magnitude(w));
        const double s = gainScale(from, to, n, i, inv);
        const float y = (float)((double)w * s);
        left[i] = y;
        right[i] = y;
    }
}

inline void rampInterleavedMono(
    float* dest,
    int outCh,
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR) {
    if (got <= 0) return;
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t w[4];
        if (!loadMono4(packed, i, pipeBPS, w, peakL, peakR)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        storeMonoInterleaved4(dest, outCh, w, s, i);
    }
    for (; i < got; i++) {
        const int32_t w = sampleWord(packed + i * pipeBPS, 0, 0, pipeBPS);
        peakL = std::max(peakL, magnitude(w));
        peakR = std::max(peakR, magnitude(w));
        const double s = gainScale(from, to, n, i, inv);
        const float y = (float)((double)w * s);
        if (outCh == 1) {
            dest[i] = y;
        } else {
            dest[i * 2] = y;
            dest[i * 2 + 1] = y;
        }
    }
}

inline void storeInterleavedWide4(float* dest, int outCh, const int32_t* lw, const int32_t* rw, const double* s, int i) {
    for (int k = 0; k < 4; k++) {
        float* frame = dest + (i + k) * outCh;
        vst1_f32(frame, scalePair(lw[k], rw[k], s[k], s[k]));
        for (int c = 2; c < outCh; c++) frame[c] = 0.0f;
    }
}

inline void rampInterleavedWide(
    float* dest,
    int outCh,
    int packedCh,
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR) {
    if (got <= 0 || outCh < 2) return;
    int i = 0;
    if (packedCh == 2) {
        for (; i + 4 <= got; i += 4) {
            alignas(16) int32_t lw[4];
            alignas(16) int32_t rw[4];
            if (!loadStereo4(packed, i, pipeBPS, lw, rw, peakL, peakR)) break;
            double s[4];
            scales4(from, to, n, i, inv, s);
            storeInterleavedWide4(dest, outCh, lw, rw, s, i);
        }
    } else if (packedCh == 1) {
        for (; i + 4 <= got; i += 4) {
            alignas(16) int32_t w[4];
            if (!loadMono4(packed, i, pipeBPS, w, peakL, peakR)) break;
            double s[4];
            scales4(from, to, n, i, inv, s);
            storeInterleavedWide4(dest, outCh, w, w, s, i);
        }
    }
    for (; i < got; i++) {
        const int32_t l = packedCh > 1 ? sampleWord(packed, i, 0, pipeBPS)
                                       : sampleWord(packed + i * pipeBPS, 0, 0, pipeBPS);
        const int32_t r = packedCh > 1 ? sampleWord(packed, i, 1, pipeBPS) : l;
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double g = gainScale(from, to, n, i, inv);
        float* frame = dest + i * outCh;
        frame[0] = (float)((double)l * g);
        frame[1] = (float)((double)r * g);
        for (int c = 2; c < outCh; c++) frame[c] = 0.0f;
    }
}

} // namespace fill_float_ramp
