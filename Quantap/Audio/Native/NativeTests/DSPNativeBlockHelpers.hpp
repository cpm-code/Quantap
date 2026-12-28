#pragma once

#include "AudioDeadlineShared.h"
#include "DSPBlockXInternal.h"
#include "DSPNativeQuantizerHelpers.hpp"
#include "DSPBlock.h"
#include <Accelerate/Accelerate.h>
#include "DSPQuantizer.h"
#include "InterpolatorDSP.h"
#include "DSPTruePeakLimiter.h"
#include "UpsamplerDSP.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace dsp_native_test {

struct TestDSPPipeline {
    QuantapInterpolator* upL = nullptr;
    QuantapInterpolator* upR = nullptr;
    QuantapDSPQuantizerState* quantizer = nullptr;
    QuantapDSPTruePeakLimiterState* limiter = nullptr;
    QuantapDSPBlock* block = nullptr;
    int blockFrames = 0;
    int multiplier = 0;

    ~TestDSPPipeline() {
        if (block) {
            quantap_dsp_block_destroy(block);
        }
        if (upL) {
            quantap_interpolator_destroy(upL);
        }
        if (upR) {
            quantap_interpolator_destroy(upR);
        }
        if (quantizer) {
            quantap_dsp_quantizer_state_destroy(quantizer);
        }
        if (limiter) {
            quantap_dsp_true_peak_limiter_state_destroy(limiter);
        }
    }

    bool arm(int frames, int filterLength, int mult, double sampleRate, bool truePeak) {
        blockFrames = frames;
        multiplier = mult;
        const int L = mult > 0 ? mult : 1;
        const int taps = filterLength;
        if (taps < 3) {
            return false;
        }
        std::vector<double> kernel((size_t)taps, 0.0);
        const double cutoff = 1.0 / (double)L;
        quantap_dsp_make_hann_sinc(kernel.data(), taps, L, cutoff);
        quantap_dsp_make_minimum_phase(kernel.data(), (long)taps);
        upL = quantap_interpolator_create(taps, frames, L);
        upR = quantap_interpolator_create(taps, frames, L);
        if (upL == nullptr || upR == nullptr) {
            return false;
        }
        if (quantap_interpolator_load_kernel(upL, kernel.data(), taps) == 0 ||
            quantap_interpolator_load_kernel(upR, kernel.data(), taps) == 0) {
            return false;
        }
        quantizer = quantap_dsp_quantizer_create(kQuantizerSeed);
        limiter = quantap_dsp_true_peak_limiter_create();
        if (quantizer == nullptr || limiter == nullptr) {
            return false;
        }
        quantap_dsp_quantizer_state_set_dither(quantizer, quantapDitherModeHPTPDFShaped);
        QuantapRenderBuild build{};
        build.mode = 0;
        block = quantap_dsp_block_create(
            frames,
            L,
            sampleRate,
            24,
            truePeak ? 1 : 0,
            0.0,
            quantapDitherModeHPTPDFShaped,
            quantap_interpolator_raw(upL),
            quantap_interpolator_raw(upR),
            quantizer,
            limiter,
            nullptr,
            &build);
        return block != nullptr;
    }

    int outFrames() const { return blockFrames * multiplier; }
    int packedBytes() const { return outFrames() * 6; }
};

inline void tapConvertInt24(const float* src, int stride, int count, int32_t* dest) {
    std::vector<float> scratch((size_t)count);
    float scale = 8388608.f;
    float lo = -8388608.f;
    float hi = 8388607.f;
    vDSP_vsmul(src, stride, &scale, scratch.data(), 1, (vDSP_Length)count);
    vDSP_vclip(scratch.data(), 1, &lo, &hi, scratch.data(), 1, (vDSP_Length)count);
    vDSP_vfixr32(scratch.data(), 1, dest, 1, (vDSP_Length)count);
}

inline void wordsFromSineGrid(int frames, std::vector<float>& src, std::vector<int32_t>& words) {
    src.resize((size_t)frames * 2);
    const double omega = 2.0 * M_PI * 997.0 / kPCMRate44100;
    for (int i = 0; i < frames; ++i) {
        const float x = (float)(0.2 * std::sin(omega * (double)i));
        src[(size_t)i * 2] = x;
        src[(size_t)i * 2 + 1] = x;
    }
    std::vector<int32_t> left((size_t)frames);
    std::vector<int32_t> right((size_t)frames);
    tapConvertInt24(src.data(), 2, frames, left.data());
    tapConvertInt24(src.data() + 1, 2, frames, right.data());
    words.resize((size_t)frames * 2);
    for (int i = 0; i < frames; ++i) {
        words[(size_t)i * 2] = left[(size_t)i] << 8;
        words[(size_t)i * 2 + 1] = right[(size_t)i] << 8;
    }
}

inline void snappedFloatFromWords(const std::vector<int32_t>& words, int frames, std::vector<float>& out) {
    out.resize((size_t)frames * 2);
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = (float)((double)words[i] / kScale32);
    }
}

} // namespace dsp_native_test
