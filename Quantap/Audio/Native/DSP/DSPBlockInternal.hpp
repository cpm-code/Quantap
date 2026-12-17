#pragma once

#include "DSPBlock.h"
#include "DSPToneEQ.h"
#include "DSPQuantizer.h"
#include "DSPQuantizerInternal.hpp"
#include "DSPTruePeakLimiter.h"
#include "HPSSDSP.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "QuantapDither.hpp"
#include "QuantapNow.h"

#include <Accelerate/Accelerate.h>
#include <TargetConditionals.h>
#include "QuantapWake.hpp"
#include <pthread.h>
#include <sched.h>
#include <cmath>
#include <string.h>
#include <atomic>
#include <algorithm>
#include <vector>
#include "InterpolatorDSP.hpp"

extern "C" void quantap_dsp_make_minimum_phase(double* taps, long count);
extern "C" void quantap_dsp_make_kaiser_sinc(double* taps, long count, long multiplier, double cutoff);
extern "C" void quantap_dsp_make_hann_sinc(double* taps, long count, long multiplier, double cutoff);
extern "C" void quantap_dsp_apply_halfband(double* taps, long count);
extern "C" void quantap_dsp_fill_remez_or_wls(double* taps, long count, long multiplier, double cutoff);
extern "C" InterpolatorDSP* quantap_interpolator_backing(void* wrapper);
extern "C" void quantap_interpolator_reset_dsp(InterpolatorDSP* dsp);
extern "C" void quantap_fir_stereo(
    InterpolatorDSP* left, InterpolatorDSP* right,
    const double* inL, const double* inR, double* outL, double* outR);
extern "C" void quantap_fir_quad(
    InterpolatorDSP* a, InterpolatorDSP* b, InterpolatorDSP* c, InterpolatorDSP* d,
    const double* inA, const double* inB, const double* inC, const double* inD,
    double* outA, double* outB, double* outC, double* outD);
extern "C" void quantap_fir_dual(
    InterpolatorDSP* left, InterpolatorDSP* right,
    const double* inL, const double* inR,
    double* outLinL, double* outMinL, double* outLinR, double* outMinR);
static const int kMaxSOS = 40;
static const int kHistCap = 96000;
static const double kABSeconds = 0.02;
static const double kFadeSeconds = 0.05;
static const double kHistSeconds = 0.25;
static const int kMinHist = 4096;

inline int roundedFrames(double seconds, double rate) {
    double sr = rate > 0 && std::isfinite(rate) ? rate : 1;
    double n = std::round(seconds * sr);
    if (n < 1) return 1;
    if (n > 1.0e9) return 1000000000;
    return (int)n;
}

inline void prefault(void* p, size_t bytes) {
    if (p == nullptr || bytes == 0) return;
    volatile auto* page = (volatile uint8_t*)p;
    for (size_t i = 0; i < bytes; i += 4096) page[i] = 0;
    page[bytes - 1] = 0;
}

struct ToneStage {
    bool bypass = true;
    double trim = 1;
    int nSections = 0;
    std::vector<double> coeffs;
    std::vector<double> stateL;
    std::vector<double> stateR;
    std::vector<double> ir;
    /// Right-channel IR when stereo; empty shares `ir`.
    std::vector<double> irR;
    QuantapDSPToneGraphicFFT* fft = nullptr;
    QuantapDSPToneGraphicFFT* fftR = nullptr;
    bool wantFFT = true;
    std::vector<double> histL, histR, workL, workR;
    char kind[64] = "bypass";

    void setKind(const char* k) {
        if (k == nullptr) k = "bypass";
        strncpy(kind, k, sizeof(kind) - 1);
        kind[sizeof(kind) - 1] = 0;
    }

    void destroyFFT() {
        quantap_dsp_tone_graphic_fft_destroy(fft);
        fft = nullptr;
        quantap_dsp_tone_graphic_fft_destroy(fftR);
        fftR = nullptr;
    }

    static void fitDoubles(std::vector<double>& v, size_t n) {
        if (v.size() == n) {
            std::fill(v.begin(), v.end(), 0);
            return;
        }
        if (v.capacity() >= n) {
            v.resize(n, 0);
            std::fill(v.begin(), v.end(), 0);
            return;
        }
        v.assign(n, 0);
    }

    void reservePlayCaps(int blockFrames) {
        int bf = std::max(blockFrames, 1);
        int graphicTaps = quantap_tone_graphic_tap_count();
        int maxTaps = quantap_tone_graphic_max_tap_count();
        coeffs.reserve((size_t)kMaxSOS * 5);
        stateL.reserve((size_t)kMaxSOS * 4);
        stateR.reserve((size_t)kMaxSOS * 4);
        ir.reserve((size_t)std::max(maxTaps, 0));
        irR.reserve((size_t)std::max(maxTaps, 0));
        histL.reserve((size_t)std::max(graphicTaps, 0));
        histR.reserve((size_t)std::max(graphicTaps, 0));
        workL.reserve((size_t)std::max(graphicTaps, 0) + (size_t)bf);
        workR.reserve((size_t)std::max(graphicTaps, 0) + (size_t)bf);
    }

    void load(const QuantapToneBlob& blob, int blockFrames) {
        bypass = blob.bypass != 0;
        trim = blob.trimGain;
        nSections = std::max(0, std::min(blob.nSections, kMaxSOS));
        reservePlayCaps(blockFrames);
        fitDoubles(coeffs, (size_t)nSections * 5);
        if (blob.sos != nullptr && nSections > 0) {
            memcpy(coeffs.data(), blob.sos, (size_t)nSections * 5 * sizeof(double));
        }
        fitDoubles(stateL, (size_t)nSections * 4);
        fitDoubles(stateR, (size_t)nSections * 4);
        int taps = std::max(0, blob.nTaps);
        fitDoubles(ir, (size_t)taps);
        if (blob.ir != nullptr && taps > 0) memcpy(ir.data(), blob.ir, (size_t)taps * sizeof(double));
        bool stereoIR = blob.irR != nullptr && taps > 0;
        fitDoubles(irR, stereoIR ? (size_t)taps : 0);
        if (stereoIR) memcpy(irR.data(), blob.irR, (size_t)taps * sizeof(double));
        setKind(blob.kind);
        destroyFFT();
        if (wantFFT && taps > 0 && blob.ir != nullptr) {
            fft = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, std::max(blockFrames, 1));
            if (stereoIR) {
                fftR = quantap_dsp_tone_graphic_fft_create(irR.data(), taps, std::max(blockFrames, 1));
            }
            // Drop both FFTs if either setup fails so stereo IR falls back to time-domain conv.
            bool fftMissing = fft == nullptr || (stereoIR && fftR == nullptr);
            if (fftMissing) {
                destroyFFT();
            }
        }
        zeroState(blockFrames);
    }

    void zeroState(int blockFrames) {
        std::fill(stateL.begin(), stateL.end(), 0);
        std::fill(stateR.begin(), stateR.end(), 0);
        if (fft != nullptr) quantap_dsp_tone_graphic_fft_reset(fft);
        if (fftR != nullptr) quantap_dsp_tone_graphic_fft_reset(fftR);
        int histN = fft == nullptr ? std::max((int)ir.size() - 1, 0) : 0;
        int frames = std::max(blockFrames, 1);
        int extra = (fft == nullptr && (int)ir.size() > quantap_tone_graphic_tap_count()) ? frames : 0;
        int workN = histN == 0 ? 0 : histN + frames + extra;
        fitDoubles(histL, (size_t)histN);
        fitDoubles(histR, (size_t)histN);
        fitDoubles(workL, (size_t)workN);
        fitDoubles(workR, (size_t)workN);
    }

    void runSOS(double* left, double* right, int frames) {
        if (nSections <= 0 || coeffs.empty()) return;
        if ((int)stateL.size() < nSections * 4 || (int)stateR.size() < nSections * 4) return;
        quantap_dsp_tone_eq_process_sos(coeffs.data(), nSections, stateL.data(), stateR.data(), left, right, frames);
    }

    void processGraphic(double* left, double* right, int frames) {
        int taps = (int)ir.size();
        if (taps <= 0 || frames <= 0) return;
        const bool stereo = !irR.empty() && (int)irR.size() == taps;
        if (fft != nullptr) {
            if (stereo && fftR != nullptr) {
                quantap_dsp_tone_graphic_fft_process_pair(fft, fftR, left, right, frames);
            } else {
                quantap_dsp_tone_graphic_fft_process(fft, left, right, frames);
            }
            return;
        }
        int histN = std::max(taps - 1, 0);
        if ((int)histL.size() != histN || (int)histR.size() != histN) return;
        int maxFrames = (int)workL.size() - histN;
        // The long-FIR split keeps an accumulator after the input window.
        if (taps > quantap_tone_graphic_tap_count()) maxFrames /= 2;
        if (histN > 0 && maxFrames <= 0) return;
        const double* irRight = stereo ? irR.data() : ir.data();
        if (taps == 1) {
            quantap_dsp_tone_eq_process_graphic(ir.data(), taps, nullptr, nullptr, left, frames);
            quantap_dsp_tone_eq_process_graphic(irRight, taps, nullptr, nullptr, right, frames);
            return;
        }
        const int step = histN > 0 ? maxFrames : frames;
        for (int offset = 0; offset < frames; offset += step) {
            const int n = std::min(step, frames - offset);
            quantap_dsp_tone_eq_process_graphic_overlap(
                ir.data(),
                irRight,
                taps,
                histL.data(),
                histR.data(),
                workL.data(),
                workR.data(),
                left + offset,
                right + offset,
                n);
        }
    }

    void process(double* left, double* right, int frames) {
        if (frames <= 0 || bypass) return;
        if (std::fabs(trim - 1) >= 1e-12) {
            double g = trim;
            vDSP_vsmulD(left, 1, &g, left, 1, (vDSP_Length)frames);
            vDSP_vsmulD(right, 1, &g, right, 1, (vDSP_Length)frames);
        }
        if (!ir.empty()) {
            processGraphic(left, right, frames);
            return;
        }
        // Playback overlaps the two channels. The warm feed stays on runSOS.
        if (nSections <= 0 || coeffs.empty()) return;
        if ((int)stateL.size() < nSections * 4 || (int)stateR.size() < nSections * 4) return;
        quantap_dsp_tone_eq_process_sos_overlap(
            coeffs.data(), nSections, stateL.data(), stateR.data(), left, right, frames);
    }

    void warm(double* orderedL, double* orderedR, int count, int) {
        if (count <= 0 || bypass) return;
        if (!ir.empty()) {
            int histN = std::max((int)ir.size() - 1, 0);
            if (histN <= 0) return;
            int take = std::min(histN, count);
            int dst = histN - take;
            int src = count - take;
            if (std::fabs(trim - 1) >= 1e-12) {
                vDSP_vsmulD(orderedL + src, 1, &trim, orderedL + src, 1, (vDSP_Length)take);
                vDSP_vsmulD(orderedR + src, 1, &trim, orderedR + src, 1, (vDSP_Length)take);
            }
            if (fft != nullptr) {
                quantap_dsp_tone_graphic_fft_reset(fft);
                if (!irR.empty() && (int)irR.size() == (int)ir.size() && fftR != nullptr) {
                    quantap_dsp_tone_graphic_fft_reset(fftR);
                    quantap_dsp_tone_graphic_fft_process_pair(fft, fftR, orderedL + src, orderedR + src, take);
                } else {
                    quantap_dsp_tone_graphic_fft_process(fft, orderedL + src, orderedR + src, take);
                }
                return;
            }
            if ((int)histL.size() != histN) return;
            if ((int)histR.size() != histN) return;
            if (dst > 0) {
                memset(histL.data(), 0, (size_t)dst * sizeof(double));
                memset(histR.data(), 0, (size_t)dst * sizeof(double));
            }
            memcpy(histL.data() + dst, orderedL + src, (size_t)take * sizeof(double));
            memcpy(histR.data() + dst, orderedR + src, (size_t)take * sizeof(double));
            return;
        }
        if (std::fabs(trim - 1) >= 1e-12) {
            vDSP_vsmulD(orderedL, 1, &trim, orderedL, 1, (vDSP_Length)count);
            vDSP_vsmulD(orderedR, 1, &trim, orderedR, 1, (vDSP_Length)count);
        }
        runSOS(orderedL, orderedR, count);
    }

    /// History frames needed for streamed filter warm-up (0 when bypass or direct FIR).
    int warmSpan(int fill) const QUANTAP_RT {
        if (bypass || fill <= 0) return 0;
        if (ir.empty()) return fill;
        if (fft == nullptr) return 0;
        return std::min(std::max((int)ir.size() - 1, 0), fill);
    }

    void warmStart() QUANTAP_RT {
        if (ir.empty() || fft == nullptr) return;
        quantap_dsp_tone_graphic_fft_reset(fft);
        if (fftR != nullptr) quantap_dsp_tone_graphic_fft_reset(fftR);
    }

    void warmFeed(double* orderedL, double* orderedR, int count) QUANTAP_RT {
        if (count <= 0 || bypass) return;
        if (std::fabs(trim - 1) >= 1e-12) {
            vDSP_vsmulD(orderedL, 1, &trim, orderedL, 1, (vDSP_Length)count);
            vDSP_vsmulD(orderedR, 1, &trim, orderedR, 1, (vDSP_Length)count);
        }
        if (ir.empty()) {
            runSOS(orderedL, orderedR, count);
            return;
        }
        if (fft == nullptr) return;
        // Real-time feed: both channels on the caller. Same sums, no feeder wait.
        if (!irR.empty() && (int)irR.size() == (int)ir.size() && fftR != nullptr) {
            quantap_dsp_tone_graphic_fft_process_mono(fft, orderedL, count);
            quantap_dsp_tone_graphic_fft_process_mono(fftR, orderedR, count);
            return;
        }
        quantap_dsp_tone_graphic_fft_process_on_caller(fft, orderedL, orderedR, count);
    }

    int graphicIsFFT() const {
        if (ir.empty()) return wantFFT ? 1 : 0;
        return fft != nullptr ? 1 : 0;
    }

    ToneStage() = default;
    ~ToneStage() { destroyFFT(); }
    ToneStage(const ToneStage&) = delete;
    ToneStage& operator=(const ToneStage&) = delete;

    void steal(ToneStage& src) {
        bypass = src.bypass;
        trim = src.trim;
        nSections = src.nSections;
        coeffs.swap(src.coeffs);
        stateL.swap(src.stateL);
        stateR.swap(src.stateR);
        ir.swap(src.ir);
        irR.swap(src.irR);
        std::swap(fft, src.fft);
        std::swap(fftR, src.fftR);
        wantFFT = src.wantFFT;
        histL.swap(src.histL);
        histR.swap(src.histR);
        workL.swap(src.workL);
        workR.swap(src.workR);
        memcpy(kind, src.kind, sizeof(kind));
    }
};

#include "DSPBlockInternalTypes.hpp"

void dspBlockResetRT(QuantapDSPBlock* b);
void dspBlockApplyRateRT(QuantapDSPBlock* b, double sampleRate, const double* xoTaps, int xoTapCount, bool forceCrossover);
void dspBlockPack(QuantapDSPBlock* b, uint8_t* packed, float* peakL, float* peakR);
void dspBlockPackPlanar(
    QuantapDSPBlock* b, const double* outL, const double* outR, uint8_t* packed, float* peakL, float* peakR);
void dspOneXAllocate(QuantapDSPBlock* b);
void dspOneXPrepare(QuantapDSPBlock* b);
void dspOneXRelease(QuantapDSPBlock* b);
void dspOneXLimitAndPack(QuantapDSPBlock* b, uint8_t* packed, QuantapDSPNanos* nanos, float* peakL, float* peakR, uint64_t t0);
void quantapHybridLoadCrossoverRT(QuantapHybrid* h, const double* taps, int tapCount, double sampleRate);

#include "DSPBlockInternalRun.hpp"
