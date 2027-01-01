#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlockLane.hpp"
#include "QuantapDbLin.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoConvert.hpp"
#include "QuantapStereoMix.hpp"

void quantap_dsp_widen(
    const float* src, double* left, double* right,
    int frames, int grid, float* scratch, int16_t* i16, int32_t* i32) {
    if (src == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    if (grid == 1 && scratch != nullptr && i16 != nullptr) {
        // Keep 1-pass NEON: fuses 10 vDSP calls and scratch bounces; NaN->0 matches vDSP_vfixr*.
        const float32x4_t vScale = vdupq_n_f32(quantap::pcm::kInt16FullScaleF);
        const float32x4_t vLo = vdupq_n_f32(quantap::pcm::kInt16MinF);
        const float32x4_t vHi = vdupq_n_f32(quantap::pcm::kInt16MaxF);
        const float32x4_t vZero = vdupq_n_f32(0.0f);
        const double inv = quantap::pcm::kInt16Unit;
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            const float32x4x2_t s = vld2q_f32(src + static_cast<size_t>(i) * 2);
            const float32x4_t sl = vmulq_f32(s.val[0], vScale);
            const float32x4_t sr = vmulq_f32(s.val[1], vScale);
            const float32x4_t cl = vbslq_f32(vceqq_f32(sl, sl), vminq_f32(vHi, vmaxq_f32(vLo, sl)), vZero);
            const float32x4_t cr = vbslq_f32(vceqq_f32(sr, sr), vminq_f32(vHi, vmaxq_f32(vLo, sr)), vZero);
            const int32x4_t qL = vcvtnq_s32_f32(cl);
            const int32x4_t qR = vcvtnq_s32_f32(cr);
            vst1q_f64(left + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(qL))), inv));
            vst1q_f64(left + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(qL))), inv));
            vst1q_f64(right + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(qR))), inv));
            vst1q_f64(right + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(qR))), inv));
        }
        for (; i < frames; ++i) {
            const float sl = src[i * 2] * quantap::pcm::kInt16FullScaleF;
            const float sr = src[i * 2 + 1] * quantap::pcm::kInt16FullScaleF;
            const float cl = std::isnan(sl) ? 0.0f : std::fmin(std::fmax(sl, quantap::pcm::kInt16MinF), quantap::pcm::kInt16MaxF);
            const float cr = std::isnan(sr) ? 0.0f : std::fmin(std::fmax(sr, quantap::pcm::kInt16MinF), quantap::pcm::kInt16MaxF);
            left[i] = static_cast<double>(static_cast<int32_t>(std::rintf(cl))) * inv;
            right[i] = static_cast<double>(static_cast<int32_t>(std::rintf(cr))) * inv;
        }
        return;
    }
    if (grid == 2 && scratch != nullptr && i32 != nullptr) {
        const float32x4_t vScale = vdupq_n_f32(quantap::pcm::kInt24FullScaleF);
        const float32x4_t vLo = vdupq_n_f32(quantap::pcm::kInt24MinF);
        const float32x4_t vHi = vdupq_n_f32(quantap::pcm::kInt24MaxF);
        const float32x4_t vZero = vdupq_n_f32(0.0f);
        const double inv = quantap::pcm::kInt24Unit;
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            const float32x4x2_t s = vld2q_f32(src + static_cast<size_t>(i) * 2);
            const float32x4_t sl = vmulq_f32(s.val[0], vScale);
            const float32x4_t sr = vmulq_f32(s.val[1], vScale);
            const float32x4_t cl = vbslq_f32(vceqq_f32(sl, sl), vminq_f32(vHi, vmaxq_f32(vLo, sl)), vZero);
            const float32x4_t cr = vbslq_f32(vceqq_f32(sr, sr), vminq_f32(vHi, vmaxq_f32(vLo, sr)), vZero);
            const int32x4_t qL = vcvtnq_s32_f32(cl);
            const int32x4_t qR = vcvtnq_s32_f32(cr);
            vst1q_f64(left + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(qL))), inv));
            vst1q_f64(left + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(qL))), inv));
            vst1q_f64(right + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(qR))), inv));
            vst1q_f64(right + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(qR))), inv));
        }
        for (; i < frames; ++i) {
            const float sl = src[i * 2] * quantap::pcm::kInt24FullScaleF;
            const float sr = src[i * 2 + 1] * quantap::pcm::kInt24FullScaleF;
            const float cl = std::isnan(sl) ? 0.0f : std::fmin(std::fmax(sl, quantap::pcm::kInt24MinF), quantap::pcm::kInt24MaxF);
            const float cr = std::isnan(sr) ? 0.0f : std::fmin(std::fmax(sr, quantap::pcm::kInt24MinF), quantap::pcm::kInt24MaxF);
            left[i] = static_cast<double>(static_cast<int32_t>(std::rintf(cl))) * inv;
            right[i] = static_cast<double>(static_cast<int32_t>(std::rintf(cr))) * inv;
        }
        return;
    }
    quantap::stereo::deinterleaveFloatToPlanarDoubleNeon(src, left, right, frames);
}

static int crossfadeRounded(double seconds, double sampleRate) {
    double sr = sampleRate;
    if (1.0 > sr) sr = 1.0;
    double n = std::round(seconds * sr);
    if (!(n >= 1.0) || !std::isfinite(n)) return 1;
    if (n > quantap::pcm::kInt32MaxD) return quantap::pcm::kInt32Max;
    return (int)n;
}

double quantap_tone_crossfade_seconds(void) { return kFadeSeconds; }
double quantap_tone_crossfade_ab_seconds(void) { return kABSeconds; }
double quantap_tone_crossfade_history_seconds(void) { return kHistSeconds; }
int quantap_tone_crossfade_min_history_frames(void) { return kMinHist; }

int quantap_tone_crossfade_frames(double sampleRate) {
    return crossfadeRounded(kFadeSeconds, sampleRate);
}

int quantap_tone_crossfade_history_frames(double sampleRate) {
    int n = crossfadeRounded(kHistSeconds, sampleRate);
    return n > kMinHist ? n : kMinHist;
}

int quantap_tone_crossfade_ab_frames(double sampleRate) {
    if (!std::isfinite(sampleRate) || !(sampleRate > 0.0)) return 1;
    double n = std::round(kABSeconds * sampleRate);
    if (!(n >= 1.0) || !std::isfinite(n)) return 1;
    if (n > quantap::pcm::kInt32MaxD) return quantap::pcm::kInt32Max;
    return (int)n;
}

double quantap_tone_crossfade_weight(double t) {
    double x = t;
    if (!(x > 0.0)) x = 0.0;
    if (x > 1.0) x = 1.0;
    return 0.5 - 0.5 * std::cos(M_PI * x);
}

double quantap_dsp_mix_ab(
    double* wetL, double* wetR,
    const double* dryL, const double* dryR,
    int frames, double phase, double target, int rampFrames) {
    if (frames <= 0) return phase;
    double p = std::isfinite(phase) ? phase : target;
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    double goal = target >= 0.5 ? 1.0 : 0.0;
    if (p == goal) {
        if (goal == 1) {
            memcpy(wetL, dryL, (size_t)frames * sizeof(double));
            memcpy(wetR, dryR, (size_t)frames * sizeof(double));
        }
        return p;
    }
    double step = 1.0 / (double)std::max(rampFrames, 1);
    int i = 0;
    double w[64];
    while (i < frames && p != goal) {
        const int n = std::min(64, frames - i);
        int k = 0;
        for (; k < n && p != goal; ++k) {
            p = goal > p ? std::min(goal, p + step) : std::max(goal, p - step);
            w[k] = quantap_tone_crossfade_weight(p);
        }
        quantap::mix::lerp(wetL + i, wetL + i, dryL + i, w, k);
        quantap::mix::lerp(wetR + i, wetR + i, dryR + i, w, k);
        i += k;
    }
    if (i < frames && goal == 1) {
        memcpy(wetL + i, dryL + i, (size_t)(frames - i) * sizeof(double));
        memcpy(wetR + i, dryR + i, (size_t)(frames - i) * sizeof(double));
    }
    return p;
}

int quantap_tone_sos_make_first_order(
    int kind, int enabled, double frequency, double sampleRate, QuantapToneSOSCoeff* out) {
    if (out == nullptr || enabled == 0) return 0;
    double fs = std::max(sampleRate, 1.0);
    double f0 = std::min(std::max(frequency, 10.0), fs * 0.45);
    double k = std::tan(M_PI * f0 / fs);
    if (!std::isfinite(k) || !(k > 0.0)) return 0;
    double a0 = 1.0 + k;
    if (kind == 4) {
        *out = {k / a0, k / a0, 0.0, (k - 1.0) / a0, 0.0};
        return 1;
    }
    if (kind == 3) {
        *out = {1.0 / a0, -1.0 / a0, 0.0, (k - 1.0) / a0, 0.0};
        return 1;
    }
    return 0;
}

double quantap_tone_fir_magnitude_db(
    const double* ir, int taps, double frequency, double sampleRate, double trimGain) {
    if (!(trimGain > 0.0)) return -120.0;
    if (ir == nullptr || taps <= 0 || !(sampleRate > 0.0) || !std::isfinite(frequency)) {
        return quantap::linToDb(std::max(trimGain, 1e-12));
    }
    // Reinsch's modified Goertzel recurrence avoids s1^2+s2^2-2*cos(w)*s1*s2
    // cancellation near DC (e.g. 20 Hz at 768 kHz) and near Nyquist.
    const double w = 2.0 * M_PI * frequency / sampleRate;
    const double cw = std::cos(w);
    const double sw = std::sin(w);
    double re = 0.0;
    double im = 0.0;
    if (cw > 0.0) {
        const double halfSin = std::sin(0.5 * w);
        const double lambda = 4.0 * halfSin * halfSin;
        double s = 0.0;
        double d = 0.0;
        for (int n = 0; n < taps; ++n) {
            d = ir[n] + d - lambda * s;
            s = s + d;
        }
        re = 0.5 * lambda * s + cw * d;
        im = sw * (s - d);
    } else {
        const double halfCos = std::cos(0.5 * w);
        const double lambda = 4.0 * halfCos * halfCos;
        double s = 0.0;
        double d = 0.0;
        for (int n = 0; n < taps; ++n) {
            d = ir[n] - d + lambda * s;
            s = d - s;
        }
        re = 0.5 * lambda * s - cw * d;
        im = sw * (d - s);
    }
    const double mag = std::hypot(re, im) * trimGain;
    return mag < 1e-12 ? -120.0 : quantap::linToDb(mag);
}

double quantap_tone_q_from_bandwidth_octaves(double bandwidthOctaves) {
    const double w = std::max(bandwidthOctaves, 1e-6);
    return 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * w));
}

double quantap_dsp_tone_q_min(void) { return 0.05; }

double quantap_dsp_tone_q_max(void) { return 40.0; }

double quantap_dsp_tone_band_min_hz(void) { return 10.0; }

double quantap_dsp_tone_band_gain_min_db(void) { return -24.0; }

double quantap_dsp_tone_band_gain_max_db(void) { return 24.0; }

double quantap_tone_audible_min_hz(void) { return 20.0; }

double quantap_tone_audible_max_hz(double sampleRate) {
    const double floorHz = quantap_tone_audible_min_hz();
    if (!(sampleRate > 0.0) || sampleRate != sampleRate) return floorHz;
    const double nyquist = sampleRate * 0.5;
    return nyquist < 20000.0 ? nyquist : 20000.0;
}

double quantap_dsp_tone_q_from_option_drag(double base, double dy) {
    const double minQ = quantap_dsp_tone_q_min();
    const double maxQ = quantap_dsp_tone_q_max();
    const double raised = base - dy / 120.0;
    const double aboveFloor = (minQ >= raised) ? minQ : raised;
    return (maxQ < aboveFloor) ? maxQ : aboveFloor;
}

void quantap_tone_design_classify(
    int32_t shaping,
    int32_t usesConvolution,
    int32_t usesGraphic,
    int32_t irCount,
    int32_t sectionCount,
    double trimGain,
    QuantapToneDesignClass* out) {
    if (out == nullptr) return;
    out->bypass = 0;
    out->kind[0] = '\0';
    const int missingIR = irCount <= 0 && (usesConvolution != 0 || usesGraphic != 0);
    const int bypass = (shaping == 0 || missingIR) ? 1 : 0;
    out->bypass = bypass;
    if (bypass != 0) {
        std::snprintf(out->kind, sizeof(out->kind), "bypass");
        return;
    }
    if (usesConvolution != 0 && irCount > 0) {
        std::snprintf(out->kind, sizeof(out->kind), "convolution %d", int(irCount));
        return;
    }
    if (usesGraphic != 0 && irCount > 0) {
        std::snprintf(out->kind, sizeof(out->kind), "graphic %d", int(irCount));
        return;
    }
    if (sectionCount <= 0) {
        const char* label = std::fabs(trimGain - 1.0) >= 1e-12 ? "trim" : "bypass";
        std::snprintf(out->kind, sizeof(out->kind), "%s", label);
        return;
    }
    std::snprintf(out->kind, sizeof(out->kind), "sos %d", int(sectionCount));
}

double quantap_tone_design_magnitude_db(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double frequency,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections) {
    if (bypass != 0) return 0.0;
    double sosMag = 1.0;
    if (sections != nullptr && nSections > 0) {
        for (int i = 0; i < nSections; i++) {
            sosMag *= quantap_tone_sos_coeff_magnitude(&sections[i], frequency, sampleRate);
        }
    }
    if (usesConvolution != 0) {
        double db = quantap_tone_fir_magnitude_db(ir, nTaps, frequency, sampleRate, trimGain);
        if (sections != nullptr && nSections > 0) {
            if (sosMag < 1e-12) return -120.0;
            db += quantap::linToDb(sosMag);
        }
        return db;
    }
    if (usesGraphic != 0) {
        const double db = quantap_tone_interp_db(graphicHz, graphicDb, graphicNodes, frequency);
        if (trimGain <= 0.0 || sosMag < 1e-12) return -120.0;
        return db + quantap::linToDb(trimGain * sosMag);
    }
    const double mag = trimGain * sosMag;
    if (mag < 1e-12) return -120.0;
    return quantap::linToDb(mag);
}

int quantap_tone_magnitude_trace(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* outHz,
    double* outDb,
    int outCap) {
    if (outHz == nullptr || outDb == nullptr || outCap <= 0) return 0;
    const int steps = std::max(count, 2);
    const int points = steps + 1;
    const int write = points < outCap ? points : outCap;
    const double loHz = std::max(minHz, 1.0);
    const double hiHz = std::max(maxHz, minHz + 1.0);
    const double lo = std::log10(loHz);
    const double hi = std::log10(hiHz);
    for (int i = 0; i < write; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(steps);
        const double frequency = std::pow(10.0, lo + t * (hi - lo));
        outHz[i] = frequency;
        outDb[i] = quantap_tone_design_magnitude_db(
            bypass, usesConvolution, usesGraphic, frequency, sampleRate, trimGain,
            ir, nTaps, graphicHz, graphicDb, graphicNodes, sections, nSections);
    }
    return write;
}

void quantap_tone_magnitude_peak(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* outHz,
    double* outDb) {
    const int steps = std::max(count, 2);
    const double lo = std::max(minHz, 1.0);
    const double hi = std::max(maxHz, lo * 1.01);
    const double ratio = hi / lo;
    double bestHz = lo;
    double bestDb = -INFINITY;
    for (int i = 0; i <= steps; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(steps);
        const double frequency = lo * std::pow(ratio, u);
        const double db = quantap_tone_design_magnitude_db(
            bypass, usesConvolution, usesGraphic, frequency, sampleRate, trimGain,
            ir, nTaps, graphicHz, graphicDb, graphicNodes, sections, nSections);
        if (i == 0 || db > bestDb) {
            bestDb = db;
            bestHz = frequency;
        }
    }
    if (outHz != nullptr) *outHz = bestHz;
    if (outDb != nullptr) *outDb = bestDb;
}

int quantap_dsp_run_take_chrome(
    QuantapDSPRun* run, QuantapDSPChrome* chrome,
    double* outL, double* outR, int outCap,
    float* tone, int toneCap, float* hold, int holdCap,
    float* dry, int dryCap,
    uint8_t* packed, int packedCap) {
    if (run == nullptr || chrome == nullptr) return 0;
    const uint32_t r = run->chromeRead.load(std::memory_order_relaxed);
    const uint32_t w = run->chromeWrite.load(std::memory_order_acquire);
    if (r == w) return 0;
    ChromeSlot& s = run->slots[r % (uint32_t)QuantapDSPRun::kChromeSlots];
    int n = s.view.outFrames;
    int toneN = s.view.toneFrames * 2;
    int holdN = s.view.holdFrames * 2;
    int dryN = s.view.dryFrames * 2;
    int bytes = n * (s.view.outputBits >= 32 ? 8 : 6);
    if (((outL == nullptr || outR == nullptr) && n > 0) || n > outCap ||
        ((tone == nullptr && toneN > 0) || toneN > toneCap) ||
        ((hold == nullptr && holdN > 0) || holdN > holdCap) ||
        (dry != nullptr && dryN > dryCap) ||
        ((packed == nullptr && bytes > 0) || bytes > packedCap)) {
        return 0;
    }
    if (n > 0 && outL && outR) {
        std::memcpy(outL, s.outL.data(), (size_t)n * sizeof(double));
        std::memcpy(outR, s.outR.data(), (size_t)n * sizeof(double));
    }
    if (toneN > 0 && tone) std::memcpy(tone, s.tone.data(), (size_t)toneN * sizeof(float));
    if (holdN > 0 && hold) std::memcpy(hold, s.hold.data(), (size_t)holdN * sizeof(float));
    if (dryN > 0 && dry) std::memcpy(dry, s.dry.data(), (size_t)dryN * sizeof(float));
    if (bytes > 0 && packed) std::memcpy(packed, s.packed.data(), (size_t)bytes);
    *chrome = s.view;
    chrome->outL = outL;
    chrome->outR = outR;
    chrome->tone = tone;
    chrome->hold = hold;
    chrome->dry = dry;
    if (dry == nullptr) chrome->dryFrames = 0;
    chrome->packed = packed;
    run->chromeRead.store(r + 1, std::memory_order_release);
    return 1;
}

int quantap_dsp_run_peek_chrome(QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (run == nullptr || chrome == nullptr) return 0;
    return dspChromeSlotPeek(run->chromeRead, run->chromeWrite, run->slots, chrome);
}

void quantap_dsp_run_pop_chrome(QuantapDSPRun* run) {
    if (run != nullptr) dspChromeSlotPop(run->chromeRead, run->chromeWrite);
}
