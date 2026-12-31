#pragma clang fp contract(off)
#include "PCMRateConverterInternal.hpp"
#include "AudioDeadlineShared.h"
#include "QuantapPCMWord.hpp"
#include "QuantapDitherPack.hpp"

#include <arm_neon.h>
#include <Accelerate/Accelerate.h>

extern "C" {

int quantap_src_converter_current_matches(const QuantapSRC* converter, double inRate, double outRate) {
    if (converter == nullptr) return 0;
    quantap::support::UnfairLockGuard guard(converter->lock);
    if (converter->stream == nullptr || converter->stream->table == nullptr) return 0;
    return quantap_src_table_kernel_matches(converter->stream->table, inRate, outRate);
}

QuantapSRCGrid quantap_src_grid_of(int outBPS) {
    int bytes = outBPS;
    if (bytes > 4) bytes = 4;
    if (bytes < 2) bytes = 2;
    QuantapSRCGrid grid;
    grid.bytes = bytes;
    if (bytes == 2) {
        grid.scale = quantap::pcm::kInt16FullScale;
        grid.minValue = quantap::pcm::kInt16MinD;
        grid.maxValue = quantap::pcm::kInt16MaxD;
    } else if (bytes == 3) {
        grid.scale = quantap::pcm::kInt24FullScale;
        grid.minValue = quantap::pcm::kInt24MinD;
        grid.maxValue = quantap::pcm::kInt24MaxD;
    } else {
        grid.scale = quantap::pcm::kInt32FullScale;
        grid.minValue = quantap::pcm::kInt32MinD;
        grid.maxValue = quantap::pcm::kInt32MaxD;
    }
    return grid;
}

int32_t quantap_src_pack_word(double x, QuantapSRCGrid grid, double dither) {
    double s = std::isfinite(x) ? x : 0;
    double d = std::isfinite(dither) ? dither : 0;
    double y = std::round(s * grid.scale + d);
    if (y > grid.maxValue) y = grid.maxValue;
    if (y < grid.minValue) y = grid.minValue;
    return (int32_t)y;
}

void quantap_src_pack_write(int32_t word, int bytes, uint8_t* out) {
    if (out == nullptr || bytes < 2) return;
    quantap::pcm::storeBytes(out, word, bytes);
}

QuantapSRCPeaks quantap_src_pack(
    const double* interleaved,
    int frames,
    int outBPS,
    QuantapSRCHPTPDF* dither,
    uint8_t* out) {
    QuantapSRCPeaks peaks;
    peaks.peakL = 0;
    peaks.peakR = 0;
    if (interleaved == nullptr || out == nullptr || dither == nullptr) return peaks;
    if (frames <= 0) return peaks;
    QuantapSRCGrid grid = quantap_src_grid_of(outBPS);
    float64x2_t maxL = vdupq_n_f64(0.0);
    float64x2_t maxR = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 2 <= frames; i += 2) {
        const float64x2x2_t s = vld2q_f64(interleaved + static_cast<size_t>(i) * 2);
        maxL = vmaxq_f64(maxL, vabsq_f64(s.val[0]));
        maxR = vmaxq_f64(maxR, vabsq_f64(s.val[1]));
    }
    double peakL = vmaxvq_f64(maxL);
    double peakR = vmaxvq_f64(maxR);
    for (; i < frames; ++i) {
        const double al = std::fabs(interleaved[i * 2]);
        const double ar = std::fabs(interleaved[i * 2 + 1]);
        if (al > peakL) peakL = al;
        if (ar > peakR) peakR = ar;
    }
    quantap::dither_pack::packInterleavedDouble(
        &dither->state, &dither->prevL, &dither->prevR, interleaved, frames, grid, out);
    peaks.peakL = (float)(std::isfinite(peakL) ? peakL : 0);
    peaks.peakR = (float)(std::isfinite(peakR) ? peakR : 0);
    return peaks;
}

void quantap_ir_copy_float(const float* src, double* dst, int count) {
    if (src == nullptr || dst == nullptr || count <= 0) return;
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const float32x4_t f = vld1q_f32(src + i);
        vst1q_f64(dst + i, vcvt_f64_f32(vget_low_f32(f)));
        vst1q_f64(dst + i + 2, vcvt_f64_f32(vget_high_f32(f)));
    }
    for (; i < count; ++i)
        dst[i] = static_cast<double>(src[i]);
}
} // extern "C"
