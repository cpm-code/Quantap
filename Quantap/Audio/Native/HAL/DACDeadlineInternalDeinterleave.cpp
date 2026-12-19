#include "DACDeadlineInternal.hpp"
#include "QuantapStereoInt24.hpp"
#include <algorithm>
#include <arm_neon.h>

void deinterleavePlanarInt16RT(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    const auto* src = reinterpret_cast<const int16_t*>(packed);
    auto* L = reinterpret_cast<int16_t*>(left);
    auto* R = reinterpret_cast<int16_t*>(right);
    int i = 0;
    int32x4_t maxL = vdupq_n_s32(0);
    int32x4_t maxR = vdupq_n_s32(0);
    for (; i + 8 <= got; i += 8) {
        int16x8x2_t z = vld2q_s16(src + i * 2);
        vst1q_s16(L + i, z.val[0]);
        vst1q_s16(R + i, z.val[1]);
        int32x4_t a0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[0])));
        int32x4_t a1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[0])));
        int32x4_t b0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[1])));
        int32x4_t b1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[1])));
        maxL = vmaxq_s32(maxL, vmaxq_s32(a0, a1));
        maxR = vmaxq_s32(maxR, vmaxq_s32(b0, b1));
    }
    if (i > 0) {
        peakL = std::max(peakL, vmaxvq_s32(maxL));
        peakR = std::max(peakR, vmaxvq_s32(maxR));
    }
    for (; i < got; i++) {
        const int16_t lv = src[i * 2];
        const int16_t rv = src[i * 2 + 1];
        L[i] = lv;
        R[i] = rv;
        peakL = std::max(peakL, magnitude((int32_t)lv));
        peakR = std::max(peakR, magnitude((int32_t)rv));
    }
}

void deinterleavePlanarInt32RT(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    const auto* src = reinterpret_cast<const int32_t*>(packed);
    auto* L = reinterpret_cast<int32_t*>(left);
    auto* R = reinterpret_cast<int32_t*>(right);
    int i = 0;
    int32x4_t maxL = vdupq_n_s32(0);
    int32x4_t maxR = vdupq_n_s32(0);
    for (; i + 4 <= got; i += 4) {
        int32x4x2_t z = vld2q_s32(src + i * 2);
        vst1q_s32(L + i, z.val[0]);
        vst1q_s32(R + i, z.val[1]);
        maxL = vmaxq_s32(maxL, vqabsq_s32(z.val[0]));
        maxR = vmaxq_s32(maxR, vqabsq_s32(z.val[1]));
    }
    if (i > 0) {
        peakL = std::max(peakL, vmaxvq_s32(maxL));
        peakR = std::max(peakR, vmaxvq_s32(maxR));
    }
    for (; i < got; i++) {
        const int32_t lv = src[i * 2];
        const int32_t rv = src[i * 2 + 1];
        L[i] = lv;
        R[i] = rv;
        peakL = std::max(peakL, magnitude(lv));
        peakR = std::max(peakR, magnitude(rv));
    }
}

void deinterleavePlanarInt24RT(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
        storePlanarInt24x4(left + i * 3, z.left);
        storePlanarInt24x4(right + i * 3, z.right);
        accL = vmaxq_s32(accL, vqabsq_s32(z.left));
        accR = vmaxq_s32(accR, vqabsq_s32(z.right));
    }
    peakL = std::max(peakL, vmaxvq_s32(accL));
    peakR = std::max(peakR, vmaxvq_s32(accR));
    for (; i < got; i++) {
        const uint8_t* s = packed + i * 6;
        uint8_t* ld = left + i * 3;
        uint8_t* rd = right + i * 3;
        ld[0] = s[0];
        ld[1] = s[1];
        ld[2] = s[2];
        rd[0] = s[3];
        rd[1] = s[4];
        rd[2] = s[5];
        peakL = std::max(peakL, magnitude(sampleWord(s, 0, 0, 3)));
        peakR = std::max(peakR, magnitude(sampleWord(s, 0, 1, 3)));
    }
}
