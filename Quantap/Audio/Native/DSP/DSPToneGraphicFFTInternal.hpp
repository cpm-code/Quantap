#pragma once

#include "DSPToneEQ.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cstring>
#include <vector>

struct ChannelFFT {
    FFTSetupD setup = nullptr;
    std::vector<double> padded;
    std::vector<double> specRe;
    std::vector<double> specIm;
};

struct QuantapDSPToneGraphicFFT {
    int taps = 0;
    int block = 0;
    int log2n = 0;
    int n = 0;
    int half = 0;
    ChannelFFT channel[2];
    std::vector<double> kernelRe;
    std::vector<double> kernelIm;
    std::vector<double> tailL;
    std::vector<double> tailR;
    double gain = 1.0;

    QuantapDSPToneGraphicFFT() = default;
    QuantapDSPToneGraphicFFT(const QuantapDSPToneGraphicFFT&) = delete;
    QuantapDSPToneGraphicFFT& operator=(const QuantapDSPToneGraphicFFT&) = delete;

    ~QuantapDSPToneGraphicFFT() {
        for (ChannelFFT& lane : channel) {
            if (lane.setup != nullptr) vDSP_destroy_fftsetupD(lane.setup);
        }
    }

    ChannelFFT& laneFor(int which) {
        if (which != 0 && channel[1].setup != nullptr) return channel[1];
        return channel[0];
    }

    /// Kernel spectrum with 1 / (4N) folded in (see `quantap_dsp_tone_graphic_fft_load`).
    void loadKernel(const double* ir) {
        gain = ir[0];
        if (taps == 1) return;
        ChannelFFT& lane = channel[0];
        std::fill(lane.padded.begin(), lane.padded.end(), 0.0);
        std::memcpy(lane.padded.data(), ir, static_cast<size_t>(taps) * sizeof(double));
        DSPDoubleSplitComplex k{kernelRe.data(), kernelIm.data()};
        vDSP_ctozD(
            reinterpret_cast<const DSPDoubleComplex*>(lane.padded.data()),
            2,
            &k,
            1,
            static_cast<vDSP_Length>(half));
        vDSP_fft_zripD(lane.setup, &k, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
        const double scale = 1.0 / (4.0 * static_cast<double>(n));
        vDSP_vsmulD(kernelRe.data(), 1, &scale, kernelRe.data(), 1, static_cast<vDSP_Length>(half));
        vDSP_vsmulD(kernelIm.data(), 1, &scale, kernelIm.data(), 1, static_cast<vDSP_Length>(half));
    }

    void reset() {
        std::fill(tailL.begin(), tailL.end(), 0.0);
        std::fill(tailR.begin(), tailR.end(), 0.0);
    }

    /// One chunk of `count ≤ block` frames of one channel, in place.
    void chunk(int which, double* x, int count) {
        ChannelFFT& lane = laneFor(which);
        double* tail = which == 0 ? tailL.data() : tailR.data();
        const size_t bytes = sizeof(double);
        const int histN = taps - 1;
        std::memcpy(lane.padded.data(), x, static_cast<size_t>(count) * bytes);
        vDSP_vclrD(lane.padded.data() + count, 1, static_cast<vDSP_Length>(n - count));
        DSPDoubleSplitComplex s{lane.specRe.data(), lane.specIm.data()};
        vDSP_ctozD(
            reinterpret_cast<const DSPDoubleComplex*>(lane.padded.data()),
            2,
            &s,
            1,
            static_cast<vDSP_Length>(half));
        vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
        // Bin 0 holds DC and Nyquist as two reals; zvmul would treat them as one pair.
        const double dc = s.realp[0] * kernelRe[0];
        const double nyq = s.imagp[0] * kernelIm[0];
        DSPDoubleSplitComplex k{kernelRe.data(), kernelIm.data()};
        vDSP_zvmulD(&s, 1, &k, 1, &s, 1, static_cast<vDSP_Length>(half), 1);
        s.realp[0] = dc;
        s.imagp[0] = nyq;
        vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
        vDSP_ztocD(
            &s,
            1,
            reinterpret_cast<DSPDoubleComplex*>(lane.padded.data()),
            2,
            static_cast<vDSP_Length>(half));
        // Head plus the previous tail is this chunk; the spill is the next tail.
        if (count >= histN) {
            vDSP_vaddD(lane.padded.data(), 1, tail, 1, x, 1, static_cast<vDSP_Length>(histN));
            std::memcpy(x + histN, lane.padded.data() + histN, static_cast<size_t>(count - histN) * bytes);
            std::memcpy(tail, lane.padded.data() + count, static_cast<size_t>(histN) * bytes);
        } else {
            vDSP_vaddD(lane.padded.data(), 1, tail, 1, x, 1, static_cast<vDSP_Length>(count));
            const int keep = histN - count;
            std::memmove(tail, tail + count, static_cast<size_t>(keep) * bytes);
            vDSP_vaddD(tail, 1, lane.padded.data() + count, 1, tail, 1, static_cast<vDSP_Length>(keep));
            std::memcpy(tail + keep, lane.padded.data() + histN, static_cast<size_t>(count) * bytes);
        }
    }

    void runMono(double* samples, int frames);
    void processOnCaller(double* left, double* right, int frames);
    void process(double* left, double* right, int frames);
};

bool graphicSerial();
bool rangesOverlap(const double* a, const double* b, int n);
bool graphicPost(QuantapDSPToneGraphicFFT* self, int kind, double* samples, int count);
void graphicWait();
void ensureFan();
