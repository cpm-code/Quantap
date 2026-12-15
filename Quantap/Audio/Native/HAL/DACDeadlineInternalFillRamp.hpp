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

inline void note4(int32x4_t w, int32x4_t& acc) {
    acc = vmaxq_s32(acc, vqabsq_s32(w));
}

inline void storeWords(int32x4_t w, int32_t* out) {
    vst1q_s32(out, w);
}

inline bool loadStereo4(const uint8_t* packed, int frame, int pipeBPS, int32_t* left, int32_t* right, int32x4_t& accL, int32x4_t& accR) {
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        const int16x4x2_t z = vld2_s16(src + frame * 2);
        const int32x4_t l = vmovl_s16(z.val[0]);
        const int32x4_t r = vmovl_s16(z.val[1]);
        note4(l, accL);
        note4(r, accR);
        storeWords(l, left);
        storeWords(r, right);
        return true;
    }
    if (pipeBPS == 3) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + frame * 6);
        note4(z.left, accL);
        note4(z.right, accR);
        storeWords(z.left, left);
        storeWords(z.right, right);
        return true;
    }
    if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        const int32x4x2_t z = vld2q_s32(src + frame * 2);
        note4(z.val[0], accL);
        note4(z.val[1], accR);
        storeWords(z.val[0], left);
        storeWords(z.val[1], right);
        return true;
    }
    return false;
}

inline bool loadMono4(const uint8_t* packed, int frame, int pipeBPS, int32_t* words, int32x4_t& acc) {
    int32x4_t w;
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        w = vmovl_s16(vld1_s16(src + frame));
    } else if (pipeBPS == 3) {
        w = loadPlanarInt24x4(packed + frame * 3);
    } else if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        w = vld1q_s32(src + frame);
    } else {
        return false;
    }
    note4(w, acc);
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

template <typename Store4, typename Store1>
inline void rampStereo(
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR,
    Store4 store4,
    Store1 store1) {
    if (got <= 0) return;
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t lw[4];
        alignas(16) int32_t rw[4];
        if (!loadStereo4(packed, i, pipeBPS, lw, rw, accL, accR)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        store4(lw, rw, s, i);
    }
    peakL = std::max(peakL, vmaxvq_s32(accL));
    peakR = std::max(peakR, vmaxvq_s32(accR));
    for (; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double s = gainScale(from, to, n, i, inv);
        store1(i, (float)((double)l * s), (float)((double)r * s));
    }
}

template <typename Store4, typename Store1>
inline void rampMono(
    const uint8_t* packed,
    int got,
    int n,
    int pipeBPS,
    double from,
    double to,
    double inv,
    int32_t& peakL,
    int32_t& peakR,
    Store4 store4,
    Store1 store1) {
    if (got <= 0) return;
    int32x4_t acc = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        alignas(16) int32_t w[4];
        if (!loadMono4(packed, i, pipeBPS, w, acc)) break;
        double s[4];
        scales4(from, to, n, i, inv, s);
        store4(w, s, i);
    }
    const int32_t monoPeak = vmaxvq_s32(acc);
    peakL = std::max(peakL, monoPeak);
    peakR = std::max(peakR, monoPeak);
    for (; i < got; i++) {
        const int32_t w = sampleWord(packed + i * pipeBPS, 0, 0, pipeBPS);
        peakL = std::max(peakL, magnitude(w));
        peakR = std::max(peakR, magnitude(w));
        const double s = gainScale(from, to, n, i, inv);
        store1(i, (float)((double)w * s));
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
    rampStereo(
        packed, got, n, pipeBPS, from, to, inv, peakL, peakR,
        [&](const int32_t* lw, const int32_t* rw, const double* s, int i) {
            storePlanar4(left, right, lw, rw, s, i);
        },
        [&](int i, float yl, float yr) {
            left[i] = yl;
            right[i] = yr;
        });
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
    rampStereo(
        packed, got, n, pipeBPS, from, to, inv, peakL, peakR,
        [&](const int32_t* lw, const int32_t* rw, const double* s, int i) {
            storeInterleavedStereo4(dest, lw, rw, s, i);
        },
        [&](int i, float yl, float yr) {
            dest[i * 2] = yl;
            dest[i * 2 + 1] = yr;
        });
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
    rampMono(
        packed, got, n, pipeBPS, from, to, inv, peakL, peakR,
        [&](const int32_t* w, const double* s, int i) {
            storeMonoPlanar4(left, right, w, s, i);
        },
        [&](int i, float y) {
            left[i] = y;
            right[i] = y;
        });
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
    rampMono(
        packed, got, n, pipeBPS, from, to, inv, peakL, peakR,
        [&](const int32_t* w, const double* s, int i) {
            storeMonoInterleaved4(dest, outCh, w, s, i);
        },
        [&](int i, float y) {
            if (outCh == 1) {
                dest[i] = y;
            } else {
                dest[i * 2] = y;
                dest[i * 2 + 1] = y;
            }
        });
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
        int32x4_t accL = vdupq_n_s32(0);
        int32x4_t accR = vdupq_n_s32(0);
        for (; i + 4 <= got; i += 4) {
            alignas(16) int32_t lw[4];
            alignas(16) int32_t rw[4];
            if (!loadStereo4(packed, i, pipeBPS, lw, rw, accL, accR)) break;
            double s[4];
            scales4(from, to, n, i, inv, s);
            storeInterleavedWide4(dest, outCh, lw, rw, s, i);
        }
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
    } else if (packedCh == 1) {
        int32x4_t acc = vdupq_n_s32(0);
        for (; i + 4 <= got; i += 4) {
            alignas(16) int32_t w[4];
            if (!loadMono4(packed, i, pipeBPS, w, acc)) break;
            double s[4];
            scales4(from, to, n, i, inv, s);
            storeInterleavedWide4(dest, outCh, w, w, s, i);
        }
        const int32_t monoPeak = vmaxvq_s32(acc);
        peakL = std::max(peakL, monoPeak);
        peakR = std::max(peakR, monoPeak);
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
