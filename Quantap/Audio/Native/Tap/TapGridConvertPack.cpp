#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "PCMRateConverterInternal.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"

#include "TapGridConvertInternal.hpp"
#include "TapGenericSourceLoad.hpp"
#include "TapExactInt24Word.hpp"

#include <arm_neon.h>
#include <limits.h>
#include "QuantapPCMWord.hpp"
#include "QuantapDitherPack.hpp"
#include "QuantapStereoInt24.hpp"

namespace {

template <bool Planar, bool Lat16, int Bytes>
void packExactFloatStereoNeon(
    const float* left,
    const float* right,
    int frames,
    int16_t* i16L,
    int16_t* i16R,
    uint8_t* out) QUANTAP_RT {
    constexpr float kScale = Lat16 ? 32768.0f : 8388608.0f;
    constexpr float kMin = Lat16 ? -32768.0f : -8388608.0f;
    constexpr float kMax = Lat16 ? 32767.0f : 8388607.0f;
    const float32x4_t vScale = vdupq_n_f32(kScale);
    const float32x4_t vMin = vdupq_n_f32(kMin);
    const float32x4_t vMax = vdupq_n_f32(kMax);
    uint8_t* dst = out;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        float32x4_t fl;
        float32x4_t fr;
        if constexpr (Planar) {
            fl = vld1q_f32(left + i);
            fr = vld1q_f32(right + i);
        } else {
            const float32x4x2_t z = vld2q_f32(left + i * 2);
            fl = z.val[0];
            fr = z.val[1];
        }
        const int32x4_t ql = vcvtnq_s32_f32(vminq_f32(vMax, vmaxq_f32(vMin, vmulq_f32(fl, vScale))));
        const int32x4_t qr = vcvtnq_s32_f32(vminq_f32(vMax, vmaxq_f32(vMin, vmulq_f32(fr, vScale))));
        if constexpr (Lat16) {
            const int16x4_t q16l = vqmovn_s32(ql);
            const int16x4_t q16r = vqmovn_s32(qr);
            vst1_s16(i16L + i, q16l);
            vst1_s16(i16R + i, q16r);
            if constexpr (Bytes == 2) {
                const int16x4x2_t z16{{q16l, q16r}};
                vst2_s16(reinterpret_cast<int16_t*>(dst), z16);
                dst += 16;
                continue;
            }
        }
        if constexpr (Bytes == 3) {
            const int32x4_t sl = Lat16 ? vshlq_n_s32(ql, 8) : ql;
            const int32x4_t sr = Lat16 ? vshlq_n_s32(qr, 8) : qr;
            storeStereoInt24x4(dst, vreinterpretq_u32_s32(sl), vreinterpretq_u32_s32(sr));
            dst += 24;
        } else {
            constexpr int kShift = Lat16 ? 16 : 8;
            const int32x4x2_t z32{{vshlq_n_s32(ql, kShift), vshlq_n_s32(qr, kShift)}};
            vst2q_s32(reinterpret_cast<int32_t*>(dst), z32);
            dst += 32;
        }
    }
    for (; i < frames; ++i) {
        const float sl = Planar ? left[i] : left[i * 2];
        const float sr = Planar ? right[i] : left[i * 2 + 1];
        const int32_t il = static_cast<int32_t>(std::llrint(std::max(kMin, std::min(kMax, sl * kScale))));
        const int32_t ir = static_cast<int32_t>(std::llrint(std::max(kMin, std::min(kMax, sr * kScale))));
        if constexpr (Lat16) {
            i16L[i] = static_cast<int16_t>(il);
            i16R[i] = static_cast<int16_t>(ir);
        }
        constexpr int kShift = Bytes == 2 ? 0 : (Lat16 ? (Bytes == 3 ? 8 : 16) : (Bytes == 3 ? 0 : 8));
        quantap::pcm::storeBytes(dst, il << kShift, Bytes);
        quantap::pcm::storeBytes(dst + Bytes, ir << kShift, Bytes);
        dst += 2 * Bytes;
    }
}

template <bool Lat16>
bool tryPackExactFloatStereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int bytes,
    int16_t* i16L,
    int16_t* i16R,
    uint8_t* out) QUANTAP_RT {
    const bool planar = leftStride == 1 && rightStride == 1;
    const bool interleaved = leftStride == 2 && rightStride == 2 && right == left + 1;
    if (!planar && !interleaved) return false;
    if (planar) {
        if constexpr (Lat16) {
            if (bytes <= 2) {
                packExactFloatStereoNeon<true, true, 2>(left, right, frames, i16L, i16R, out);
                return true;
            }
        }
        if (bytes == 3) {
            packExactFloatStereoNeon<true, Lat16, 3>(left, right, frames, i16L, i16R, out);
            return true;
        }
        packExactFloatStereoNeon<true, Lat16, 4>(left, right, frames, i16L, i16R, out);
        return true;
    }
    if constexpr (Lat16) {
        if (bytes <= 2) {
            packExactFloatStereoNeon<false, true, 2>(left, right, frames, i16L, i16R, out);
            return true;
        }
    }
    if (bytes == 3) {
        packExactFloatStereoNeon<false, Lat16, 3>(left, right, frames, i16L, i16R, out);
        return true;
    }
    packExactFloatStereoNeon<false, Lat16, 4>(left, right, frames, i16L, i16R, out);
    return true;
}

} // namespace

static inline void restoreExactSample(float sample, int bytes, uint8_t* dst) QUANTAP_RT {
    if (!(std::fabs(sample) <= 1.0f)) return;
    const double x = static_cast<double>(sample);
    const double s16 = x * quantap::pcm::kInt16FullScale;
    if (s16 == std::trunc(s16)) {
        int32_t word = static_cast<int32_t>(s16);
        if (word > 32767) word = 32767;
        if (word < -32768) word = -32768;
        if (bytes == 3)
            word <<= 8;
        else if (bytes >= 4)
            word <<= 16;
        quantap::pcm::storeBytes(dst, word, bytes);
        return;
    }
    if (bytes >= 3) {
        const double s24 = x * quantap::pcm::kInt24FullScale;
        if (s24 == std::trunc(s24)) {
            int32_t word = static_cast<int32_t>(s24);
            if (word > 8388607) word = 8388607;
            if (word < -8388608) word = -8388608;
            if (bytes >= 4) word <<= 8;
            quantap::pcm::storeBytes(dst, word, bytes);
        }
    }
}

static void restoreExactSamples(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int bytes,
    uint8_t* out) QUANTAP_RT {
    for (int i = 0; i < frames; i++) {
        restoreExactSample(left[(ptrdiff_t)i * leftStride], bytes, out + (ptrdiff_t)i * 2 * bytes);
        restoreExactSample(right[(ptrdiff_t)i * rightStride], bytes, out + ((ptrdiff_t)i * 2 + 1) * bytes);
    }
}

void packFloatCore(
    PathDither* dither,
    float* scratch,
    int16_t* i16L,
    int16_t* i16R,
    int32_t* i32L,
    int32_t* i32R,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int outBPS,
    uint8_t* out) QUANTAP_RT {
    if (dither == nullptr || scratch == nullptr || i16L == nullptr || i16R == nullptr || i32L == nullptr || i32R == nullptr || left == nullptr || right == nullptr || out == nullptr || frames <= 0 || leftStride <= 0 || rightStride <= 0) {
        return;
    }
    bool mono = left == right && leftStride == rightStride;
    PathGrid block = classifyStereo(left, leftStride, right, rightStride, frames);
    int pipeBits = 8 * std::max(std::min(outBPS, 4), 2);
    int bytes = std::max(std::min(outBPS, 4), 2);
    bool vectorExact = block == kLat16 || (block == kLat24 && pipeBits >= 24);
    if (!vectorExact) {
        const int blockID = block == kLat24 ? kBlock24 : kBlockOff;
        const bool pack24ThenShift = blockID == kBlockOff && pipeBits >= 32;
        const QuantapSRCGrid grid = quantap_src_grid_of(pack24ThenShift ? 3 : bytes);
        quantap::dither_pack::packStridedFloat(
            &dither->state,
            &dither->prevL,
            &dither->prevR,
            left,
            leftStride,
            right,
            rightStride,
            frames,
            grid,
            bytes,
            pack24ThenShift,
            out);
        restoreExactSamples(left, leftStride, right, rightStride, frames, bytes, out);
        return;
    }
    if (block == kLat16) {
        if (!mono && tryPackExactFloatStereo<true>(left, leftStride, right, rightStride, frames, bytes, i16L, i16R, out)) {
            return;
        }
        quantap_tap_convert_int16(left, leftStride, frames, scratch, i16L);
        const int16_t* rPtr = i16L;
        if (!mono) {
            quantap_tap_convert_int16(right, rightStride, frames, scratch, i16R);
            rPtr = i16R;
        }
        if (bytes <= 2)
            zipInt16(i16L, rPtr, frames, out);
        else if (bytes == 3)
            pack16in24(i16L, rPtr, frames, out);
        else
            pack16in32(i16L, rPtr, frames, out);
        return;
    }
    if (!mono && tryPackExactFloatStereo<false>(left, leftStride, right, rightStride, frames, bytes, nullptr, nullptr, out)) {
        return;
    }
    quantap_tap_convert_int24(left, leftStride, frames, scratch, i32L);
    bool mono24 = mono;
    if (!mono) quantap_tap_convert_int24(right, rightStride, frames, scratch, i32R);
    if (bytes == 3)
        packInt24(i32L, i32R, frames, mono24, out);
    else
        quantap_tap_pack_int32_shift(i32L, i32R, frames, mono24 ? 1 : 0, out);
}

int tapSourceBits(const QuantapTapSourceFormat* format) {
    if (format == nullptr) return 0;
    if (format->isFloat != 0) return 0;
    switch (format->containerBytes) {
    case 2:
        return 16;
    case 3:
        return 24;
    case 4:
        if (format->bitsPerChannel <= 16) return 16;
        return format->bitsPerChannel == 24 ? 24 : 32;
    default:
        return 0;
    }
}

/// One TAP sample as an exact double on a full scale of 1. Integer words
/// divide by their own 2ⁿ⁻¹ — never through `float`, which drops an int32
/// source's low eight bits.
static double tapSourceRead(
    const QuantapTapSourceFormat& format,
    const void* left,
    const void* right,
    const void* interleaved,
    int frame,
    int channel) {
    const uint8_t* src = nullptr;
    ptrdiff_t index = 0;
    if (format.isNonInterleaved != 0) {
        const void* plane = channel == 0 ? left : (right != nullptr ? right : left);
        src = (const uint8_t*)plane;
        index = frame;
    } else {
        src = (const uint8_t*)interleaved;
        int channels = std::max(format.channels, 1);
        index = (ptrdiff_t)frame * channels + std::min(channel, channels - 1);
    }
    if (src == nullptr) return 0;
    ptrdiff_t offset = index * std::max(format.containerBytes, 1);
    if (format.isFloat != 0) {
        if (format.containerBytes >= 8) {
            double v = 0;
            std::memcpy(&v, src + offset, sizeof(double));
            return v;
        }
        float v = 0;
        std::memcpy(&v, src + offset, sizeof(float));
        return (double)v;
    }
    switch (format.containerBytes) {
    case 4:
        if (format.bitsPerChannel <= 16) {
            return (double)quantap::pcm::loadNativeGrid(src + offset, 4, 16, format.alignedHigh != 0) / quantap::pcm::kInt16FullScale;
        }
        if (format.bitsPerChannel == 24) {
            return (double)loadInt24Word(src + offset, 4, format.alignedHigh != 0) / quantap::pcm::kInt24FullScale;
        }
        return (double)quantap::pcm::loadNative(src + offset, 4) / quantap::pcm::kInt32FullScale;
    case 3:
        return (double)quantap::pcm::loadNative(src + offset, 3) / quantap::pcm::kInt24FullScale;
    case 2:
        return (double)quantap::pcm::loadNative(src + offset, 2) / quantap::pcm::kInt16FullScale;
    default:
        return 0;
    }
}

extern "C" {

extern "C" int32_t quantap_grid_word(
    double x,
    int block,
    int pipeBytes,
    uint32_t* ditherState,
    double* prevL,
    double* prevR,
    int channel) {
    return gridPackWord(x, block, pipeBytes, ditherState, prevL, prevR, channel);
}

extern "C" int quantap_grid_of_double(double x) {
    return gridOfValue(x, true);
}

extern "C" int quantap_grid_of_source_float(float x) {
    return gridOfValue((double)x, false);
}

extern "C" int quantap_grid_join(int a, int b) {
    return gridJoin(a, b);
}

extern "C" int quantap_grid_classify_float(const float* src, int stride, int count) {
    return classifyBlockFloat(src, stride, count);
}

extern "C" int quantap_grid_classify_stereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames) {
    return classifyBlockStereo(left, leftStride, right, rightStride, frames);
}

extern "C" int quantap_tap_source_bits(const QuantapTapSourceFormat* format) {
    return tapSourceBits(format);
}

extern "C" double quantap_tap_source_read(
    const QuantapTapSourceFormat* format,
    const void* left,
    const void* right,
    const void* interleaved,
    int frame,
    int channel) {
    if (format == nullptr) return 0;
    return tapSourceRead(*format, left, right, interleaved, frame, channel);
}

extern "C" QuantapDACFillPeaks quantap_tap_pack_generic(
    const QuantapTapSourceFormat* format,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint32_t* ditherState,
    double* ditherPrevL,
    double* ditherPrevR,
    uint8_t* out) {
    QuantapDACFillPeaks peaks;
    peaks.peakL = 0;
    peaks.peakR = 0;
    if (format == nullptr || out == nullptr || frames <= 0 || outChannels <= 0) return peaks;
    const QuantapTapSourceFormat f = *format;
    // Exact int16 / int32 → pipe (same width or int16 widen). No dither.
    if (tryPackIntegerExact(f, left, right, interleaved, frames, outBPS, outChannels, out, &peaks)) {
        return peaks;
    }
    // One `tapSourceRead` per sample into a stack scratch, then classify + pack
    // from that buffer. Live slices stay ≤ kMaxSliceFrames × 2; oversized
    // diagnostic packs use a two-pass source walk — never a heap vector.
    const int sampleCount = frames * outChannels;
    constexpr int kGenericScratch = kMaxSliceFrames * 2;
    double stackSamples[kGenericScratch];
    const bool useStack = sampleCount <= kGenericScratch;
    int block = kBlock16;
    double peakL = 0;
    double peakR = 0;
    bool sourceIsFloat32 = f.isFloat != 0 && f.containerBytes < 8;
    const bool widened = useStack && tap_generic_source::loadDoubles(
                                         f, left, right, interleaved, frames, outChannels, stackSamples);
    int idx = 0;
    for (int frame = 0; frame < frames; frame++) {
        for (int ch = 0; ch < outChannels; ch++) {
            double x = widened ? stackSamples[idx] : tapSourceRead(f, left, right, interleaved, frame, ch);
            if (useStack && !widened) stackSamples[idx] = x;
            idx++;
            double magnitude = std::isfinite(x) ? std::fabs(x) : 0.0;
            if ((ch & 1) == 0) {
                if (magnitude > peakL) peakL = magnitude;
            } else if (magnitude > peakR) {
                peakR = magnitude;
            }
            int sample = sourceIsFloat32
                             ? gridOfValue((double)(float)x, false)
                             : gridOfValue(x, true);
            block = gridJoin(block, sample);
        }
    }
    QuantapSRCGrid pipe = quantap_src_grid_of(outBPS);
    uint8_t* p = out;
    idx = 0;
    for (int frame = 0; frame < frames; frame++) {
        for (int ch = 0; ch < outChannels; ch++) {
            double x = useStack ? stackSamples[idx++] : tapSourceRead(f, left, right, interleaved, frame, ch);
            int32_t word = gridPackWord(x, block, pipe.bytes, ditherState, ditherPrevL, ditherPrevR, ch & 1);
            quantap_src_pack_write(word, pipe.bytes, p);
            p += pipe.bytes;
        }
    }
    peaks.peakL = (float)peakL;
    peaks.peakR = outChannels > 1 ? (float)peakR : (float)peakL;
    return peaks;
}

extern "C" void quantap_tap_pack_float(
    const float* left, int leftStride,
    const float* right, int rightStride,
    int frames, int outBPS,
    float* scratch, int16_t* i16L, int16_t* i16R, int32_t* i32L, int32_t* i32R,
    uint32_t* ditherState, double* ditherPrevL, double* ditherPrevR,
    uint8_t* out) QUANTAP_RT {
    if (ditherState == nullptr || ditherPrevL == nullptr || ditherPrevR == nullptr) return;
    PathDither dither;
    dither.state = *ditherState;
    dither.prevL = *ditherPrevL;
    dither.prevR = *ditherPrevR;
    packFloatCore(&dither, scratch, i16L, i16R, i32L, i32R,
                  left, leftStride, right, rightStride, frames, outBPS, out);
    *ditherState = dither.state;
    *ditherPrevL = dither.prevL;
    *ditherPrevR = dither.prevR;
}

} // extern "C"
