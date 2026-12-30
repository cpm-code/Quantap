#pragma once

#include "DACDeadlineInternal.hpp"
#include "QuantapStereoInt24.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstdint>

namespace fill_soft_vol {

inline void load4Stereo(const uint8_t* packed, int frame, int pipeBPS, int32x4_t& outL, int32x4_t& outR) {
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed + frame * 4);
        const int16x4x2_t z = vld2_s16(src);
        outL = vmovl_s16(z.val[0]);
        outR = vmovl_s16(z.val[1]);
    } else if (pipeBPS == 3) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + frame * 6);
        outL = z.left;
        outR = z.right;
    } else {
        const auto* src = reinterpret_cast<const int32_t*>(packed + frame * 8);
        const int32x4x2_t z = vld2q_s32(src);
        outL = z.val[0];
        outR = z.val[1];
    }
}

inline int32x4_t quantizeAndShift4(
    int32x4_t samples,
    float64x2_t scaleLo,
    float64x2_t scaleHi,
    float64x2_t ditherLo,
    float64x2_t ditherHi,
    float64x2_t minV,
    float64x2_t maxV,
    int32x4_t vShift) {
    const float64x2_t sLo = vcvtq_f64_s64(vmovl_s32(vget_low_s32(samples)));
    const float64x2_t sHi = vcvtq_f64_s64(vmovl_high_s32(samples));
    const float64x2_t yLo = vrndaq_f64(vfmaq_f64(ditherLo, sLo, scaleLo));
    const float64x2_t yHi = vrndaq_f64(vfmaq_f64(ditherHi, sHi, scaleHi));
    const int64x2_t qLo = vcvtq_s64_f64(vminq_f64(vmaxq_f64(yLo, minV), maxV));
    const int64x2_t qHi = vcvtq_s64_f64(vminq_f64(vmaxq_f64(yHi, minV), maxV));
    const int32x4_t native = vcombine_s32(vmovn_s64(qLo), vmovn_s64(qHi));
    return vreinterpretq_s32_u32(vshlq_u32(vreinterpretq_u32_s32(native), vShift));
}

template <typename Store4, typename Store1>
inline bool softVolumeStereo(
    const uint8_t* packed,
    int got,
    int rampFrames,
    int pipeBPS,
    int containerBytes,
    const Grid& grid,
    double base,
    double from,
    double to,
    Dither& dither,
    int32_t& peakL,
    int32_t& peakR,
    Store4&& store4,
    Store1&& store1) {
    if (pipeBPS < 2 || pipeBPS > 4 || containerBytes < 2 || containerBytes > 4) {
        return false;
    }
    const bool panRamping = dither.panRamping;
    const bool constGain = (from == to) && !panRamping;
    const bool usePsycho16 = quantap::Psycho16Shaper::supportedFor(grid.bits, dither.sampleRate);
    const double panStartL = panRamping ? dither.panStartL : dither.panL;
    const double panEndL = dither.panL;
    const double panStartR = panRamping ? dither.panStartR : dither.panR;
    const double panEndR = dither.panR;
    const float64x2_t minV = vdupq_n_f64(grid.minV);
    const float64x2_t maxV = vdupq_n_f64(grid.maxV);
    const int32x4_t vShift = vdupq_n_s32(grid.shift);
    const double constScale = base * gainAt(from, to, rampFrames, 0);
    const float64x2_t vConstScaleL = vdupq_n_f64(constScale * panEndL);
    const float64x2_t vConstScaleR = vdupq_n_f64(constScale * panEndR);
    const double nD = static_cast<double>(std::max(rampFrames, 1));
    const float64x2_t vN = vdupq_n_f64(nD);
    const float64x2_t vInvN = vdupq_n_f64(1.0 / nD);
    const float64x2_t vFrom = vdupq_n_f64(from);
    const float64x2_t vToClamped = vdupq_n_f64(std::max(to, 0.0));
    const float64x2_t vSpan = vdupq_n_f64(to - from);
    const float64x2_t vBase = vdupq_n_f64(base);
    const float64x2_t vBaseL = vdupq_n_f64(base * panEndL);
    const float64x2_t vBaseR = vdupq_n_f64(base * panEndR);
    const float64x2_t vPanFromL = vdupq_n_f64(panStartL);
    const float64x2_t vPanToL = vdupq_n_f64(std::max(panEndL, 0.0));
    const float64x2_t vPanSpanL = vdupq_n_f64(panEndL - panStartL);
    const float64x2_t vPanFromR = vdupq_n_f64(panStartR);
    const float64x2_t vPanToR = vdupq_n_f64(std::max(panEndR, 0.0));
    const float64x2_t vPanSpanR = vdupq_n_f64(panEndR - panStartR);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const float64x2_t vFour = vdupq_n_f64(4.0);
    auto rampPair = [&](float64x2_t f, float64x2_t toC, float64x2_t sp, float64x2_t step) QUANTAP_RT {
        const float64x2_t g = vmaxq_f64(vfmaq_f64(f, sp, vmulq_f64(step, vInvN)), vZero);
        return vbslq_f64(vcgeq_f64(step, vN), toC, g);
    };
    float64x2_t vStep0{1.0, 2.0};
    float64x2_t vStep1{3.0, 4.0};

    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    if (usePsycho16) {
        const int reg = dither.ensureRegime(dither.sampleRate);
        float64x2_t err[9];
        dither.loadStereoState(err);
        const float64x2_t vConstLR{constScale * panEndL, constScale * panEndR};
        for (; i + 4 <= got; i += 4) {
            int32x4_t sL{};
            int32x4_t sR{};
            load4Stereo(packed, i, pipeBPS, sL, sR);
            accL = vmaxq_s32(accL, vqabsq_s32(sL));
            accR = vmaxq_s32(accR, vqabsq_s32(sR));

            const float64x2_t fL0 = vcvtq_f64_s64(vmovl_s32(vget_low_s32(sL)));
            const float64x2_t fL1 = vcvtq_f64_s64(vmovl_high_s32(sL));
            const float64x2_t fR0 = vcvtq_f64_s64(vmovl_s32(vget_low_s32(sR)));
            const float64x2_t fR1 = vcvtq_f64_s64(vmovl_high_s32(sR));

            // Transpose into 4 stereo {L, R} pairs so L and R Wannamaker taps run in parallel.
            float64x2_t p0 = vzip1q_f64(fL0, fR0);
            float64x2_t p1 = vzip2q_f64(fL0, fR0);
            float64x2_t p2 = vzip1q_f64(fL1, fR1);
            float64x2_t p3 = vzip2q_f64(fL1, fR1);
            if (constGain) {
                p0 = vmulq_f64(p0, vConstLR);
                p1 = vmulq_f64(p1, vConstLR);
                p2 = vmulq_f64(p2, vConstLR);
                p3 = vmulq_f64(p3, vConstLR);
            } else {
                const float64x2_t g0 = rampPair(vFrom, vToClamped, vSpan, vStep0);
                const float64x2_t g1 = rampPair(vFrom, vToClamped, vSpan, vStep1);
                float64x2_t scL0;
                float64x2_t scL1;
                float64x2_t scR0;
                float64x2_t scR1;
                if (panRamping) {
                    const float64x2_t gb0 = vmulq_f64(g0, vBase);
                    const float64x2_t gb1 = vmulq_f64(g1, vBase);
                    scL0 = vmulq_f64(gb0, rampPair(vPanFromL, vPanToL, vPanSpanL, vStep0));
                    scL1 = vmulq_f64(gb1, rampPair(vPanFromL, vPanToL, vPanSpanL, vStep1));
                    scR0 = vmulq_f64(gb0, rampPair(vPanFromR, vPanToR, vPanSpanR, vStep0));
                    scR1 = vmulq_f64(gb1, rampPair(vPanFromR, vPanToR, vPanSpanR, vStep1));
                } else {
                    scL0 = vmulq_f64(g0, vBaseL);
                    scL1 = vmulq_f64(g1, vBaseL);
                    scR0 = vmulq_f64(g0, vBaseR);
                    scR1 = vmulq_f64(g1, vBaseR);
                }
                p0 = vmulq_f64(p0, vzip1q_f64(scL0, scR0));
                p1 = vmulq_f64(p1, vzip2q_f64(scL0, scR0));
                p2 = vmulq_f64(p2, vzip1q_f64(scL1, scR1));
                p3 = vmulq_f64(p3, vzip2q_f64(scL1, scR1));
                vStep0 = vaddq_f64(vStep0, vFour);
                vStep1 = vaddq_f64(vStep1, vFour);
            }

            const float64x2_t q0 = quantap::Psycho16Shaper::stepStereoPairNeon(p0, reg, err, dither.state, minV, maxV);
            const float64x2_t q1 = quantap::Psycho16Shaper::stepStereoPairNeon(p1, reg, err, dither.state, minV, maxV);
            const float64x2_t q2 = quantap::Psycho16Shaper::stepStereoPairNeon(p2, reg, err, dither.state, minV, maxV);
            const float64x2_t q3 = quantap::Psycho16Shaper::stepStereoPairNeon(p3, reg, err, dither.state, minV, maxV);

            const int64x2_t oL0 = vcvtq_s64_f64(vuzp1q_f64(q0, q1));
            const int64x2_t oL1 = vcvtq_s64_f64(vuzp1q_f64(q2, q3));
            const int64x2_t oR0 = vcvtq_s64_f64(vuzp2q_f64(q0, q1));
            const int64x2_t oR1 = vcvtq_s64_f64(vuzp2q_f64(q2, q3));
            const int32x4_t natL = vcombine_s32(vmovn_s64(oL0), vmovn_s64(oL1));
            const int32x4_t natR = vcombine_s32(vmovn_s64(oR0), vmovn_s64(oR1));
            const int32x4_t outL = vreinterpretq_s32_u32(vshlq_u32(vreinterpretq_u32_s32(natL), vShift));
            const int32x4_t outR = vreinterpretq_s32_u32(vshlq_u32(vreinterpretq_u32_s32(natR), vShift));
            store4(i, outL, outR);
        }
        dither.storeStereoState(err);
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(accL));
            peakR = std::max(peakR, vmaxvq_s32(accR));
        }
    } else {
        for (; i + 4 <= got; i += 4) {
            int32x4_t sL{};
            int32x4_t sR{};
            load4Stereo(packed, i, pipeBPS, sL, sR);
            accL = vmaxq_s32(accL, vqabsq_s32(sL));
            accR = vmaxq_s32(accR, vqabsq_s32(sR));

            // Preserve exact L, R PRNG call order per frame.
            const double dl0 = dither.next(0);
            const double dr0 = dither.next(1);
            const double dl1 = dither.next(0);
            const double dr1 = dither.next(1);
            const double dl2 = dither.next(0);
            const double dr2 = dither.next(1);
            const double dl3 = dither.next(0);
            const double dr3 = dither.next(1);

            const float64x2_t dL0 = {dl0, dl1};
            const float64x2_t dL1 = {dl2, dl3};
            const float64x2_t dR0 = {dr0, dr1};
            const float64x2_t dR1 = {dr2, dr3};

            float64x2_t scL0 = vConstScaleL;
            float64x2_t scL1 = vConstScaleL;
            float64x2_t scR0 = vConstScaleR;
            float64x2_t scR1 = vConstScaleR;
            if (!constGain) {
                const float64x2_t g0 = rampPair(vFrom, vToClamped, vSpan, vStep0);
                const float64x2_t g1 = rampPair(vFrom, vToClamped, vSpan, vStep1);
                if (panRamping) {
                    const float64x2_t gb0 = vmulq_f64(g0, vBase);
                    const float64x2_t gb1 = vmulq_f64(g1, vBase);
                    scL0 = vmulq_f64(gb0, rampPair(vPanFromL, vPanToL, vPanSpanL, vStep0));
                    scL1 = vmulq_f64(gb1, rampPair(vPanFromL, vPanToL, vPanSpanL, vStep1));
                    scR0 = vmulq_f64(gb0, rampPair(vPanFromR, vPanToR, vPanSpanR, vStep0));
                    scR1 = vmulq_f64(gb1, rampPair(vPanFromR, vPanToR, vPanSpanR, vStep1));
                } else {
                    scL0 = vmulq_f64(g0, vBaseL);
                    scL1 = vmulq_f64(g1, vBaseL);
                    scR0 = vmulq_f64(g0, vBaseR);
                    scR1 = vmulq_f64(g1, vBaseR);
                }
                vStep0 = vaddq_f64(vStep0, vFour);
                vStep1 = vaddq_f64(vStep1, vFour);
            }

            const int32x4_t outL = quantizeAndShift4(sL, scL0, scL1, dL0, dL1, minV, maxV, vShift);
            const int32x4_t outR = quantizeAndShift4(sR, scR0, scR1, dR0, dR1, minV, maxV, vShift);
            store4(i, outL, outR);
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(accL));
            peakR = std::max(peakR, vmaxvq_s32(accR));
        }
    }
    for (; i < got; i++) {
        const int32_t l = sampleWord(packed, i, 0, pipeBPS);
        const int32_t r = sampleWord(packed, i, 1, pipeBPS);
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        const double scale = base * gainAt(from, to, rampFrames, i);
        const double pL = panRamping ? gainAt(panStartL, panEndL, rampFrames, i) : panEndL;
        const double pR = panRamping ? gainAt(panStartR, panEndR, rampFrames, i) : panEndR;
        const int32_t wl = usePsycho16
                               ? dither.stepPsycho16(static_cast<double>(l) * scale * pL, 0, grid.minV, grid.maxV, grid.shift)
                               : softwareVolumeWord(l, scale * pL, grid.bits, grid.shift, dither.next(0));
        const int32_t wr = usePsycho16
                               ? dither.stepPsycho16(static_cast<double>(r) * scale * pR, 1, grid.minV, grid.maxV, grid.shift)
                               : softwareVolumeWord(r, scale * pR, grid.bits, grid.shift, dither.next(1));
        store1(i, wl, wr);
    }
    return true;
}

inline bool trySoftVolumePlanar(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    int rampFrames,
    int pipeBPS,
    int containerBytes,
    const Grid& grid,
    double base,
    double from,
    double to,
    Dither& dither,
    int32_t& peakL,
    int32_t& peakR) {
    return softVolumeStereo(
        packed,
        got,
        rampFrames,
        pipeBPS,
        containerBytes,
        grid,
        base,
        from,
        to,
        dither,
        peakL,
        peakR,
        [&](int i, int32x4_t l, int32x4_t r) {
            if (containerBytes == 2) {
                vst1_s16(reinterpret_cast<int16_t*>(left) + i, vmovn_s32(l));
                vst1_s16(reinterpret_cast<int16_t*>(right) + i, vmovn_s32(r));
            } else if (containerBytes == 3) {
                storePlanarInt24x4(left + i * 3, l);
                storePlanarInt24x4(right + i * 3, r);
            } else {
                vst1q_s32(reinterpret_cast<int32_t*>(left) + i, l);
                vst1q_s32(reinterpret_cast<int32_t*>(right) + i, r);
            }
        },
        [&](int i, int32_t wl, int32_t wr) {
            writeWordBytes(wl, left + i * containerBytes, containerBytes);
            writeWordBytes(wr, right + i * containerBytes, containerBytes);
        });
}

inline bool trySoftVolumeInterleaved(
    const uint8_t* packed,
    uint8_t* interleaved,
    int got,
    int rampFrames,
    int pipeBPS,
    int containerBytes,
    const Grid& grid,
    double base,
    double from,
    double to,
    Dither& dither,
    int32_t& peakL,
    int32_t& peakR) {
    const int stride = containerBytes * 2;
    return softVolumeStereo(
        packed,
        got,
        rampFrames,
        pipeBPS,
        containerBytes,
        grid,
        base,
        from,
        to,
        dither,
        peakL,
        peakR,
        [&](int i, int32x4_t l, int32x4_t r) {
            uint8_t* dst = interleaved + i * stride;
            if (containerBytes == 2) {
                const int16x4x2_t z = {{vmovn_s32(l), vmovn_s32(r)}};
                vst2_s16(reinterpret_cast<int16_t*>(dst), z);
            } else if (containerBytes == 3) {
                storeStereoInt24x4(dst, vreinterpretq_u32_s32(l), vreinterpretq_u32_s32(r));
            } else {
                const int32x4x2_t z = {{l, r}};
                vst2q_s32(reinterpret_cast<int32_t*>(dst), z);
            }
        },
        [&](int i, int32_t wl, int32_t wr) {
            uint8_t* frame = interleaved + i * stride;
            writeWordBytes(wl, frame, containerBytes);
            writeWordBytes(wr, frame + containerBytes, containerBytes);
        });
}

} // namespace fill_soft_vol
