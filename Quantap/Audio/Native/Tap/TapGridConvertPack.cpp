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
        return;
    }
    if (block == kLat16) {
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
    if (useStack) {
        const bool widened = tap_generic_source::loadDoubles(
            f, left, right, interleaved, frames, outChannels, stackSamples);
        int idx = 0;
        for (int frame = 0; frame < frames; frame++) {
            for (int ch = 0; ch < outChannels; ch++) {
                double x = widened ? stackSamples[idx] : tapSourceRead(f, left, right, interleaved, frame, ch);
                if (!widened) stackSamples[idx] = x;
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
                double x = stackSamples[idx++];
                int32_t word = gridPackWord(x, block, pipe.bytes, ditherState, ditherPrevL, ditherPrevR, ch & 1);
                quantap_src_pack_write(word, pipe.bytes, p);
                p += pipe.bytes;
            }
        }
    } else {
        for (int frame = 0; frame < frames; frame++) {
            for (int ch = 0; ch < outChannels; ch++) {
                double x = tapSourceRead(f, left, right, interleaved, frame, ch);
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
        for (int frame = 0; frame < frames; frame++) {
            for (int ch = 0; ch < outChannels; ch++) {
                double x = tapSourceRead(f, left, right, interleaved, frame, ch);
                int32_t word = gridPackWord(x, block, pipe.bytes, ditherState, ditherPrevL, ditherPrevR, ch & 1);
                quantap_src_pack_write(word, pipe.bytes, p);
                p += pipe.bytes;
            }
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
