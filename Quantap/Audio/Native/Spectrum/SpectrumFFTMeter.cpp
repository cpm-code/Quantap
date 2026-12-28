#include "SpectrumFFTInternal.hpp"
#include "SpectrumFFTInternal.h"
#include <memory>
#include "MixPlaybackBridge.h"
#include "SpectrumPresentClock.hpp"

#include <cstddef>
#include <cstring>

QuantapSpectrumMeterKernel* quantap_spectrum_meter_create(void) {
    return std::make_unique<QuantapSpectrumMeterKernel>().release();
}

void quantap_spectrum_meter_kernel_destroy(QuantapSpectrumMeterKernel* kernel) {
    auto owned = std::unique_ptr<QuantapSpectrumMeterKernel>(kernel);
}

void quantap_spectrum_meter_kernel_reset(QuantapSpectrumMeterKernel* kernel) {
    if (kernel) {
        kernel->reset();
    }
}

void quantap_spectrum_meter_kernel_set_rate(QuantapSpectrumMeterKernel* kernel, double sampleRate) {
    if (kernel) {
        kernel->adoptRate(sampleRate);
    }
}

void quantap_spectrum_meter_kernel_push(
    QuantapSpectrumMeterKernel* kernel,
    const float* interleaved,
    int frames,
    double sampleRate,
    double rmsTauSeconds,
    int gridBits) {
    if (kernel == nullptr || interleaved == nullptr || frames <= 0) {
        return;
    }
    const double fs = std::isfinite(sampleRate) && sampleRate >= kPCMMinRate ? sampleRate : kPCMMinRate;
    if (quantap_hal_rate_matches(fs, kernel->kFs) == 0 || kernel->kFs < kPCMMinRate) {
        kernel->adoptRate(fs);
    }
    const double dt = 1.0 / fs;
    const double tau = std::isfinite(rmsTauSeconds) && rmsTauSeconds > 1e-4 ? rmsTauSeconds : 1e-4;
    const double rmsA = 1.0 - std::exp(-dt / tau);
    const double crestA = 1.0 - std::exp(-dt / kCrestTau);
    // Source Out grid max is (scale−1)/scale; float meters keep 1.0.
    const bool gridClip = gridBits == 16 || gridBits == 24;
    const double clipLevel = gridClip
                                 ? (spectrumGridScale(gridBits) - 1.0) / spectrumGridScale(gridBits)
                                 : kSampleClip;
    const double truePeakClipLevel = gridClip ? clipLevel : kTruePeakClip;
    kernel->ensureScratch(frames);
    double* planarL = kernel->planarL.data();
    double* planarR = kernel->planarR.data();
    double* tpL = kernel->truePeakL.data();
    double* tpR = kernel->truePeakR.data();
    // Widen via Accelerate (NEON), scrub NaN/Inf; EMAs/K-weighting stay serial per sample.
    const vDSP_Length n = static_cast<vDSP_Length>(frames);
    vDSP_vspdp(interleaved, 2, planarL, 1, n);
    vDSP_vspdp(interleaved + 1, 2, planarR, 1, n);
    spectrumScrubNonFinite(planarL, frames);
    spectrumScrubNonFinite(planarR, frames);
    kernel->tpL.pushBlock(planarL, frames, tpL, kernel->truePeakWork.data());
    kernel->tpR.pushBlock(planarR, frames, tpR, kernel->truePeakWork.data());
    // Hoist K-weighting biquad states into NEON registers across the frame loop.
    const double sb0 = kernel->kShelfL.b0;
    const double sb1 = kernel->kShelfL.b1;
    const double sb2 = kernel->kShelfL.b2;
    const double sa1 = -kernel->kShelfL.a1;
    const double sa2 = -kernel->kShelfL.a2;
    const double hb0 = kernel->kHPL.b0;
    const double hb1 = kernel->kHPL.b1;
    const double hb2 = kernel->kHPL.b2;
    const double ha1 = -kernel->kHPL.a1;
    const double ha2 = -kernel->kHPL.a2;
    float64x2_t sz1 = {kernel->kShelfL.z1, kernel->kShelfR.z1};
    float64x2_t sz2 = {kernel->kShelfL.z2, kernel->kShelfR.z2};
    float64x2_t hz1 = {kernel->kHPL.z1, kernel->kHPR.z1};
    float64x2_t hz2 = {kernel->kHPL.z2, kernel->kHPR.z2};
    double rmsMeanSq = kernel->rmsMeanSq;
    double crestPeakRMS = kernel->crestPeakRMS;
    double truePeakAbs = kernel->truePeakAbs;
    int32_t clipCount = kernel->clipCount;
    int32_t truePeakClipCount = kernel->truePeakClipCount;
    double lufsBlockAcc = kernel->lufsBlockAcc;
    int lufsBlockFrames = kernel->lufsBlockFrames;
    const int lufsBlockSize = kernel->lufsBlockSize;
    for (int i = 0; i < frames; ++i) {
        const double l = planarL[i];
        const double r = planarR[i];
        const double aL = std::fabs(l);
        const double aR = std::fabs(r);
        if (aL >= clipLevel || aR >= clipLevel) {
            clipCount += 1;
        }
        const double instSq = 0.5 * (l * l + r * r);
        rmsMeanSq += (instSq - rmsMeanSq) * rmsA;
        if (instSq > crestPeakRMS) {
            crestPeakRMS = instSq;
        } else {
            crestPeakRMS += (instSq - crestPeakRMS) * crestA;
        }
        const double tp = std::max(tpL[i], tpR[i]);
        if (tp > truePeakAbs) {
            truePeakAbs = tp;
        }
        if (tp >= truePeakClipLevel) {
            truePeakClipCount += 1;
        }
        const float64x2_t x = {l, r};
        const float64x2_t sy = vfmaq_n_f64(sz1, x, sb0);
        sz1 = vaddq_f64(vfmaq_n_f64(vmulq_n_f64(x, sb1), sy, sa1), sz2);
        sz2 = vfmaq_n_f64(vmulq_n_f64(x, sb2), sy, sa2);
        const float64x2_t y = vfmaq_n_f64(hz1, sy, hb0);
        hz1 = vaddq_f64(vfmaq_n_f64(vmulq_n_f64(sy, hb1), y, ha1), hz2);
        hz2 = vfmaq_n_f64(vmulq_n_f64(sy, hb2), y, ha2);
        const float64x2_t y2 = vmulq_f64(y, y);
        // BS.1770 sums channel mean squares (G = 1 for L/R); averaging reads 3.01 dB low.
        lufsBlockAcc += vgetq_lane_f64(y2, 0) + vgetq_lane_f64(y2, 1);
        lufsBlockFrames += 1;
        if (lufsBlockFrames >= lufsBlockSize) {
            const double mean = lufsBlockAcc / static_cast<double>(std::max(lufsBlockFrames, 1));
            kernel->completeSubBlock(mean);
            lufsBlockAcc = 0;
            lufsBlockFrames = 0;
        }
    }
    const double s1L = vgetq_lane_f64(sz1, 0);
    const double s1R = vgetq_lane_f64(sz1, 1);
    const double s2L = vgetq_lane_f64(sz2, 0);
    const double s2R = vgetq_lane_f64(sz2, 1);
    const double h1L = vgetq_lane_f64(hz1, 0);
    const double h1R = vgetq_lane_f64(hz1, 1);
    const double h2L = vgetq_lane_f64(hz2, 0);
    const double h2R = vgetq_lane_f64(hz2, 1);
    kernel->kShelfL.z1 = std::isfinite(s1L) ? s1L : 0.0;
    kernel->kShelfR.z1 = std::isfinite(s1R) ? s1R : 0.0;
    kernel->kShelfL.z2 = std::isfinite(s2L) ? s2L : 0.0;
    kernel->kShelfR.z2 = std::isfinite(s2R) ? s2R : 0.0;
    kernel->kHPL.z1 = std::isfinite(h1L) ? h1L : 0.0;
    kernel->kHPR.z1 = std::isfinite(h1R) ? h1R : 0.0;
    kernel->kHPL.z2 = std::isfinite(h2L) ? h2L : 0.0;
    kernel->kHPR.z2 = std::isfinite(h2R) ? h2R : 0.0;
    kernel->rmsMeanSq = rmsMeanSq;
    kernel->crestPeakRMS = crestPeakRMS;
    kernel->truePeakAbs = truePeakAbs;
    kernel->clipCount = clipCount;
    kernel->truePeakClipCount = truePeakClipCount;
    kernel->lufsBlockAcc = std::isfinite(lufsBlockAcc) ? lufsBlockAcc : 0.0;
    kernel->lufsBlockFrames = lufsBlockFrames;
}

void quantap_spectrum_meter_kernel_copy(const QuantapSpectrumMeterKernel* kernel, QuantapSpectrumMeterAccum* out) {
    if (out == nullptr) {
        return;
    }
    if (kernel == nullptr) {
        *out = QuantapSpectrumMeterAccum{};
        out->lufsGate = -1;
        return;
    }
    out->rmsMeanSq = kernel->rmsMeanSq;
    out->truePeakAbs = kernel->truePeakAbs;
    out->crestPeakRMS = kernel->crestPeakRMS;
    out->clipCount = kernel->clipCount;
    out->truePeakClipCount = kernel->truePeakClipCount;
    if (kernel->lufsSubCount == 0 && kernel->lufsBlockFrames > 0) {
        // First 100 ms: show the running mean rather than −∞.
        const double partial = kernel->lufsBlockAcc / static_cast<double>(kernel->lufsBlockFrames);
        out->lufsMomentaryMs = partial;
        out->lufsShortMs = partial;
    } else {
        out->lufsMomentaryMs = kernel->lufsMomentaryMs;
        out->lufsShortMs = kernel->lufsShortMs;
    }
    if (kernel->lufsBlockCount <= 0) {
        out->lufsGate = 0;
        out->lufsGatedMs = out->lufsMomentaryMs;
        return;
    }
    if (!kernel->cachedLUFSDirty) {
        out->lufsGate = kernel->cachedLUFSGate;
        out->lufsGatedMs = kernel->cachedLUFSGatedMs;
        return;
    }
    const double absGate = std::pow(10.0, (-70.0 - kLUFSOffsetDb) / 10.0);
    double ungatedSum = 0;
    int passed = 0;
    kernel->forEachGatingBlock([&](double ms) {
        if (ms > absGate) {
            ungatedSum += ms;
            passed += 1;
        }
    });
    if (passed <= 0) {
        kernel->cachedLUFSGate = -1;
        kernel->cachedLUFSGatedMs = 0;
        kernel->cachedLUFSDirty = false;
        out->lufsGate = -1;
        out->lufsGatedMs = 0;
        return;
    }
    const double ungated = ungatedSum / static_cast<double>(passed);
    const double relDb = kLUFSOffsetDb + 10.0 * std::log10(std::max(ungated, 1e-20)) - 10.0;
    const double relGate = std::pow(10.0, (relDb - kLUFSOffsetDb) / 10.0);
    double gatedSum = 0;
    int gatedN = 0;
    kernel->forEachGatingBlock([&](double ms) {
        if (ms > absGate && ms > relGate) {
            gatedSum += ms;
            gatedN += 1;
        }
    });
    if (gatedN <= 0) {
        kernel->cachedLUFSGate = -1;
        kernel->cachedLUFSGatedMs = 0;
        kernel->cachedLUFSDirty = false;
        out->lufsGate = -1;
        out->lufsGatedMs = 0;
        return;
    }
    kernel->cachedLUFSGate = 1;
    kernel->cachedLUFSGatedMs = gatedSum / static_cast<double>(gatedN);
    kernel->cachedLUFSDirty = false;
    out->lufsGate = 1;
    out->lufsGatedMs = kernel->cachedLUFSGatedMs;
}

namespace {

int paintBits(int gridBits) {
    return (gridBits == 16 || gridBits == 24) ? gridBits : 0;
}

/// Elapsed seconds since last step (0 on first step or backward clock = one nominal step).
double stepSeconds(double& last, double now) {
    const double dt = (last > 0.0 && now > last) ? now - last : 0.0;
    last = now;
    return dt;
}

/// Scale per-1/120 s averaging α (Fast 0.40 τ≈16 ms, Slow 0.05 τ≈162 ms) to real `dt`.
double averageAlphaFor(double& last, double now, double alpha) {
    return quantapSpectrumPresent::ballisticBlend(
        alpha, stepSeconds(last, now), quantapSpectrumPresent::kNominalHopHz);
}

void paintHop(
    QuantapSpectrumFFTKernel* fft,
    QuantapSpectrumHopState* hop,
    const QuantapSpectrumPushRequest* request,
    int which,
    int withSecondary) {
    const int n = quantap_spectrum_hop_state_bin_count(hop);
    if (n <= 0) return;
    const float floor = static_cast<float>(request->floorDb);
    double* mag = quantap_spectrum_hop_state_mag(hop, which);
    float* db = quantap_spectrum_hop_state_rotate_paint(hop, which, n, floor);
    if (mag == nullptr || db == nullptr) return;
    quantap_spectrum_fft_kernel_prepare_paint(
        fft, n, request->sampleRate, request->fftN, request->smooth, request->slopeDbPerOctave);
    const int bits = paintBits(request->gridBits);
    if (request->smooth > 0.0 && n > 2) {
        double* work = quantap_spectrum_hop_state_power_work(hop, n);
        if (work == nullptr) return;
        quantap_spectrum_fft_kernel_smooth_into(fft, mag, n, work);
        quantap_spectrum_fft_kernel_paint_grid_db(fft, work, n, request->floorDb, bits, db);
    } else {
        quantap_spectrum_fft_kernel_paint_grid_db(fft, mag, n, request->floorDb, bits, db);
    }
    if (withSecondary == 0) return;
    if (request->secondary == 0) {
        quantap_spectrum_hop_state_clear_secondary(hop);
        return;
    }
    quantap_spectrum_hop_state_ensure_secondary(hop, n, floor);
    float* held = quantap_spectrum_hop_state_rotate_paint(hop, 2, n, floor);
    const float* previous = quantap_spectrum_hop_state_paint_spare(hop, 2);
    double* until = quantap_spectrum_hop_state_hold_until(hop);
    if (held == nullptr || previous == nullptr || until == nullptr) return;
    const double dt = stepSeconds(hop->holdNow, request->now);
    peakHoldStep(
        db,
        previous,
        held,
        until,
        n,
        request->now,
        dt > 0.0 ? dt : 1.0 / quantapSpectrumPresent::kNominalHopHz,
        request->peakHoldSeconds,
        request->secondary == 2 ? 1 : 0);
}

void fftHop(
    QuantapSpectrumFFTKernel* fft,
    QuantapSpectrumHopState* hop,
    const QuantapSpectrumPushRequest* request,
    const float* interleaved) {
    const int bits = paintBits(request->gridBits);
    if (bits > 0)
        quantap_spectrum_fft_kernel_load_grid(fft, interleaved, bits);
    else
        quantap_spectrum_fft_kernel_load(fft, interleaved);
    if (double* mag = quantap_spectrum_hop_state_mag(hop, 0)) {
        quantap_spectrum_fft_kernel_forward_loaded(
            fft, static_cast<QuantapSpectrumFFTChannel>(request->channel), mag);
    }
    if (request->average != 0) {
        quantap_spectrum_hop_state_blend_average(
            hop,
            0,
            request->averageInfinite,
            averageAlphaFor(hop->averageNow, request->now, request->averageAlpha));
    }
    paintHop(fft, hop, request, 0, 1);
    if (request->underlayOther == 0) return;
    if (double* other = quantap_spectrum_hop_state_mag(hop, 1)) {
        quantap_spectrum_fft_kernel_forward_loaded(
            fft, static_cast<QuantapSpectrumFFTChannel>(request->otherChannel), other);
    }
    if (request->average != 0) {
        quantap_spectrum_hop_state_blend_average(
            hop,
            1,
            request->averageInfinite,
            averageAlphaFor(hop->averageNowOther, request->now, request->averageAlpha));
    }
    paintHop(fft, hop, request, 1, 0);
}

} // namespace

int quantap_spectrum_push(const QuantapSpectrumPushRequest* request) {
    if (request == nullptr || request->frames <= 0) return 0;
    QuantapSpectrumHopState* hop = request->hop;
    QuantapSpectrumFFTKernel* fft = request->fft;
    if (request->rateChanged != 0) {
        quantap_spectrum_hop_state_clear_fifo(hop);
        quantap_spectrum_meter_kernel_set_rate(request->meters, request->sampleRate);
    }
    if (request->runMeters != 0 && request->interleaved != nullptr) {
        int span = request->frames;
        if (request->meterFrames > 0 && request->meterFrames < request->frames) {
            span = request->meterFrames;
        }
        const float* meters = request->interleaved + static_cast<ptrdiff_t>(request->frames - span) * 2;
        quantap_spectrum_meter_kernel_push(
            request->meters, meters, span, request->sampleRate, request->rmsTauSeconds, request->gridBits);
    }
    if (request->hold != 0 || request->runFFT == 0 || fft == nullptr || hop == nullptr) return 0;
    const int need = request->fftN;
    if (need <= 0 || request->interleaved == nullptr) return 0;
    if (request->frames >= need) {
        const float* tail = request->interleaved + static_cast<ptrdiff_t>(request->frames - need) * 2;
        fftHop(fft, hop, request, tail);
        return 1;
    }
    quantap_spectrum_hop_state_append_fifo(hop, request->interleaved, request->frames, need);
    if (quantap_spectrum_hop_state_pending_frames(hop) < need) return 0;
    quantap_spectrum_hop_state_linearize_fifo(hop, need);
    quantap_spectrum_hop_state_clear_fifo(hop);
    const float* linear = quantap_spectrum_hop_state_linear_samples(hop);
    if (linear == nullptr) return 0;
    fftHop(fft, hop, request, linear);
    return 1;
}

int quantap_spectrum_paint_passband_from_pipe(
    const QuantapSpectrumPushRequest* passbandReq,
    QuantapSpectrumHopState* pipeHop) {
    if (passbandReq == nullptr || pipeHop == nullptr) return 0;
    if (passbandReq->hold != 0 || passbandReq->runFFT == 0) return 0;
    QuantapSpectrumFFTKernel* fft = passbandReq->fft;
    QuantapSpectrumHopState* hop = passbandReq->hop;
    if (fft == nullptr || hop == nullptr || passbandReq->fftN <= 1) return 0;
    const int passBins = quantap_spectrum_hop_state_bin_count(hop);
    const int pipeBins = quantap_spectrum_hop_state_bin_count(pipeHop);
    if (passBins <= 1 || pipeBins < passBins) return 0;
    const double* pipeMag = quantap_spectrum_hop_state_mag(pipeHop, 0);
    double* passMag = quantap_spectrum_hop_state_mag(hop, 0);
    if (pipeMag == nullptr || passMag == nullptr) return 0;
    std::memcpy(passMag, pipeMag, static_cast<size_t>(passBins) * sizeof(double));
    if (pipeBins > passBins) {
        passMag[passBins - 1] *= 0.5;
    }
    paintHop(fft, hop, passbandReq, 0, 1);
    if (passbandReq->underlayOther != 0) {
        const double* pipeOther = quantap_spectrum_hop_state_mag(pipeHop, 1);
        double* passOther = quantap_spectrum_hop_state_mag(hop, 1);
        if (pipeOther != nullptr && passOther != nullptr) {
            std::memcpy(passOther, pipeOther, static_cast<size_t>(passBins) * sizeof(double));
            if (pipeBins > passBins) {
                passOther[passBins - 1] *= 0.5;
            }
            paintHop(fft, hop, passbandReq, 1, 0);
        }
    }
    return 1;
}
