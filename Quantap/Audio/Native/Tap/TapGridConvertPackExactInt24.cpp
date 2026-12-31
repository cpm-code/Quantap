#include "QuantapAtomic.h"
#include "PCMRateConverter.h"
#include "TapExactInt24Interleaved.hpp"
#include "TapExactInt24Planar.hpp"
#include "TapGridConvertInternal.hpp"
#include "QuantapStereoInt24.hpp"
#include "QuantapPCMWord.hpp"
#include <Accelerate/Accelerate.h>
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

struct ExactSourceBases {
    int mSrcCh = 1;
    bool mPlanar = false;
    const uint8_t* mBaseL = nullptr;
    const uint8_t* mBaseR = nullptr;
};

static bool resolveExactSourceBases(
    const QuantapTapSourceFormat& f,
    const void* left,
    const void* right,
    const void* interleaved,
    ExactSourceBases& out) {
    out.mPlanar = f.isNonInterleaved != 0;
    out.mSrcCh = std::max(f.channels, 1);
    if (out.mPlanar) {
        out.mBaseL = static_cast<const uint8_t*>(left != nullptr ? left : interleaved);
        out.mBaseR = right != nullptr ? static_cast<const uint8_t*>(right) : out.mBaseL;
    } else {
        out.mBaseL = static_cast<const uint8_t*>(interleaved != nullptr ? interleaved : left);
        out.mBaseR = out.mBaseL;
    }
    return out.mBaseL != nullptr;
}

bool tryPackInt24Exact(
    const QuantapTapSourceFormat& f,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint8_t* out,
    QuantapDACFillPeaks* peaksOut) QUANTAP_RT {
    peaksOut->peakL = 0;
    peaksOut->peakR = 0;
    // Exact only when pipe holds all 24 bits — narrowing to 16 needs dither.
    if (outChannels != 2 || frames <= 0 || out == nullptr) return false;
    if (outBPS != 3 && outBPS != 4) return false;
    int cont = f.containerBytes;
    if (cont != 3 && cont != 4) return false;
    if (cont == 4 && f.bitsPerChannel != 24) return false;

    bool high = f.alignedHigh != 0;
    ExactSourceBases src{};
    if (!resolveExactSourceBases(f, left, right, interleaved, src)) return false;
    const bool planar = src.mPlanar;
    const int srcCh = src.mSrcCh;
    const uint8_t* baseL = src.mBaseL;
    const uint8_t* baseR = src.mBaseR;

    float peakL = 0;
    float peakR = 0;

    if (planar || srcCh == 1) {
        packExactPlanarInt24(baseL, baseR, srcCh, cont, high, frames, outBPS, out, &peakL, &peakR);
    } else if (srcCh == 2 && cont == 3 && outBPS == 3) {
        std::memcpy(out, baseL, (size_t)frames * 6u);
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(baseL + i * 6);
            peakL = std::max(peakL, peakOfInt24x4(z.left));
            peakR = std::max(peakR, peakOfInt24x4(z.right));
        }
        for (; i < frames; i++) {
            const uint8_t* s = baseL + i * 6;
            peakL = std::max(peakL, peakOfInt24(loadInt24Word(s, 3, false)));
            peakR = std::max(peakR, peakOfInt24(loadInt24Word(s + 3, 3, false)));
        }
    } else {
        packExactInterleavedInt24Replace(
            baseL, srcCh, cont, high, frames, outBPS, out, &peakL, &peakR);
    }

    peaksOut->peakL = peakL;
    peaksOut->peakR = peakR;
    return true;
}

static inline void placeStereoInt24(uint32_t l, uint32_t r, uint8_t* p) {
    uint64_t word = (uint64_t)l | ((uint64_t)r << 24);
    std::memcpy(p, &word, 6);
}

static inline void placeStereoInt24x4(uint32x4_t L, uint32x4_t R, uint8_t* p) {
    storeStereoInt24x4(p, L, R);
}

void zipInt16(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT {
    auto* dst16 = reinterpret_cast<int16_t*>(out);
    int i = 0;
    const int n8 = frames & ~7;
    while (i < n8) {
        const int16x8x2_t pair = {{vld1q_s16(left + i), vld1q_s16(right + i)}};
        vst2q_s16(dst16 + i * 2, pair);
        i += 8;
    }
    auto* dst = reinterpret_cast<uint32_t*>(out);
    for (; i < frames; i++) {
        uint32_t lo = (uint16_t)left[i];
        uint32_t hi = (uint16_t)right[i];
        dst[i] = lo | (hi << 16);
    }
}

namespace {

inline void storeInterleavedU32x4(int32_t* dst, uint32x4_t l, uint32x4_t r) QUANTAP_RT {
    uint32x4x2_t pair;
    pair.val[0] = l;
    pair.val[1] = r;
    vst2q_u32(reinterpret_cast<uint32_t*>(dst), pair);
}

template <int Shift, typename Store4Fn, typename Store1Fn>
void pack16Widened(
    const int16_t* left,
    const int16_t* right,
    int frames,
    Store4Fn&& store4,
    Store1Fn&& store1) QUANTAP_RT {
    int i = 0;
    const int n8 = frames & ~7;
    while (i < n8) {
        const uint16x8_t Lu = vreinterpretq_u16_s16(vld1q_s16(left + i));
        const uint16x8_t Ru = vreinterpretq_u16_s16(vld1q_s16(right + i));
        const uint32x4_t loL = vshlq_n_u32(vmovl_u16(vget_low_u16(Lu)), Shift);
        const uint32x4_t hiL = vshlq_n_u32(vmovl_u16(vget_high_u16(Lu)), Shift);
        const uint32x4_t loR = vshlq_n_u32(vmovl_u16(vget_low_u16(Ru)), Shift);
        const uint32x4_t hiR = vshlq_n_u32(vmovl_u16(vget_high_u16(Ru)), Shift);
        store4(i, loL, loR);
        store4(i + 4, hiL, hiR);
        i += 8;
    }
    for (; i < frames; i++) {
        const uint32_t l = static_cast<uint32_t>(static_cast<uint16_t>(left[i])) << Shift;
        const uint32_t r = static_cast<uint32_t>(static_cast<uint16_t>(right[i])) << Shift;
        store1(i, l, r);
    }
}

} // namespace

void pack16in24(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT {
    pack16Widened<8>(
        left,
        right,
        frames,
        [out](int frame, uint32x4_t l, uint32x4_t r) { placeStereoInt24x4(l, r, out + frame * 6); },
        [out](int frame, uint32_t l, uint32_t r) { placeStereoInt24(l, r, out + frame * 6); });
}

void pack16in32(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT {
    auto* dst = reinterpret_cast<int32_t*>(out);
    pack16Widened<16>(
        left,
        right,
        frames,
        [dst](int frame, uint32x4_t l, uint32x4_t r) { storeInterleavedU32x4(dst + frame * 2, l, r); },
        [dst](int frame, uint32_t l, uint32_t r) {
            dst[frame * 2] = static_cast<int32_t>(l);
            dst[frame * 2 + 1] = static_cast<int32_t>(r);
        });
}

void packInt24(const int32_t* left, const int32_t* right, int frames, bool mono, uint8_t* out) QUANTAP_RT {
    uint8_t* p = out;
    int i = 0;
    // Mask 24 in NEON; 6-byte place via placeStereoInt24x4 (same layout as scalar / pack16in24).
    if (!mono) {
        const int n8 = frames & ~7;
        const uint32x4_t mask = vdupq_n_u32(0x00FFFFFFu);
        while (i < n8) {
            uint32x4_t loL = vandq_u32(vreinterpretq_u32_s32(vld1q_s32(left + i)), mask);
            uint32x4_t loR = vandq_u32(vreinterpretq_u32_s32(vld1q_s32(right + i)), mask);
            uint32x4_t hiL = vandq_u32(vreinterpretq_u32_s32(vld1q_s32(left + i + 4)), mask);
            uint32x4_t hiR = vandq_u32(vreinterpretq_u32_s32(vld1q_s32(right + i + 4)), mask);
            placeStereoInt24x4(loL, loR, p);
            p += 24;
            placeStereoInt24x4(hiL, hiR, p);
            p += 24;
            i += 8;
        }
    }
    for (; i < frames; i++) {
        uint32_t l = (uint32_t)left[i] & 0x00FFFFFFu;
        uint32_t r = mono ? l : ((uint32_t)right[i] & 0x00FFFFFFu);
        placeStereoInt24(l, r, p);
        p += 6;
    }
}

extern "C" void quantap_tap_pack_int32_shift(
    const int32_t* left, const int32_t* right, int frames, int mono, uint8_t* out) {
    if (left == nullptr || out == nullptr || frames <= 0) return;
    if (mono == 0 && right == nullptr) return;
    auto* dst = reinterpret_cast<int32_t*>(out);
    int i = 0;
    // Same place as scalar: uint32 << 8 into interleaved int32 L|R.
    if (mono == 0) {
        const int n8 = frames & ~7;
        while (i < n8) {
            int32x4_t L0 = vld1q_s32(left + i);
            int32x4_t R0 = vld1q_s32(right + i);
            int32x4_t L1 = vld1q_s32(left + i + 4);
            int32x4_t R1 = vld1q_s32(right + i + 4);
            uint32x4_t loL = vshlq_n_u32(vreinterpretq_u32_s32(L0), 8);
            uint32x4_t loR = vshlq_n_u32(vreinterpretq_u32_s32(R0), 8);
            uint32x4_t hiL = vshlq_n_u32(vreinterpretq_u32_s32(L1), 8);
            uint32x4_t hiR = vshlq_n_u32(vreinterpretq_u32_s32(R1), 8);
            storeInterleavedU32x4(dst + i * 2, loL, loR);
            storeInterleavedU32x4(dst + i * 2 + 8, hiL, hiR);
            i += 8;
        }
    }
    for (; i < frames; i++) {
        dst[i * 2] = (int32_t)((uint32_t)left[i] << 8);
        dst[i * 2 + 1] = (int32_t)((uint32_t)(mono != 0 ? left[i] : right[i]) << 8);
    }
}

/// Off unit-dyadic sentinel must outrank 32 (mirrors Swift `Int.max`).
int gridBlockBits(int block) {
    switch (block) {
    case kBlock16:
        return 16;
    case kBlock24:
        return 24;
    case kBlock32:
        return 32;
    default:
        return 1 << 30;
    }
}

int gridJoin(int a, int b) {
    return gridBlockBits(a) >= gridBlockBits(b) ? a : b;
}

/// Float32 has 24-bit significand: misses 2^23 -> modified, never int32.
int gridOfValue(double x, bool allowInt32) {
    if (!std::isfinite(x) || std::fabs(x) > 1.0) return kBlockOff;
    double s16 = x * quantap::pcm::kInt16FullScale;
    if (s16 == std::trunc(s16)) return kBlock16;
    double s24 = x * quantap::pcm::kInt24FullScale;
    if (s24 == std::trunc(s24)) return kBlock24;
    if (!allowInt32) return kBlockOff;
    double s32 = x * quantap::pcm::kInt32FullScale;
    if (s32 == std::trunc(s32)) return kBlock32;
    return kBlockOff;
}

int classifyBlockFloat(const float* src, int stride, int count) {
    if (src == nullptr || count <= 0 || stride <= 0) return kBlock16;
    bool off16 = false;
    auto classifyOne = [&](float x) -> int {
        return gridOfValue((double)x, false);
    };
    // NEON 8-wide: tests 2^15 first while chunk is 16-bit exact, then 2^23; scalar tail.
    if (stride == 1) {
        int i = 0;
        const int n8 = count & ~7;
        const float32x4_t one = vdupq_n_f32(1.f);
        while (i < n8) {
            const float32x4_t lo = vld1q_f32(src + i);
            const float32x4_t hi = vld1q_f32(src + i + 4);
            // |x| ≤ 1 and finite: NaN fails compares; Inf fails ≤1.
            const uint32x4_t inLo = vcleq_f32(vabsq_f32(lo), one);
            const uint32x4_t inHi = vcleq_f32(vabsq_f32(hi), one);
            if (!off16) {
                const float32x4_t slo = vmulq_n_f32(lo, quantap::pcm::kInt16FullScaleF);
                const float32x4_t shi = vmulq_n_f32(hi, quantap::pcm::kInt16FullScaleF);
                const uint32x4_t exLo = vceqq_f32(slo, vrndq_f32(slo));
                const uint32x4_t exHi = vceqq_f32(shi, vrndq_f32(shi));
                const uint32x4_t ok = vandq_u32(vandq_u32(inLo, exLo), vandq_u32(inHi, exHi));
                if (vminvq_u32(ok) == 0xffffffffu) {
                    i += 8;
                    continue;
                }
            }
            const float32x4_t s24Lo = vmulq_n_f32(lo, quantap::pcm::kInt24FullScaleF);
            const float32x4_t s24Hi = vmulq_n_f32(hi, quantap::pcm::kInt24FullScaleF);
            const uint32x4_t ex24Lo = vceqq_f32(s24Lo, vrndq_f32(s24Lo));
            const uint32x4_t ex24Hi = vceqq_f32(s24Hi, vrndq_f32(s24Hi));
            const uint32x4_t ok24 = vandq_u32(vandq_u32(inLo, ex24Lo), vandq_u32(inHi, ex24Hi));
            if (vminvq_u32(ok24) == 0xffffffffu) {
                off16 = true;
                i += 8;
                continue;
            }
            return kBlockOff;
        }
        for (; i < count; i++) {
            switch (classifyOne(src[i])) {
            case kBlock16:
                break;
            case kBlock24:
                off16 = true;
                break;
            default:
                return kBlockOff;
            }
        }
        return off16 ? kBlock24 : kBlock16;
    }
    for (int i = 0; i < count; i++) {
        switch (classifyOne(src[(ptrdiff_t)i * (ptrdiff_t)stride])) {
        case kBlock16:
            break;
        case kBlock24:
            off16 = true;
            break;
        default:
            return kBlockOff;
        }
    }
    return off16 ? kBlock24 : kBlock16;
}

int classifyBlockStereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames) {
    if (left == right && leftStride == rightStride) return classifyBlockFloat(left, leftStride, frames);
    if (leftStride == 2 && rightStride == 2 && right == left + 1) {
        return classifyBlockFloat(left, 1, frames * 2);
    }
    int l = classifyBlockFloat(left, leftStride, frames);
    if (l == kBlockOff) return kBlockOff;
    return gridJoin(l, classifyBlockFloat(right, rightStride, frames));
}

static PathGrid pathGridOfBlock(int block) {
    switch (block) {
    case kBlock16:
        return kLat16;
    case kBlock24:
        return kLat24;
    default:
        return kLatOff;
    }
}

PathGrid classifyStereo(const float* left, int leftStride, const float* right, int rightStride, int frames) {
    return pathGridOfBlock(classifyBlockStereo(left, leftStride, right, rightStride, frames));
}

static double gridDitherDraw(uint32_t* state, double* prevL, double* prevR, int channel) {
    if (state == nullptr) return 0;
    const double r = quantap::ditherUniform(*state);
    double* prev = channel == 0 ? prevL : prevR;
    double old = prev != nullptr ? *prev : 0;
    if (prev != nullptr) *prev = r;
    return r - old;
}

int32_t gridPackWord(
    double x,
    int block,
    int pipeBytes,
    uint32_t* ditherState,
    double* prevL,
    double* prevR,
    int channel) {
    int bytes = pipeBytes;
    if (bytes > 4) bytes = 4;
    if (bytes < 2) bytes = 2;
    int pipeBits = bytes * 8;
    QuantapSRCGrid pipe = quantap_src_grid_of(bytes);
    if (gridBlockBits(block) <= pipeBits) {
        return quantap_src_pack_word(x, pipe, 0);
    }
    // Modified float32 in the int32 container: one 24-bit rounding, then << 8.
    if (block == kBlockOff && pipeBits >= 32) {
        QuantapSRCGrid step = quantap_src_grid_of(3);
        int32_t q = quantap_src_pack_word(x, step, gridDitherDraw(ditherState, prevL, prevR, channel));
        return (int32_t)(q << 8);
    }
    return quantap_src_pack_word(x, pipe, gridDitherDraw(ditherState, prevL, prevR, channel));
}

extern "C" void quantap_tap_convert_int16(
    const float* src, int stride, int count, float* scratch, int16_t* dest) {
    if (src == nullptr || scratch == nullptr || dest == nullptr || count <= 0 || stride <= 0) return;
    const float32x4_t vScale = vdupq_n_f32(quantap::pcm::kInt16FullScaleF);
    const float32x4_t vLo = vdupq_n_f32(quantap::pcm::kInt16MinF);
    const float32x4_t vHi = vdupq_n_f32(quantap::pcm::kInt16MaxF);
    const float32x4_t vZero = vdupq_n_f32(0.0f);
    int i = 0;
    if (stride == 1) {
        for (; i + 4 <= count; i += 4) {
            const float32x4_t sc = vmulq_f32(vld1q_f32(src + i), vScale);
            const float32x4_t s = vbslq_f32(vceqq_f32(sc, sc), vminq_f32(vHi, vmaxq_f32(vLo, sc)), vZero);
            vst1_s16(dest + i, vmovn_s32(vcvtnq_s32_f32(s)));
        }
    } else if (stride == 2) {
        for (; i + 4 <= count; i += 4) {
            const float32x4_t x = vld2q_f32(src + static_cast<size_t>(i) * 2).val[0];
            const float32x4_t sc = vmulq_f32(x, vScale);
            const float32x4_t s = vbslq_f32(vceqq_f32(sc, sc), vminq_f32(vHi, vmaxq_f32(vLo, sc)), vZero);
            vst1_s16(dest + i, vmovn_s32(vcvtnq_s32_f32(s)));
        }
    }
    for (; i < count; ++i) {
        const float sc = src[static_cast<size_t>(i) * static_cast<size_t>(stride)] * quantap::pcm::kInt16FullScaleF;
        dest[i] = std::isnan(sc)
                      ? int16_t{0}
                      : static_cast<int16_t>(std::nearbyintf(std::fmin(std::fmax(sc, quantap::pcm::kInt16MinF), quantap::pcm::kInt16MaxF)));
    }
}

extern "C" void quantap_tap_convert_int24(
    const float* src, int stride, int count, float* scratch, int32_t* dest) {
    if (src == nullptr || scratch == nullptr || dest == nullptr || count <= 0 || stride <= 0) return;
    const float32x4_t vScale = vdupq_n_f32(quantap::pcm::kInt24FullScaleF);
    const float32x4_t vLo = vdupq_n_f32(quantap::pcm::kInt24MinF);
    const float32x4_t vHi = vdupq_n_f32(quantap::pcm::kInt24MaxF);
    const float32x4_t vZero = vdupq_n_f32(0.0f);
    int i = 0;
    if (stride == 1) {
        for (; i + 4 <= count; i += 4) {
            const float32x4_t sc = vmulq_f32(vld1q_f32(src + i), vScale);
            const float32x4_t s = vbslq_f32(vceqq_f32(sc, sc), vminq_f32(vHi, vmaxq_f32(vLo, sc)), vZero);
            vst1q_s32(dest + i, vcvtnq_s32_f32(s));
        }
    } else if (stride == 2) {
        for (; i + 4 <= count; i += 4) {
            const float32x4_t x = vld2q_f32(src + static_cast<size_t>(i) * 2).val[0];
            const float32x4_t sc = vmulq_f32(x, vScale);
            const float32x4_t s = vbslq_f32(vceqq_f32(sc, sc), vminq_f32(vHi, vmaxq_f32(vLo, sc)), vZero);
            vst1q_s32(dest + i, vcvtnq_s32_f32(s));
        }
    }
    for (; i < count; ++i) {
        const float sc = src[static_cast<size_t>(i) * static_cast<size_t>(stride)] * quantap::pcm::kInt24FullScaleF;
        dest[i] = std::isnan(sc)
                      ? int32_t{0}
                      : static_cast<int32_t>(std::nearbyintf(std::fmin(std::fmax(sc, quantap::pcm::kInt24MinF), quantap::pcm::kInt24MaxF)));
    }
}

/// Peak of one int16 sample on a full scale of 1 (INT16_MIN → 1).
static inline float peakOfInt16(int16_t v) {
    if (v == quantap::pcm::kInt16Min) return 1.0f;
    return (float)(v < 0 ? -v : v) * quantap::pcm::kInt16UnitF;
}

/// Peak of one int32 sample on a full scale of 1 (INT32_MIN → 1).
static inline float peakOfInt32(int32_t v) {
    if (v == quantap::pcm::kInt32Min) return 1.0f;
    return (float)((v < 0 ? -(double)v : (double)v) / quantap::pcm::kInt32FullScale);
}

template <bool Planar>
static void peaksInt16(const int16_t* a, const int16_t* b, int frames, float* peakL, float* peakR) {
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int i = 0;
    for (; i + 8 <= frames; i += 8) {
        int16x8_t l;
        int16x8_t r;
        if constexpr (Planar) {
            l = vld1q_s16(a + i);
            r = vld1q_s16(b + i);
        } else {
            const int16x8x2_t z = vld2q_s16(a + i * 2);
            l = z.val[0];
            r = z.val[1];
        }
        int32x4_t a0 = vabsq_s32(vmovl_s16(vget_low_s16(l)));
        int32x4_t a1 = vabsq_s32(vmovl_s16(vget_high_s16(l)));
        int32x4_t b0 = vabsq_s32(vmovl_s16(vget_low_s16(r)));
        int32x4_t b1 = vabsq_s32(vmovl_s16(vget_high_s16(r)));
        accL = vmaxq_s32(accL, vmaxq_s32(a0, a1));
        accR = vmaxq_s32(accR, vmaxq_s32(b0, b1));
    }
    float pL = std::max(*peakL, (float)vmaxvq_s32(accL) * (quantap::pcm::kInt16UnitF));
    float pR = std::max(*peakR, (float)vmaxvq_s32(accR) * (quantap::pcm::kInt16UnitF));
    for (; i < frames; i++) {
        if constexpr (Planar) {
            pL = std::max(pL, peakOfInt16(a[i]));
            pR = std::max(pR, peakOfInt16(b[i]));
        } else {
            pL = std::max(pL, peakOfInt16(a[i * 2]));
            pR = std::max(pR, peakOfInt16(a[i * 2 + 1]));
        }
    }
    *peakL = pL;
    *peakR = pR;
}

template <bool Planar>
static void peaksInt32(const int32_t* a, const int32_t* b, int frames, float* peakL, float* peakR) {
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    uint32x4_t minMaskL = vdupq_n_u32(0);
    uint32x4_t minMaskR = vdupq_n_u32(0);
    const int32x4_t vMin = vdupq_n_s32(quantap::pcm::kInt32Min);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        int32x4_t lv;
        int32x4_t rv;
        if constexpr (Planar) {
            lv = vld1q_s32(a + i);
            rv = vld1q_s32(b + i);
        } else {
            const int32x4x2_t z = vld2q_s32(a + i * 2);
            lv = z.val[0];
            rv = z.val[1];
        }
        accL = vmaxq_s32(accL, vqabsq_s32(lv));
        accR = vmaxq_s32(accR, vqabsq_s32(rv));
        minMaskL = vorrq_u32(minMaskL, vceqq_s32(lv, vMin));
        minMaskR = vorrq_u32(minMaskR, vceqq_s32(rv, vMin));
    }
    uint32_t mL = vmaxvq_u32(minMaskL) != 0 ? quantap::pcm::kInt32FullScaleU : (uint32_t)vmaxvq_s32(accL);
    uint32_t mR = vmaxvq_u32(minMaskR) != 0 ? quantap::pcm::kInt32FullScaleU : (uint32_t)vmaxvq_s32(accR);
    float pL = std::max(*peakL, (float)((double)mL / quantap::pcm::kInt32FullScale));
    float pR = std::max(*peakR, (float)((double)mR / quantap::pcm::kInt32FullScale));
    for (; i < frames; i++) {
        if constexpr (Planar) {
            pL = std::max(pL, peakOfInt32(a[i]));
            pR = std::max(pR, peakOfInt32(b[i]));
        } else {
            pL = std::max(pL, peakOfInt32(a[i * 2]));
            pR = std::max(pR, peakOfInt32(a[i * 2 + 1]));
        }
    }
    *peakL = pL;
    *peakR = pR;
}

/// Widen interleaved int16 → int32 pipe (<< 16), bit-identical to pack16in32.
static void widenInterleavedInt16To32(const int16_t* src, int frames, uint8_t* out) {
    auto* dst = reinterpret_cast<int32_t*>(out);
    int i = 0;
    for (; i + 8 <= frames; i += 8) {
        int16x8x2_t z = vld2q_s16(src + i * 2);
        uint16x8_t Lu = vreinterpretq_u16_s16(z.val[0]);
        uint16x8_t Ru = vreinterpretq_u16_s16(z.val[1]);
        uint32x4_t loL = vshlq_n_u32(vmovl_u16(vget_low_u16(Lu)), 16);
        uint32x4_t hiL = vshlq_n_u32(vmovl_u16(vget_high_u16(Lu)), 16);
        uint32x4_t loR = vshlq_n_u32(vmovl_u16(vget_low_u16(Ru)), 16);
        uint32x4_t hiR = vshlq_n_u32(vmovl_u16(vget_high_u16(Ru)), 16);
        uint32x4x2_t lo;
        lo.val[0] = loL;
        lo.val[1] = loR;
        vst2q_u32(reinterpret_cast<uint32_t*>(dst + i * 2), lo);
        uint32x4x2_t hi;
        hi.val[0] = hiL;
        hi.val[1] = hiR;
        vst2q_u32(reinterpret_cast<uint32_t*>(dst + i * 2 + 8), hi);
    }
    for (; i < frames; i++) {
        dst[i * 2] = (int32_t)((uint32_t)(uint16_t)src[i * 2] << 16);
        dst[i * 2 + 1] = (int32_t)((uint32_t)(uint16_t)src[i * 2 + 1] << 16);
    }
}

/// Widen interleaved int16 → int24 pipe (<< 8), bit-identical to pack16in24.
static void widenInterleavedInt16To24(const int16_t* src, int frames, uint8_t* out) {
    // Chunked unzip → pack16in24 (same place as planar widen).
    constexpr int kChunk = 64;
    int16_t L[kChunk];
    int16_t R[kChunk];
    uint8_t* p = out;
    for (int base = 0; base < frames; base += kChunk) {
        int n = std::min(kChunk, frames - base);
        int i = 0;
        for (; i + 8 <= n; i += 8) {
            int16x8x2_t z = vld2q_s16(src + (base + i) * 2);
            vst1q_s16(L + i, z.val[0]);
            vst1q_s16(R + i, z.val[1]);
        }
        for (; i < n; i++) {
            L[i] = src[(base + i) * 2];
            R[i] = src[(base + i) * 2 + 1];
        }
        pack16in24(L, R, n, p);
        p += n * 6;
    }
}

void packInt16ExactRT(
    const ExactSourceBases& src,
    int frames,
    int outBPS,
    uint8_t* out,
    float& peakL,
    float& peakR) QUANTAP_RT {
    if (src.mPlanar || src.mSrcCh == 1) {
        const auto* L = reinterpret_cast<const int16_t*>(src.mBaseL);
        const int16_t* R = (src.mSrcCh == 1) ? L : reinterpret_cast<const int16_t*>(src.mBaseR);
        peaksInt16<true>(L, R, frames, &peakL, &peakR);
        if (outBPS == 2)
            zipInt16(L, R, frames, out);
        else if (outBPS == 3)
            pack16in24(L, R, frames, out);
        else
            pack16in32(L, R, frames, out);
        return;
    }
    if (src.mSrcCh == 2) {
        const auto* s = reinterpret_cast<const int16_t*>(src.mBaseL);
        peaksInt16<false>(s, nullptr, frames, &peakL, &peakR);
        if (outBPS == 2)
            std::memcpy(out, s, (size_t)frames * 4u);
        else if (outBPS == 3)
            widenInterleavedInt16To24(s, frames, out);
        else
            widenInterleavedInt16To32(s, frames, out);
        return;
    }
    const auto* s = reinterpret_cast<const int16_t*>(src.mBaseL);
    const size_t stride = static_cast<size_t>(src.mSrcCh);
    for (int i = 0; i < frames; ++i) {
        const int16_t l = s[static_cast<size_t>(i) * stride];
        const int16_t r = s[static_cast<size_t>(i) * stride + 1];
        peakL = std::max(peakL, static_cast<float>(std::abs(static_cast<int>(l))) * quantap::pcm::kInt16UnitF);
        peakR = std::max(peakR, static_cast<float>(std::abs(static_cast<int>(r))) * quantap::pcm::kInt16UnitF);
        uint8_t* d = out + static_cast<size_t>(i) * static_cast<size_t>(outBPS) * 2u;
        if (outBPS == 2) {
            const int16_t pair[2] = {l, r};
            std::memcpy(d, pair, 4);
        } else if (outBPS == 3) {
            const uint32_t wl = static_cast<uint32_t>(static_cast<int32_t>(l) << 8);
            const uint32_t wr = static_cast<uint32_t>(static_cast<int32_t>(r) << 8);
            std::memcpy(d, &wl, 3);
            std::memcpy(d + 3, &wr, 3);
        } else {
            const int32_t pair[2] = {
                static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(l)) << 16),
                static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(r)) << 16)};
            std::memcpy(d, pair, 8);
        }
    }
}

void packInt32ExactRT(
    const ExactSourceBases& src,
    int frames,
    uint8_t* out,
    float& peakL,
    float& peakR) QUANTAP_RT {
    if (src.mPlanar || src.mSrcCh == 1) {
        const auto* L = reinterpret_cast<const int32_t*>(src.mBaseL);
        const int32_t* R = (src.mSrcCh == 1) ? L : reinterpret_cast<const int32_t*>(src.mBaseR);
        auto* dst = reinterpret_cast<int32_t*>(out);
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            uint32x4x2_t z;
            z.val[0] = vreinterpretq_u32_s32(vld1q_s32(L + i));
            z.val[1] = vreinterpretq_u32_s32(vld1q_s32(R + i));
            vst2q_u32(reinterpret_cast<uint32_t*>(dst + i * 2), z);
        }
        for (; i < frames; i++) {
            dst[i * 2] = L[i];
            dst[i * 2 + 1] = R[i];
        }
        peaksInt32<true>(L, R, frames, &peakL, &peakR);
        return;
    }
    if (src.mSrcCh == 2) {
        const auto* s = reinterpret_cast<const int32_t*>(src.mBaseL);
        std::memcpy(out, s, (size_t)frames * 8u);
        peaksInt32<false>(s, nullptr, frames, &peakL, &peakR);
        return;
    }
    const auto* s = reinterpret_cast<const int32_t*>(src.mBaseL);
    auto* dst = reinterpret_cast<int32_t*>(out);
    const size_t stride = static_cast<size_t>(src.mSrcCh);
    for (int i = 0; i < frames; ++i) {
        const int32_t l = s[static_cast<size_t>(i) * stride];
        const int32_t r = s[static_cast<size_t>(i) * stride + 1];
        peakL = std::max(peakL, static_cast<float>(std::abs(static_cast<double>(l)) / quantap::pcm::kInt32FullScale));
        peakR = std::max(peakR, static_cast<float>(std::abs(static_cast<double>(r)) / quantap::pcm::kInt32FullScale));
        dst[i * 2] = l;
        dst[i * 2 + 1] = r;
    }
}

/// Exact int16/int32 TAP → pipe (int24 → tryPackInt24Exact). No dither.
bool tryPackIntegerExact(
    const QuantapTapSourceFormat& f,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint8_t* out,
    QuantapDACFillPeaks* peaksOut) QUANTAP_RT {
    peaksOut->peakL = 0;
    peaksOut->peakR = 0;
    if (f.isFloat != 0 || outChannels != 2 || frames <= 0 || out == nullptr) return false;
    const int srcBits = tapSourceBits(&f);
    if (srcBits == 24) {
        return tryPackInt24Exact(
            f, left, right, interleaved, frames, outBPS, outChannels, out, peaksOut);
    }
    if (srcBits != 16 && srcBits != 32) return false;
    if (srcBits == 32 && outBPS != 4) return false;
    if (srcBits == 16 && (f.containerBytes != 2 || outBPS < 2 || outBPS > 4)) return false;

    ExactSourceBases src{};
    if (!resolveExactSourceBases(f, left, right, interleaved, src)) return false;
    float peakL = 0;
    float peakR = 0;
    if (srcBits == 16) {
        packInt16ExactRT(src, frames, outBPS, out, peakL, peakR);
    } else {
        packInt32ExactRT(src, frames, out, peakL, peakR);
    }
    peaksOut->peakL = peakL;
    peaksOut->peakR = peakR;
    return true;
}
