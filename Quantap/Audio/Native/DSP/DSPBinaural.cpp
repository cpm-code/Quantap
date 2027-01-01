#include "DSPBinaural.hpp"
#include "DSPStageHelpers.hpp"
#include "DSPBlock.h"
#include "DSPStageFadeSlew.hpp"
#include "AudioDeadlineShared.h"

#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

using quantap::dsp::clampPCMRate;
using quantap::dsp::flushTiny;
using quantap::dsp::framesFor;

constexpr double kPi = 3.14159265358979323846;
constexpr double kHeadRadiusM = 0.0875;
constexpr double kSoundSpeedMps = 343.0;
constexpr double kFadeSeconds = 0.015;
constexpr double kSlewSeconds = 0.020;
constexpr double kReflCutoffHz = 4200.0;

struct BinauralPreset {
    double azimuthDeg;
    double contraLfGain;
    double shadowCutoffHz;
    double shadowGainDb;
    double pinnaPeakDb;
    double pinnaNotchDb;
    double contraPinnaDipDb;
};

// Nearfield 30° (standard stereo triangle), Intimate 25° (tighter), Wide 40° (wider stage).
constexpr BinauralPreset kPresets[4] = {
    {0.0, 0.0, 1150.0, 0.0, 0.0, 0.0, 0.0},
    {30.0, 0.4731512589614805, 1150.0, -7.5, 1.1, -1.5, -3.2},
    {25.0, 0.4216965034285822, 1200.0, -6.5, 0.9, -1.2, -2.6},
    {40.0, 0.35481338923357547, 1050.0, -8.8, 1.3, -1.8, -3.8},
};

struct ReflTapSpec {
    double delaySec;
    double gain;
    int32_t cross;
};

// 6 subtle nearfield control-room early reflections with alternating polarity to avoid comb coloration.
constexpr ReflTapSpec kReflSpecs[QuantapBinaural::kReflTaps] = {
    {0.0034, +0.08912509381337455, 0}, // -21.0 dB desk/console
    {0.0058, -0.10592537251772889, 1}, // -19.5 dB opposite near wall
    {0.0073, +0.11220184543019636, 0}, // -19.0 dB near side wall
    {0.0096, -0.09440608762859234, 1}, // -20.5 dB cross side wall
    {0.0118, +0.0841395141645195, 0},  // -21.5 dB ceiling
    {0.0142, -0.07498942093324558, 1}, // -22.5 dB front wall cross
};
static_assert(
    kReflSpecs[0].cross == 0 && kReflSpecs[1].cross == 1 && kReflSpecs[2].cross == 0 &&
    kReflSpecs[3].cross == 1 && kReflSpecs[4].cross == 0 && kReflSpecs[5].cross == 1);

double reflTotalPower() QUANTAP_RT {
    double p = 0.0;
    for (const auto& t : kReflSpecs) {
        p += t.gain * t.gain;
    }
    return p;
}

void setIdentityBiquad(double c[5]) QUANTAP_RT {
    c[0] = 1.0;
    c[1] = 0.0;
    c[2] = 0.0;
    c[3] = 0.0;
    c[4] = 0.0;
}

void designPeak(double fc, double gainDb, double q, double fs, double c[5]) QUANTAP_RT {
    if (std::fabs(gainDb) < 1e-4 || fc <= 0.0 || fc >= 0.49 * fs) {
        setIdentityBiquad(c);
        return;
    }
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * fc / fs;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cw;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cw;
    const double a2 = 1.0 - alpha / A;
    const double invA0 = 1.0 / a0;
    c[0] = b0 * invA0;
    c[1] = b1 * invA0;
    c[2] = b2 * invA0;
    c[3] = a1 * invA0;
    c[4] = a2 * invA0;
}

void designHighShelf(double fc, double gainDb, double q, double fs, double c[5]) QUANTAP_RT {
    if (std::fabs(gainDb) < 1e-4 || fc <= 0.0 || fc >= 0.49 * fs) {
        setIdentityBiquad(c);
        return;
    }
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * fc / fs;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
    const double b0 = A * ((A + 1.0) + (A - 1.0) * cw + twoSqrtAAlpha);
    const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
    const double b2 = A * ((A + 1.0) + (A - 1.0) * cw - twoSqrtAAlpha);
    const double a0 = (A + 1.0) - (A - 1.0) * cw + twoSqrtAAlpha;
    const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
    const double a2 = (A + 1.0) - (A - 1.0) * cw - twoSqrtAAlpha;
    const double invA0 = 1.0 / a0;
    c[0] = b0 * invA0;
    c[1] = b1 * invA0;
    c[2] = b2 * invA0;
    c[3] = a1 * invA0;
    c[4] = a2 * invA0;
}

void clearSignal(QuantapBinaural* bn) QUANTAP_RT {
    std::memset(bn->ringL, 0, sizeof(bn->ringL));
    std::memset(bn->ringR, 0, sizeof(bn->ringR));
    bn->write = 0;
    std::memset(bn->stIpsi1L, 0, sizeof(bn->stIpsi1L));
    std::memset(bn->stIpsi1R, 0, sizeof(bn->stIpsi1R));
    std::memset(bn->stIpsi2L, 0, sizeof(bn->stIpsi2L));
    std::memset(bn->stIpsi2R, 0, sizeof(bn->stIpsi2R));
    std::memset(bn->stContra1L, 0, sizeof(bn->stContra1L));
    std::memset(bn->stContra1R, 0, sizeof(bn->stContra1R));
    std::memset(bn->stContra2L, 0, sizeof(bn->stContra2L));
    std::memset(bn->stContra2R, 0, sizeof(bn->stContra2R));
    std::memset(bn->stDfL, 0, sizeof(bn->stDfL));
    std::memset(bn->stDfR, 0, sizeof(bn->stDfR));
    bn->reflPrevL = 0.0;
    bn->reflPrevR = 0.0;
    bn->reflLpL = 0.0;
    bn->reflLpR = 0.0;
}

void loadTaps(QuantapBinaural* bn) QUANTAP_RT {
    const double d = bn->delay;
    const double whole = std::floor(d);
    const uint32_t base = whole >= 1.0 ? static_cast<uint32_t>(whole) - 1u : 0u;
    const double t = d - static_cast<double>(base);
    bn->tapBase = base;
    bn->taps[0] = -(t - 1.0) * (t - 2.0) * (t - 3.0) / 6.0;
    bn->taps[1] = t * (t - 2.0) * (t - 3.0) / 2.0;
    bn->taps[2] = -t * (t - 1.0) * (t - 3.0) / 2.0;
    bn->taps[3] = t * (t - 1.0) * (t - 2.0) / 6.0;
    bn->tapDelay = d;
}

void copyDesignBiquads(
    double dst[QuantapBinaural::kBiquadCount][QuantapBinaural::kBiquadCoeffs],
    const QuantapBinauralDesign& d) QUANTAP_RT {
    std::memcpy(dst[QuantapBinaural::kIpsiPinna1], d.ipsiPinna1, sizeof(d.ipsiPinna1));
    std::memcpy(dst[QuantapBinaural::kIpsiPinna2], d.ipsiPinna2, sizeof(d.ipsiPinna2));
    std::memcpy(dst[QuantapBinaural::kContraShadow], d.contraShadow, sizeof(d.contraShadow));
    std::memcpy(dst[QuantapBinaural::kContraPinna], d.contraPinna, sizeof(d.contraPinna));
    std::memcpy(dst[QuantapBinaural::kDfComp], d.dfComp, sizeof(d.dfComp));
}

bool biquadsEqual(
    const double a[QuantapBinaural::kBiquadCount][QuantapBinaural::kBiquadCoeffs],
    const double b[QuantapBinaural::kBiquadCount][QuantapBinaural::kBiquadCoeffs]) QUANTAP_RT {
    for (int k = 0; k < QuantapBinaural::kBiquadCount; ++k) {
        for (int j = 0; j < QuantapBinaural::kBiquadCoeffs; ++j) {
            if (a[k][j] != b[k][j]) return false;
        }
    }
    return true;
}

void loadReflTaps(QuantapBinaural* bn, double fs) QUANTAP_RT {
    const uint32_t maxD = static_cast<uint32_t>(QuantapBinaural::kRing - 8);
    for (int k = 0; k < QuantapBinaural::kReflTaps; ++k) {
        const uint32_t d = static_cast<uint32_t>(std::max(1.0, std::round(kReflSpecs[k].delaySec * fs)));
        bn->reflDelay[k] = std::min(d, maxD);
        bn->reflGain[k] = kReflSpecs[k].gain;
        bn->reflCross[k] = kReflSpecs[k].cross;
    }
}

void setParams(QuantapBinaural* bn, const QuantapBinauralDesign& d) QUANTAP_RT {
    bn->ipsiGain = bn->ipsiGainTo = d.ipsiGain;
    bn->contraGain = bn->contraGainTo = d.contraGain;
    bn->delay = bn->delayTo = d.delaySamples;
    bn->reflMix = bn->reflMixTo = d.earlyReflections != 0 ? 1.0 : 0.0;
    bn->reflScale = bn->reflScaleTo = d.reflectionScale;
    copyDesignBiquads(bn->bq, d);
    std::memcpy(bn->bqTo, bn->bq, sizeof(bn->bqTo));
    std::memset(bn->bqStep, 0, sizeof(bn->bqStep));
    bn->reflB = d.reflB;
    bn->reflA1 = d.reflA1;
    bn->slewLeft = 0;
    loadTaps(bn);
}

void slewTo(QuantapBinaural* bn, const QuantapBinauralDesign& d) QUANTAP_RT {
    const double targetReflMix = d.earlyReflections != 0 ? 1.0 : 0.0;
    copyDesignBiquads(bn->bqTo, d);
    bn->reflB = d.reflB;
    bn->reflA1 = d.reflA1;
    if (bn->ipsiGain == d.ipsiGain && bn->contraGain == d.contraGain &&
        bn->delay == d.delaySamples && bn->reflMix == targetReflMix && bn->reflScale == d.reflectionScale &&
        biquadsEqual(bn->bq, bn->bqTo)) {
        bn->slewLeft = 0;
        bn->ipsiGainTo = d.ipsiGain;
        bn->contraGainTo = d.contraGain;
        bn->delayTo = d.delaySamples;
        bn->reflMixTo = targetReflMix;
        bn->reflScaleTo = d.reflectionScale;
        std::memset(bn->bqStep, 0, sizeof(bn->bqStep));
        return;
    }
    const double n = static_cast<double>(bn->slewFrames);
    const double invN = 1.0 / n;
    bn->ipsiGainTo = d.ipsiGain;
    bn->contraGainTo = d.contraGain;
    bn->delayTo = d.delaySamples;
    bn->reflMixTo = targetReflMix;
    bn->reflScaleTo = d.reflectionScale;
    bn->ipsiGainStep = (bn->ipsiGainTo - bn->ipsiGain) * invN;
    bn->contraGainStep = (bn->contraGainTo - bn->contraGain) * invN;
    bn->delayStep = (bn->delayTo - bn->delay) * invN;
    bn->reflMixStep = (bn->reflMixTo - bn->reflMix) * invN;
    bn->reflScaleStep = (bn->reflScaleTo - bn->reflScale) * invN;
    // Convexity of the 2nd-order denominator stability triangle guarantees every linear step remains stable.
    for (int k = 0; k < QuantapBinaural::kBiquadCount; ++k) {
        for (int j = 0; j < QuantapBinaural::kBiquadCoeffs; ++j) {
            bn->bqStep[k][j] = (bn->bqTo[k][j] - bn->bq[k][j]) * invN;
        }
    }
    bn->slewLeft = bn->slewFrames;
}

void snap(QuantapBinaural* bn, int32_t code) QUANTAP_RT {
    QuantapBinauralDesign d;
    quantap_binaural_design(code, bn->sampleRate, &d);
    bn->code = code;
    clearSignal(bn);
    setParams(bn, d);
    bn->fadeAt = bn->fadeGoal = d.active != 0 ? bn->fadeFrames : 0;
    bn->weight = d.active != 0 ? 1.0 : 0.0;
    bn->primed = 1;
}

void retarget(QuantapBinaural* bn, int32_t code) QUANTAP_RT {
    QuantapBinauralDesign d;
    quantap_binaural_design(code, bn->sampleRate, &d);
    bn->code = code;
    if (d.active == 0) {
        bn->fadeGoal = 0;
        return;
    }
    if (bn->fadeAt == 0) {
        clearSignal(bn);
        setParams(bn, d);
    } else {
        slewTo(bn, d);
    }
    bn->fadeGoal = bn->fadeFrames;
}

bool stateFinite(const QuantapBinaural* bn) QUANTAP_RT {
    return std::isfinite(bn->stIpsi1L[0]) && std::isfinite(bn->stIpsi1L[1]) &&
           std::isfinite(bn->stIpsi1R[0]) && std::isfinite(bn->stIpsi1R[1]) &&
           std::isfinite(bn->stIpsi2L[0]) && std::isfinite(bn->stIpsi2L[1]) &&
           std::isfinite(bn->stIpsi2R[0]) && std::isfinite(bn->stIpsi2R[1]) &&
           std::isfinite(bn->stContra1L[0]) && std::isfinite(bn->stContra1L[1]) &&
           std::isfinite(bn->stContra1R[0]) && std::isfinite(bn->stContra1R[1]) &&
           std::isfinite(bn->stContra2L[0]) && std::isfinite(bn->stContra2L[1]) &&
           std::isfinite(bn->stContra2R[0]) && std::isfinite(bn->stContra2R[1]) &&
           std::isfinite(bn->stDfL[0]) && std::isfinite(bn->stDfL[1]) &&
           std::isfinite(bn->stDfR[0]) && std::isfinite(bn->stDfR[1]) &&
           std::isfinite(bn->reflLpL) && std::isfinite(bn->reflLpR);
}

void stepParams(QuantapBinaural* bn) QUANTAP_RT {
    if (--bn->slewLeft == 0) {
        bn->ipsiGain = bn->ipsiGainTo;
        bn->contraGain = bn->contraGainTo;
        bn->delay = bn->delayTo;
        bn->reflMix = bn->reflMixTo;
        bn->reflScale = bn->reflScaleTo;
        std::memcpy(bn->bq, bn->bqTo, sizeof(bn->bq));
        if (bn->reflMix == 0.0) {
            bn->reflPrevL = 0.0;
            bn->reflPrevR = 0.0;
            bn->reflLpL = 0.0;
            bn->reflLpR = 0.0;
        }
    } else {
        bn->ipsiGain += bn->ipsiGainStep;
        bn->contraGain += bn->contraGainStep;
        bn->delay += bn->delayStep;
        bn->reflMix += bn->reflMixStep;
        bn->reflScale += bn->reflScaleStep;
        for (int k = 0; k < QuantapBinaural::kBiquadCount; ++k) {
            double* cur = bn->bq[k];
            const double* step = bn->bqStep[k];
            vst1q_f64(cur, vaddq_f64(vld1q_f64(cur), vld1q_f64(step)));
            vst1q_f64(cur + 2, vaddq_f64(vld1q_f64(cur + 2), vld1q_f64(step + 2)));
            cur[4] += step[4];
        }
    }
    if (bn->delay != bn->tapDelay) loadTaps(bn);
}

void stepFade(QuantapBinaural* bn) QUANTAP_RT {
    bn->fadeAt += bn->fadeGoal > bn->fadeAt ? 1 : -1;
    bn->weight = quantap_tone_crossfade_weight(static_cast<double>(bn->fadeAt) / static_cast<double>(bn->fadeFrames));
}

inline float64x2_t stepBiquadStereo(
    float64x2_t x, const double c[5], float64x2_t& s0, float64x2_t& s1) QUANTAP_RT {
    const float64x2_t y = vfmaq_n_f64(s0, x, c[0]);
    s0 = vfmsq_n_f64(vfmaq_n_f64(s1, x, c[1]), y, c[3]);
    s1 = vfmsq_n_f64(vmulq_n_f64(x, c[2]), y, c[4]);
    return y;
}

void kernel(QuantapBinaural* __restrict bn, double* __restrict left, double* __restrict right, int n) QUANTAP_RT {
    const double ipsiG = bn->ipsiGain;
    const double contraG = bn->contraGain;
    const double weight = bn->weight;
    const double reflMix = bn->reflMix;
    const double reflScale = bn->reflScale;
    const bool runRefl = reflMix > 0.0;
    const double h0 = bn->taps[0], h1 = bn->taps[1], h2 = bn->taps[2], h3 = bn->taps[3];
    const uint32_t base = bn->tapBase;
    const double reflB = bn->reflB;
    const double reflA1 = bn->reflA1;
    uint32_t w = bn->write;
    double* ringL = bn->ringL;
    double* ringR = bn->ringR;
    constexpr uint32_t mask = QuantapBinaural::kMask;
    const bool safe = stateFinite(bn) && quantap::dsp::blockInRange(left, right, n);

    const double* cIpsi1 = bn->bq[QuantapBinaural::kIpsiPinna1];
    const double* cIpsi2 = bn->bq[QuantapBinaural::kIpsiPinna2];
    const double* cContra1 = bn->bq[QuantapBinaural::kContraShadow];
    const double* cContra2 = bn->bq[QuantapBinaural::kContraPinna];
    const double* cDf = bn->bq[QuantapBinaural::kDfComp];
    const uint32_t rd0 = bn->reflDelay[0], rd1 = bn->reflDelay[1], rd2 = bn->reflDelay[2];
    const uint32_t rd3 = bn->reflDelay[3], rd4 = bn->reflDelay[4], rd5 = bn->reflDelay[5];
    const double rg0 = bn->reflGain[0], rg1 = bn->reflGain[1], rg2 = bn->reflGain[2];
    const double rg3 = bn->reflGain[3], rg4 = bn->reflGain[4], rg5 = bn->reflGain[5];

    float64x2_t sIpsi1_0{bn->stIpsi1L[0], bn->stIpsi1R[0]};
    float64x2_t sIpsi1_1{bn->stIpsi1L[1], bn->stIpsi1R[1]};
    float64x2_t sIpsi2_0{bn->stIpsi2L[0], bn->stIpsi2R[0]};
    float64x2_t sIpsi2_1{bn->stIpsi2L[1], bn->stIpsi2R[1]};
    float64x2_t sContra1_0{bn->stContra1L[0], bn->stContra1R[0]};
    float64x2_t sContra1_1{bn->stContra1L[1], bn->stContra1R[1]};
    float64x2_t sContra2_0{bn->stContra2L[0], bn->stContra2R[0]};
    float64x2_t sContra2_1{bn->stContra2L[1], bn->stContra2R[1]};
    float64x2_t sDf_0{bn->stDfL[0], bn->stDfR[0]};
    float64x2_t sDf_1{bn->stDfL[1], bn->stDfR[1]};
    float64x2_t reflPrev{bn->reflPrevL, bn->reflPrevR};
    float64x2_t reflLp{bn->reflLpL, bn->reflLpR};

    for (int i = 0; i < n; ++i) {
        const double lRaw = left[i];
        const double rRaw = right[i];
        const double l = safe ? lRaw : (std::isfinite(lRaw) ? std::max(-1e6, std::min(1e6, lRaw)) : lRaw);
        const double r = safe ? rRaw : (std::isfinite(rRaw) ? std::max(-1e6, std::min(1e6, rRaw)) : rRaw);
        const float64x2_t inLR{l, r};

        ringL[w & mask] = l;
        ringR[w & mask] = r;

        const uint32_t at0 = w - base;
        const uint32_t i0 = at0 & mask;
        const uint32_t i1 = (at0 - 1u) & mask;
        const uint32_t i2 = (at0 - 2u) & mask;
        const uint32_t i3 = (at0 - 3u) & mask;
        const float64x2_t d0{ringL[i0], ringR[i0]};
        const float64x2_t d1{ringL[i1], ringR[i1]};
        const float64x2_t d2{ringL[i2], ringR[i2]};
        const float64x2_t d3{ringL[i3], ringR[i3]};
        const float64x2_t delLR = vaddq_f64(
            vfmaq_n_f64(vmulq_n_f64(d0, h0), d1, h1),
            vfmaq_n_f64(vmulq_n_f64(d2, h2), d3, h3));
        const float64x2_t delRL = vextq_f64(delLR, delLR, 1);

        float64x2_t ipsi = stepBiquadStereo(inLR, cIpsi1, sIpsi1_0, sIpsi1_1);
        ipsi = stepBiquadStereo(ipsi, cIpsi2, sIpsi2_0, sIpsi2_1);

        float64x2_t contra = stepBiquadStereo(delRL, cContra1, sContra1_0, sContra1_1);
        contra = stepBiquadStereo(contra, cContra2, sContra2_0, sContra2_1);

        float64x2_t wet = stepBiquadStereo(
            vfmaq_n_f64(vmulq_n_f64(ipsi, ipsiG), contra, contraG), cDf, sDf_0, sDf_1);

        if (runRefl) {
            // kReflSpecs alternates same-side (0, 2, 4) and cross-side (1, 3, 5).
            const uint32_t t0 = (w - rd0) & mask;
            const uint32_t t1 = (w - rd1) & mask;
            const uint32_t t2 = (w - rd2) & mask;
            const uint32_t t3 = (w - rd3) & mask;
            const uint32_t t4 = (w - rd4) & mask;
            const uint32_t t5 = (w - rd5) & mask;
            float64x2_t er = vmulq_n_f64(float64x2_t{ringL[t0], ringR[t0]}, rg0);
            er = vfmaq_n_f64(er, float64x2_t{ringR[t1], ringL[t1]}, rg1);
            er = vfmaq_n_f64(er, float64x2_t{ringL[t2], ringR[t2]}, rg2);
            er = vfmaq_n_f64(er, float64x2_t{ringR[t3], ringL[t3]}, rg3);
            er = vfmaq_n_f64(er, float64x2_t{ringL[t4], ringR[t4]}, rg4);
            er = vfmaq_n_f64(er, float64x2_t{ringR[t5], ringL[t5]}, rg5);
            reflLp = vfmsq_n_f64(vmulq_n_f64(vaddq_f64(er, reflPrev), reflB), reflLp, reflA1);
            reflPrev = er;
            wet = vfmaq_n_f64(vmulq_n_f64(wet, reflScale), reflLp, reflMix);
        }

        ++w;
        const float64x2_t out = vfmaq_n_f64(inLR, vsubq_f64(wet, inLR), weight);
        left[i] = vgetq_lane_f64(out, 0);
        right[i] = vgetq_lane_f64(out, 1);
    }

    bn->write = w;
    bn->reflPrevL = flushTiny(vgetq_lane_f64(reflPrev, 0));
    bn->reflPrevR = flushTiny(vgetq_lane_f64(reflPrev, 1));
    bn->reflLpL = flushTiny(vgetq_lane_f64(reflLp, 0));
    bn->reflLpR = flushTiny(vgetq_lane_f64(reflLp, 1));
    bn->stIpsi1L[0] = flushTiny(vgetq_lane_f64(sIpsi1_0, 0));
    bn->stIpsi1R[0] = flushTiny(vgetq_lane_f64(sIpsi1_0, 1));
    bn->stIpsi1L[1] = flushTiny(vgetq_lane_f64(sIpsi1_1, 0));
    bn->stIpsi1R[1] = flushTiny(vgetq_lane_f64(sIpsi1_1, 1));
    bn->stIpsi2L[0] = flushTiny(vgetq_lane_f64(sIpsi2_0, 0));
    bn->stIpsi2R[0] = flushTiny(vgetq_lane_f64(sIpsi2_0, 1));
    bn->stIpsi2L[1] = flushTiny(vgetq_lane_f64(sIpsi2_1, 0));
    bn->stIpsi2R[1] = flushTiny(vgetq_lane_f64(sIpsi2_1, 1));
    bn->stContra1L[0] = flushTiny(vgetq_lane_f64(sContra1_0, 0));
    bn->stContra1R[0] = flushTiny(vgetq_lane_f64(sContra1_0, 1));
    bn->stContra1L[1] = flushTiny(vgetq_lane_f64(sContra1_1, 0));
    bn->stContra1R[1] = flushTiny(vgetq_lane_f64(sContra1_1, 1));
    bn->stContra2L[0] = flushTiny(vgetq_lane_f64(sContra2_0, 0));
    bn->stContra2R[0] = flushTiny(vgetq_lane_f64(sContra2_0, 1));
    bn->stContra2L[1] = flushTiny(vgetq_lane_f64(sContra2_1, 0));
    bn->stContra2R[1] = flushTiny(vgetq_lane_f64(sContra2_1, 1));
    bn->stDfL[0] = flushTiny(vgetq_lane_f64(sDf_0, 0));
    bn->stDfR[0] = flushTiny(vgetq_lane_f64(sDf_0, 1));
    bn->stDfL[1] = flushTiny(vgetq_lane_f64(sDf_1, 0));
    bn->stDfR[1] = flushTiny(vgetq_lane_f64(sDf_1, 1));
}

} // namespace

void quantap_binaural_prepare(QuantapBinaural* bn, double sampleRate) QUANTAP_RT {
    if (bn == nullptr) return;
    const double fs = clampPCMRate(sampleRate);
    bn->sampleRate = fs;
    bn->fadeFrames = framesFor(kFadeSeconds, fs);
    bn->slewFrames = framesFor(kSlewSeconds, fs);
    loadReflTaps(bn, fs);
    quantap_binaural_reset(bn);
}

void quantap_binaural_reset(QuantapBinaural* bn) QUANTAP_RT {
    if (bn == nullptr) return;
    clearSignal(bn);
    bn->primed = 0;
}

void quantap_binaural_request(QuantapBinaural* bn, int32_t code) QUANTAP_RT {
    if (bn == nullptr) return;
    bn->requested.store(quantap_binaural_code_clamp(code), std::memory_order_release);
}

int32_t quantap_binaural_is_active(const QuantapBinaural* bn) QUANTAP_RT {
    if (bn == nullptr) return 0;
    if (bn->primed == 0) {
        return quantap_binaural_code_preset(bn->requested.load(std::memory_order_acquire)) != 0 ? 1 : 0;
    }
    return (bn->fadeAt > 0 || bn->fadeGoal > 0) ? 1 : 0;
}

void quantap_binaural_process(QuantapBinaural* bn, double* left, double* right, int frames) QUANTAP_RT {
    quantap::dsp::runFadeSlewProcess<QuantapBinaural, int32_t>(
        bn, left, right, frames, snap, retarget, stepParams, stepFade, kernel, stateFinite, clearSignal);
}

double quantap_binaural_fade_seconds(void) { return kFadeSeconds; }
double quantap_binaural_slew_seconds(void) { return kSlewSeconds; }

int32_t quantap_binaural_code_make(int32_t preset, int32_t earlyReflections) {
    const int32_t p = preset & quantapBinauralPresetMask;
    if (preset < 0 || preset > quantapBinauralWide || p == quantapBinauralOff) return quantapBinauralOff;
    return p | (earlyReflections != 0 ? quantapBinauralEarlyReflections : 0);
}

int32_t quantap_binaural_code_preset(int32_t code) {
    return code & quantapBinauralPresetMask;
}

int32_t quantap_binaural_code_early_reflections(int32_t code) {
    return quantap_binaural_code_preset(code) != quantapBinauralOff &&
                   (code & quantapBinauralEarlyReflections) != 0
               ? 1
               : 0;
}

int32_t quantap_binaural_code_clamp(int32_t code) {
    return quantap_binaural_code_make(
        quantap_binaural_code_preset(code),
        quantap_binaural_code_early_reflections(code));
}

int32_t quantap_binaural_restore_code(int32_t hasSaved, int32_t saved) {
    return hasSaved != 0 ? quantap_binaural_code_clamp(saved) : quantapBinauralOff;
}

void quantap_binaural_design(int32_t code, double sampleRate, QuantapBinauralDesign* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    const double fs = clampPCMRate(sampleRate);
    const int32_t c = quantap_binaural_code_clamp(code);
    const int32_t preset = quantap_binaural_code_preset(c);
    const int32_t refl = quantap_binaural_code_early_reflections(c);
    out->sampleRate = fs;
    out->preset = preset;
    out->earlyReflections = refl;
    out->active = preset != quantapBinauralOff ? 1 : 0;
    setIdentityBiquad(out->ipsiPinna1);
    setIdentityBiquad(out->ipsiPinna2);
    setIdentityBiquad(out->contraShadow);
    setIdentityBiquad(out->contraPinna);
    setIdentityBiquad(out->dfComp);
    const double wRefl = std::tan(kPi * std::min(kReflCutoffHz, 0.45 * fs) / fs);
    out->reflA1 = (wRefl - 1.0) / (wRefl + 1.0);
    out->reflB = wRefl / (1.0 + wRefl);
    out->ipsiGain = 1.0;
    out->reflectionScale = 1.0;
    if (out->active == 0) return;

    const BinauralPreset& p = kPresets[preset];
    out->azimuthDeg = p.azimuthDeg;
    const double rad = p.azimuthDeg * (kPi / 180.0);
    // Woodworth-Schlosberg spherical head ITD.
    out->itdSeconds = (kHeadRadiusM / kSoundSpeedMps) * (rad + std::sin(rad));
    out->delaySamples = std::min(out->itdSeconds * fs, static_cast<double>(QuantapBinaural::kRing - 8));

    // Normalize ipsi/contra for unity diffuse-field LF power: g_i^2 + g_c^2 = 1.
    const double norm = 1.0 / std::hypot(1.0, p.contraLfGain);
    out->ipsiGain = norm;
    out->contraGain = p.contraLfGain * norm;

    designPeak(3100.0, p.pinnaPeakDb, 1.6, fs, out->ipsiPinna1);
    designPeak(7800.0, p.pinnaNotchDb, 2.4, fs, out->ipsiPinna2);
    designHighShelf(p.shadowCutoffHz, p.shadowGainDb, 0.65, fs, out->contraShadow);
    designPeak(4400.0, p.contraPinnaDipDb, 1.5, fs, out->contraPinna);

    // Diffuse-field HF compensation restores the HF energy lost in the contralateral head-shadow.
    const double contraHfGain = p.contraLfGain * std::pow(10.0, p.shadowGainDb / 20.0);
    const double lfPower = 1.0 + p.contraLfGain * p.contraLfGain;
    const double hfPower = 1.0 + contraHfGain * contraHfGain;
    const double dfCompDb = 10.0 * std::log10(lfPower / std::max(hfPower, 1e-12));
    designHighShelf(p.shadowCutoffHz, dfCompDb, 0.65, fs, out->dfComp);

    if (refl != 0) {
        out->reflectionScale = 1.0 / std::sqrt(1.0 + reflTotalPower());
    }
}
