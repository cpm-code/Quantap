#include "DSPToneGraphicFFTInternal.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>

#if QUANTAP_TEST_HOOKS
static int gFailRightGraphicSetup = 0;
static int gFailGraphicFFTCreate = 0;

extern "C" void quantap_dsp_tone_graphic_fft_test_fail_right_setup(int on) {
    gFailRightGraphicSetup = on;
}

extern "C" void quantap_dsp_tone_graphic_fft_test_fail_create(int on) {
    gFailGraphicFFTCreate = on;
}
#endif

void QuantapDSPToneGraphicFFT::runMono(double* samples, int frames) {
    if (samples == nullptr || frames <= 0) return;
    if (taps == 1) {
        vDSP_vsmulD(samples, 1, &gain, samples, 1, static_cast<vDSP_Length>(frames));
        return;
    }
    int done = 0;
    while (done < frames) {
        const int count = std::min(block, frames - done);
        chunk(0, samples + done, count);
        done += count;
    }
}

void QuantapDSPToneGraphicFFT::processOnCaller(double* left, double* right, int frames) {
    if (left == nullptr || right == nullptr || frames <= 0) return;
    if (taps == 1) {
        vDSP_vsmulD(left, 1, &gain, left, 1, static_cast<vDSP_Length>(frames));
        vDSP_vsmulD(right, 1, &gain, right, 1, static_cast<vDSP_Length>(frames));
        return;
    }
    int done = 0;
    while (done < frames) {
        const int count = std::min(block, frames - done);
        chunk(0, left + done, count);
        chunk(1, right + done, count);
        done += count;
    }
}

void QuantapDSPToneGraphicFFT::process(double* left, double* right, int frames) {
    if (taps == 1) {
        processOnCaller(left, right, frames);
        return;
    }
    int done = 0;
    while (done < frames) {
        const int count = std::min(block, frames - done);
        double* l = left + done;
        double* r = right + done;
        if (graphicSerial() || rangesOverlap(l, r, count) || !graphicPost(this, 0, r, count))
            processOnCaller(l, r, count);
        else {
            chunk(0, l, count);
            graphicWait();
        }
        done += count;
    }
}

extern "C" QuantapDSPToneGraphicFFT* quantap_dsp_tone_graphic_fft_create(const double* ir, int taps, int blockFrames) {
    if (ir == nullptr || taps <= 0 || blockFrames <= 0) return nullptr;
#if QUANTAP_TEST_HOOKS
    if (gFailGraphicFFTCreate != 0) return nullptr;
#endif
    auto g = std::unique_ptr<QuantapDSPToneGraphicFFT>(new (std::nothrow) QuantapDSPToneGraphicFFT());
    if (!g) return nullptr;
    g->taps = taps;
    g->block = blockFrames;
    const bool isPow2Block = blockFrames >= 256 && (blockFrames & (blockFrames - 1)) == 0;
    const int64_t twoBlock = static_cast<int64_t>(blockFrames) * 2;
    const int64_t linearNeed = static_cast<int64_t>(blockFrames) + static_cast<int64_t>(taps) - 1;
    g->partitioned = isPow2Block && static_cast<int64_t>(taps) > twoBlock;
    if (g->partitioned) {
        if (twoBlock > (1LL << 29)) return nullptr;
        g->numParts = static_cast<int>((static_cast<int64_t>(taps) + blockFrames - 1) / blockFrames);
        g->n = static_cast<int>(twoBlock);
        int log2n = 1;
        while (log2n < 30 && (1 << log2n) < g->n) ++log2n;
        if (log2n >= 30 || (1 << log2n) < g->n) return nullptr;
        g->log2n = log2n;
    } else {
        g->numParts = 1;
        // The FFT holds block + taps − 1 so the linear convolution does not wrap.
        if (linearNeed > (1LL << 29)) return nullptr;
        const int need = std::max(static_cast<int>(linearNeed), 2);
        int log2n = 1;
        while (log2n < 30 && (1 << log2n) < need) ++log2n;
        if (log2n >= 30 || (1 << log2n) < need) return nullptr;
        g->log2n = log2n;
        g->n = 1 << log2n;
    }
    g->half = g->n / 2;
    if (taps > 1) {
        g->channel[0].setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(g->log2n), kFFTRadix2);
        if (g->channel[0].setup == nullptr) return nullptr;
#if QUANTAP_TEST_HOOKS
        if (gFailRightGraphicSetup == 0)
#endif
            g->channel[1].setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(g->log2n), kFFTRadix2);
        if (g->channel[1].setup == nullptr) return nullptr;
    }
    try {
        const auto half = static_cast<size_t>(g->half);
        const auto width = static_cast<size_t>(g->n);
        const auto parts = static_cast<size_t>(g->numParts);
        g->kernelRe.assign(half * parts, 0.0);
        g->kernelIm.assign(half * parts, 0.0);
        g->channel[0].specRe.assign(half, 0.0);
        g->channel[0].specIm.assign(half, 0.0);
        g->channel[0].padded.assign(width, 0.0);
        if (g->partitioned) {
            g->channel[0].fdlRe.assign(half * parts, 0.0);
            g->channel[0].fdlIm.assign(half * parts, 0.0);
            g->channel[0].partInput.assign(width, 0.0);
        }
        if (taps > 1) {
            g->channel[1].specRe.assign(half, 0.0);
            g->channel[1].specIm.assign(half, 0.0);
            g->channel[1].padded.assign(width, 0.0);
            if (g->partitioned) {
                g->channel[1].fdlRe.assign(half * parts, 0.0);
                g->channel[1].fdlIm.assign(half * parts, 0.0);
                g->channel[1].partInput.assign(width, 0.0);
            }
        }
        const size_t tailN = g->partitioned ? static_cast<size_t>(blockFrames) : static_cast<size_t>(std::max(taps - 1, 0));
        g->tailL.assign(tailN, 0.0);
        g->tailR.assign(tailN, 0.0);
    } catch (...) {
        return nullptr;
    }
    g->loadKernel(ir);
    if (taps > 1) ensureFan();
    return g.release();
}

extern "C" void quantap_dsp_tone_graphic_fft_destroy(QuantapDSPToneGraphicFFT* g) {
    auto owned = std::unique_ptr<QuantapDSPToneGraphicFFT>(g);
}

extern "C" int quantap_dsp_tone_graphic_fft_load(QuantapDSPToneGraphicFFT* g, const double* ir, int taps) {
    if (g == nullptr || ir == nullptr || taps != g->taps) return 0;
    g->loadKernel(ir);
    return 1;
}

extern "C" void quantap_dsp_tone_graphic_fft_reset(QuantapDSPToneGraphicFFT* g) {
    if (g != nullptr) g->reset();
}

extern "C" void quantap_dsp_tone_graphic_fft_process(
    QuantapDSPToneGraphicFFT* g, double* left, double* right, int frames) {
    if (g == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    g->process(left, right, frames);
}

extern "C" void quantap_dsp_tone_graphic_fft_process_on_caller(
    QuantapDSPToneGraphicFFT* g, double* left, double* right, int frames) {
    if (g == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    g->processOnCaller(left, right, frames);
}

extern "C" void quantap_dsp_tone_graphic_fft_process_mono(
    QuantapDSPToneGraphicFFT* g, double* samples, int frames) {
    if (g == nullptr || samples == nullptr || frames <= 0) return;
    g->runMono(samples, frames);
}

extern "C" void quantap_dsp_tone_graphic_fft_process_pair(
    QuantapDSPToneGraphicFFT* leftEngine,
    QuantapDSPToneGraphicFFT* rightEngine,
    double* left,
    double* right,
    int frames) {
    if (leftEngine == nullptr || rightEngine == nullptr || left == nullptr || right == nullptr || frames <= 0) {
        return;
    }
    if (leftEngine == rightEngine || graphicSerial() || rangesOverlap(left, right, frames) ||
        !graphicPost(rightEngine, 1, right, frames)) {
        leftEngine->runMono(left, frames);
        rightEngine->runMono(right, frames);
        return;
    }
    leftEngine->runMono(left, frames);
    graphicWait();
}

extern "C" int quantap_dsp_tone_graphic_fft_taps(const QuantapDSPToneGraphicFFT* g) {
    return g != nullptr ? g->taps : 0;
}

extern "C" int quantap_dsp_tone_graphic_fft_block_frames(const QuantapDSPToneGraphicFFT* g) {
    return g != nullptr ? g->block : 0;
}

extern "C" int quantap_dsp_tone_graphic_fft_size(const QuantapDSPToneGraphicFFT* g) {
    return g != nullptr ? g->n : 0;
}
