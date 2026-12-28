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
    const float64x2_t yLo = vrndaq_f64(vaddq_f64(vmulq_f64(sLo, scaleLo), ditherLo));
    const float64x2_t yHi = vrndaq_f64(vaddq_f64(vmulq_f64(sHi, scaleHi), ditherHi));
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
    const bool constGain = (from == to);
    const bool usePsycho16 = (grid.bits == 16 && dither.sampleRate > 0.0 && dither.sampleRate <= 96000.0);
    const double panL = dither.panL;
    const double panR = dither.panR;
    const float64x2_t minV = vdupq_n_f64(grid.minV);
    const float64x2_t maxV = vdupq_n_f64(grid.maxV);
    const int32x4_t vShift = vdupq_n_s32(grid.shift);
    const double constScale = base * gainAt(from, to, rampFrames, 0);
    const float64x2_t vConstScaleL = vdupq_n_f64(constScale * panL);
    const float64x2_t vConstScaleR = vdupq_n_f64(constScale * panR);

    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    if (!usePsycho16) {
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
                const double g0 = base * gainAt(from, to, rampFrames, i);
                const double g1 = base * gainAt(from, to, rampFrames, i + 1);
                const double g2 = base * gainAt(from, to, rampFrames, i + 2);
                const double g3 = base * gainAt(from, to, rampFrames, i + 3);
                scL0 = {g0 * panL, g1 * panL};
                scL1 = {g2 * panL, g3 * panL};
                scR0 = {g0 * panR, g1 * panR};
                scR1 = {g2 * panR, g3 * panR};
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
        const int32_t wl = usePsycho16
                               ? dither.stepPsycho16(static_cast<double>(l) * scale * panL, 0, grid.minV, grid.maxV, grid.shift)
                               : softwareVolumeWord(l, scale * panL, grid.bits, grid.shift, dither.next(0));
        const int32_t wr = usePsycho16
                               ? dither.stepPsycho16(static_cast<double>(r) * scale * panR, 1, grid.minV, grid.maxV, grid.shift)
                               : softwareVolumeWord(r, scale * panR, grid.bits, grid.shift, dither.next(1));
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
