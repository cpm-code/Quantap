#pragma once

#include "DACDeadlineInternal.hpp"
#include "QuantapStereoInt24.hpp"

#include <arm_neon.h>

namespace fill_float_ramp {

struct PanSpan {
    double startL = 1.0;
    double endL = 1.0;
    double startR = 1.0;
    double endR = 1.0;
};

inline float64x2_t rampGainPair(
    float64x2_t vFrom,
    float64x2_t vToClamped,
    float64x2_t vSpan,
    float64x2_t vInvN,
    float64x2_t vN,
    float64x2_t vStep) QUANTAP_RT {
    const float64x2_t t = vmulq_f64(vStep, vInvN);
    const float64x2_t g = vmaxq_f64(vfmaq_f64(vFrom, vSpan, t), vdupq_n_f64(0.0));
    return vbslq_f64(vcgeq_f64(vStep, vN), vToClamped, g);
}

inline float32x4_t scaleS32x4PairF64(int32x4_t w, float64x2_t sLo, float64x2_t sHi) QUANTAP_RT {
    const float64x2_t lo = vmulq_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(w))), sLo);
    const float64x2_t hi = vmulq_f64(vcvtq_f64_s64(vmovl_high_s32(w)), sHi);
    return vcombine_f32(vcvt_f32_f64(lo), vcvt_f32_f64(hi));
}

inline void note4(int32x4_t w, int32x4_t& acc) QUANTAP_RT {
    acc = vmaxq_s32(acc, vqabsq_s32(w));
}

inline bool loadStereo4(
    const uint8_t* packed,
    int frame,
    int pipeBPS,
    int32x4_t& outL,
    int32x4_t& outR,
    int32x4_t& accL,
    int32x4_t& accR) QUANTAP_RT {
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        const int16x4x2_t z = vld2_s16(src + frame * 2);
        outL = vmovl_s16(z.val[0]);
        outR = vmovl_s16(z.val[1]);
        note4(outL, accL);
        note4(outR, accR);
        return true;
    }
    if (pipeBPS == 3) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + frame * 6);
        outL = z.left;
        outR = z.right;
        note4(outL, accL);
        note4(outR, accR);
        return true;
    }
    if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        const int32x4x2_t z = vld2q_s32(src + frame * 2);
        outL = z.val[0];
        outR = z.val[1];
        note4(outL, accL);
        note4(outR, accR);
        return true;
    }
    return false;
}

inline bool loadMono4(
    const uint8_t* packed,
    int frame,
    int pipeBPS,
    int32x4_t& outW,
    int32x4_t& acc) QUANTAP_RT {
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        outW = vmovl_s16(vld1_s16(src + frame));
    } else if (pipeBPS == 3) {
        outW = loadPlanarInt24x4(packed + frame * 3);
    } else if (pipeBPS == 4) {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        outW = vld1q_s32(src + frame);
    } else {
        return false;
    }
    note4(outW, acc);
    return true;
}

inline void storeInterleavedWide4(float* dest, int outCh, float32x4_t fl, float32x4_t fr, int i) QUANTAP_RT {
    const float32x4_t p01 = vzip1q_f32(fl, fr);
    const float32x4_t p23 = vzip2q_f32(fl, fr);
    float* f0 = dest + i * outCh;
    vst1_f32(f0, vget_low_f32(p01));
    for (int c = 2; c < outCh; c++) f0[c] = 0.0f;
    float* f1 = f0 + outCh;
    vst1_f32(f1, vget_high_f32(p01));
    for (int c = 2; c < outCh; c++) f1[c] = 0.0f;
    float* f2 = f1 + outCh;
    vst1_f32(f2, vget_low_f32(p23));
    for (int c = 2; c < outCh; c++) f2[c] = 0.0f;
    float* f3 = f2 + outCh;
    vst1_f32(f3, vget_high_f32(p23));
    for (int c = 2; c < outCh; c++) f3[c] = 0.0f;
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR,
    Store4 store4,
    Store1 store1) QUANTAP_RT {
    if (got <= 0) return;
    const double nD = static_cast<double>(std::max(n, 1));
    const float64x2_t vN = vdupq_n_f64(nD);
    const float64x2_t vInvN = vdupq_n_f64(1.0 / nD);
    const float64x2_t vFrom = vdupq_n_f64(from);
    const float64x2_t vToClamped = vdupq_n_f64(std::max(to, 0.0));
    const float64x2_t vSpan = vdupq_n_f64(to - from);
    const float64x2_t vInv = vdupq_n_f64(inv);
    const bool panRamping = pan.startL != pan.endL || pan.startR != pan.endR;
    const float64x2_t vInvL = vdupq_n_f64(inv * pan.endL);
    const float64x2_t vInvR = vdupq_n_f64(inv * pan.endR);
    const float64x2_t vPanFromL = vdupq_n_f64(pan.startL);
    const float64x2_t vPanToL = vdupq_n_f64(std::max(pan.endL, 0.0));
    const float64x2_t vPanSpanL = vdupq_n_f64(pan.endL - pan.startL);
    const float64x2_t vPanFromR = vdupq_n_f64(pan.startR);
    const float64x2_t vPanToR = vdupq_n_f64(std::max(pan.endR, 0.0));
    const float64x2_t vPanSpanR = vdupq_n_f64(pan.endR - pan.startR);
    const float64x2_t vFour = vdupq_n_f64(4.0);
    float64x2_t vStep0{1.0, 2.0};
    float64x2_t vStep1{3.0, 4.0};

    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        int32x4_t lw{};
        int32x4_t rw{};
        if (!loadStereo4(packed, i, pipeBPS, lw, rw, accL, accR)) break;
        const float64x2_t g0 = rampGainPair(vFrom, vToClamped, vSpan, vInvN, vN, vStep0);
        const float64x2_t g1 = rampGainPair(vFrom, vToClamped, vSpan, vInvN, vN, vStep1);
        float64x2_t sL0;
        float64x2_t sL1;
        float64x2_t sR0;
        float64x2_t sR1;
        if (panRamping) {
            const float64x2_t gi0 = vmulq_f64(g0, vInv);
            const float64x2_t gi1 = vmulq_f64(g1, vInv);
            sL0 = vmulq_f64(gi0, rampGainPair(vPanFromL, vPanToL, vPanSpanL, vInvN, vN, vStep0));
            sL1 = vmulq_f64(gi1, rampGainPair(vPanFromL, vPanToL, vPanSpanL, vInvN, vN, vStep1));
            sR0 = vmulq_f64(gi0, rampGainPair(vPanFromR, vPanToR, vPanSpanR, vInvN, vN, vStep0));
            sR1 = vmulq_f64(gi1, rampGainPair(vPanFromR, vPanToR, vPanSpanR, vInvN, vN, vStep1));
        } else {
            sL0 = vmulq_f64(g0, vInvL);
            sL1 = vmulq_f64(g1, vInvL);
            sR0 = vmulq_f64(g0, vInvR);
            sR1 = vmulq_f64(g1, vInvR);
        }
        store4(scaleS32x4PairF64(lw, sL0, sL1), scaleS32x4PairF64(rw, sR0, sR1), i);
        vStep0 = vaddq_f64(vStep0, vFour);
        vStep1 = vaddq_f64(vStep1, vFour);
    }
    if (i > 0) {
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
    }
    for (; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double g = gainAt(from, to, n, i) * inv;
        const double pL = panRamping ? gainAt(pan.startL, pan.endL, n, i) : pan.endL;
        const double pR = panRamping ? gainAt(pan.startR, pan.endR, n, i) : pan.endR;
        store1(i, (float)((double)l * (g * pL)), (float)((double)r * (g * pR)));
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR,
    Store4 store4,
    Store1 store1) QUANTAP_RT {
    if (got <= 0) return;
    const double nD = static_cast<double>(std::max(n, 1));
    const float64x2_t vN = vdupq_n_f64(nD);
    const float64x2_t vInvN = vdupq_n_f64(1.0 / nD);
    const float64x2_t vFrom = vdupq_n_f64(from);
    const float64x2_t vToClamped = vdupq_n_f64(std::max(to, 0.0));
    const float64x2_t vSpan = vdupq_n_f64(to - from);
    const float64x2_t vInv = vdupq_n_f64(inv);
    const bool panRamping = pan.startL != pan.endL || pan.startR != pan.endR;
    const bool samePan = !panRamping && pan.endL == pan.endR;
    const float64x2_t vInvL = vdupq_n_f64(inv * pan.endL);
    const float64x2_t vInvR = vdupq_n_f64(inv * pan.endR);
    const float64x2_t vPanFromL = vdupq_n_f64(pan.startL);
    const float64x2_t vPanToL = vdupq_n_f64(std::max(pan.endL, 0.0));
    const float64x2_t vPanSpanL = vdupq_n_f64(pan.endL - pan.startL);
    const float64x2_t vPanFromR = vdupq_n_f64(pan.startR);
    const float64x2_t vPanToR = vdupq_n_f64(std::max(pan.endR, 0.0));
    const float64x2_t vPanSpanR = vdupq_n_f64(pan.endR - pan.startR);
    const float64x2_t vFour = vdupq_n_f64(4.0);
    float64x2_t vStep0{1.0, 2.0};
    float64x2_t vStep1{3.0, 4.0};

    int32x4_t acc = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        int32x4_t w{};
        if (!loadMono4(packed, i, pipeBPS, w, acc)) break;
        const float64x2_t g0 = rampGainPair(vFrom, vToClamped, vSpan, vInvN, vN, vStep0);
        const float64x2_t g1 = rampGainPair(vFrom, vToClamped, vSpan, vInvN, vN, vStep1);
        float32x4_t fl;
        float32x4_t fr;
        if (samePan) {
            fl = scaleS32x4PairF64(w, vmulq_f64(g0, vInvL), vmulq_f64(g1, vInvL));
            fr = fl;
        } else if (panRamping) {
            const float64x2_t gi0 = vmulq_f64(g0, vInv);
            const float64x2_t gi1 = vmulq_f64(g1, vInv);
            fl = scaleS32x4PairF64(
                w,
                vmulq_f64(gi0, rampGainPair(vPanFromL, vPanToL, vPanSpanL, vInvN, vN, vStep0)),
                vmulq_f64(gi1, rampGainPair(vPanFromL, vPanToL, vPanSpanL, vInvN, vN, vStep1)));
            fr = scaleS32x4PairF64(
                w,
                vmulq_f64(gi0, rampGainPair(vPanFromR, vPanToR, vPanSpanR, vInvN, vN, vStep0)),
                vmulq_f64(gi1, rampGainPair(vPanFromR, vPanToR, vPanSpanR, vInvN, vN, vStep1)));
        } else {
            fl = scaleS32x4PairF64(w, vmulq_f64(g0, vInvL), vmulq_f64(g1, vInvL));
            fr = scaleS32x4PairF64(w, vmulq_f64(g0, vInvR), vmulq_f64(g1, vInvR));
        }
        store4(fl, fr, i);
        vStep0 = vaddq_f64(vStep0, vFour);
        vStep1 = vaddq_f64(vStep1, vFour);
    }
    if (i > 0) {
        const int32_t monoPeak = vmaxvq_s32(acc);
        peakL = std::max(peakL, monoPeak);
        peakR = std::max(peakR, monoPeak);
    }
    for (; i < got; i++) {
        const int32_t w = sampleWord(packed + i * pipeBPS, 0, 0, pipeBPS);
        peakL = std::max(peakL, magnitude(w));
        peakR = std::max(peakR, magnitude(w));
        const double g = gainAt(from, to, n, i) * inv;
        const double pL = panRamping ? gainAt(pan.startL, pan.endL, n, i) : pan.endL;
        const double pR = panRamping ? gainAt(pan.startR, pan.endR, n, i) : pan.endR;
        store1(i, (float)((double)w * (g * pL)), (float)((double)w * (g * pR)));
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    rampStereo(
        packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
        [&](float32x4_t fl, float32x4_t fr, int i) {
            vst1q_f32(left + i, fl);
            vst1q_f32(right + i, fr);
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    rampStereo(
        packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
        [&](float32x4_t fl, float32x4_t fr, int i) {
            const float32x4x2_t z = {{fl, fr}};
            vst2q_f32(dest + i * 2, z);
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    rampMono(
        packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
        [&](float32x4_t fl, float32x4_t fr, int i) {
            vst1q_f32(left + i, fl);
            vst1q_f32(right + i, fr);
        },
        [&](int i, float yl, float yr) {
            left[i] = yl;
            right[i] = yr;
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    rampMono(
        packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
        [&](float32x4_t fl, float32x4_t fr, int i) {
            if (outCh == 1) {
                vst1q_f32(dest + i, fl);
            } else {
                const float32x4x2_t z = {{fl, fr}};
                vst2q_f32(dest + i * 2, z);
            }
        },
        [&](int i, float yl, float yr) {
            if (outCh == 1) {
                dest[i] = yl;
            } else {
                dest[i * 2] = yl;
                dest[i * 2 + 1] = yr;
            }
        });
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
    const PanSpan& pan,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    if (got <= 0 || outCh < 2) return;
    auto storeWide1 = [&](int k, float fl, float fr) {
        float* frame = dest + k * outCh;
        frame[0] = fl;
        frame[1] = fr;
        for (int c = 2; c < outCh; c++) frame[c] = 0.0f;
    };
    if (packedCh == 2) {
        rampStereo(
            packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
            [&](float32x4_t fl, float32x4_t fr, int k) { storeInterleavedWide4(dest, outCh, fl, fr, k); },
            storeWide1);
        return;
    }
    if (packedCh == 1) {
        rampMono(
            packed, got, n, pipeBPS, from, to, inv, pan, peakL, peakR,
            [&](float32x4_t fl, float32x4_t fr, int k) { storeInterleavedWide4(dest, outCh, fl, fr, k); },
            storeWide1);
        return;
    }
    const bool panRamping = pan.startL != pan.endL || pan.startR != pan.endR;
    for (int i = 0; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double g = gainAt(from, to, n, i) * inv;
        const double pL = panRamping ? gainAt(pan.startL, pan.endL, n, i) : pan.endL;
        const double pR = panRamping ? gainAt(pan.startR, pan.endR, n, i) : pan.endR;
        storeWide1(i, (float)((double)l * (g * pL)), (float)((double)r * (g * pR)));
    }
}

} // namespace fill_float_ramp
