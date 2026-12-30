#include "DSPCrossfeed.hpp"
#include "DSPBlock.h"
#include "DSPStageFadeSlew.hpp"
#include <arm_neon.h>
#include <cmath>
#include <cstring>
#include "DSPCrossfeed.h"
#include "AudioDeadlineShared.h"
#include <algorithm>

namespace {

using quantap::dsp::clampPCMRate;
using quantap::dsp::flushTiny;
using quantap::dsp::framesFor;

void clearSignal(QuantapCrossfeed* xf) QUANTAP_RT {
    std::memset(xf->ring, 0, sizeof(xf->ring));
    xf->write = 0;
    xf->sidePrev = 0;
    xf->bassY = 0;
    xf->crossPrev = 0;
    xf->y1 = 0;
    xf->y1Prev = 0;
    xf->y = 0;
}

void loadTaps(QuantapCrossfeed* xf) QUANTAP_RT {
    // 4-point Lagrange on taps base..base+3; centred (t in [1, 2)) once delay >= 1.
    const double d = xf->delay;
    const double whole = std::floor(d);
    const uint32_t base = whole >= 1 ? (uint32_t)whole - 1 : 0;
    const double t = d - (double)base;
    xf->tapBase = base;
    xf->taps[0] = -(t - 1) * (t - 2) * (t - 3) / 6;
    xf->taps[1] = t * (t - 2) * (t - 3) / 2;
    xf->taps[2] = -t * (t - 1) * (t - 3) / 2;
    xf->taps[3] = t * (t - 1) * (t - 2) / 6;
    xf->tapDelay = d;
}

void setParams(QuantapCrossfeed* xf, const QuantapCrossfeedDesign& d) QUANTAP_RT {
    xf->gb = xf->gbTo = d.gb;
    xf->b = xf->bTo = d.b;
    xf->a1 = xf->a1To = d.a1;
    xf->delay = xf->delayTo = d.delaySamples;
    xf->depth = xf->depthTo = d.bassDepth;
    xf->bassB = d.bassB;
    xf->bassA1 = d.bassA1;
    xf->slewLeft = 0;
    loadTaps(xf);
}

void slewTo(QuantapCrossfeed* xf, const QuantapCrossfeedDesign& d) QUANTAP_RT {
    if (xf->gb == d.gb && xf->b == d.b && xf->a1 == d.a1 && xf->delay == d.delaySamples && xf->depth == d.bassDepth) {
        xf->slewLeft = 0;
        xf->gbTo = d.gb;
        xf->bTo = d.b;
        xf->a1To = d.a1;
        xf->delayTo = d.delaySamples;
        xf->depthTo = d.bassDepth;
        return;
    }
    const double n = (double)xf->slewFrames;
    xf->gbTo = d.gb;
    xf->bTo = d.b;
    xf->a1To = d.a1;
    xf->delayTo = d.delaySamples;
    xf->depthTo = d.bassDepth;
    xf->gbStep = (xf->gbTo - xf->gb) / n;
    xf->bStep = (xf->bTo - xf->b) / n;
    xf->a1Step = (xf->a1To - xf->a1) / n;
    xf->delayStep = (xf->delayTo - xf->delay) / n;
    xf->depthStep = (xf->depthTo - xf->depth) / n;
    xf->bassB = d.bassB;
    xf->bassA1 = d.bassA1;
    xf->slewLeft = xf->slewFrames;
}

void snap(QuantapCrossfeed* xf, int32_t code) QUANTAP_RT {
    QuantapCrossfeedDesign d;
    quantap_crossfeed_design(code, xf->sampleRate, &d);
    xf->code = code;
    clearSignal(xf);
    setParams(xf, d);
    xf->fadeAt = xf->fadeGoal = d.active != 0 ? xf->fadeFrames : 0;
    xf->weight = d.active != 0 ? 1.0 : 0.0;
    xf->primed = 1;
}

void retarget(QuantapCrossfeed* xf, int32_t code) QUANTAP_RT {
    QuantapCrossfeedDesign d;
    quantap_crossfeed_design(code, xf->sampleRate, &d);
    xf->code = code;
    if (d.active == 0) {
        xf->fadeGoal = 0;
        return;
    }
    if (xf->fadeAt == 0) {
        clearSignal(xf);
        setParams(xf, d);
    } else {
        slewTo(xf, d);
    }
    xf->fadeGoal = xf->fadeFrames;
}

bool stateFinite(const QuantapCrossfeed* xf) QUANTAP_RT {
    return std::isfinite(xf->y) && std::isfinite(xf->y1) && std::isfinite(xf->y1Prev) &&
           std::isfinite(xf->bassY) && std::isfinite(xf->crossPrev) && std::isfinite(xf->sidePrev);
}

void stepParams(QuantapCrossfeed* xf) QUANTAP_RT {
    if (--xf->slewLeft == 0) {
        xf->gb = xf->gbTo;
        xf->b = xf->bTo;
        xf->a1 = xf->a1To;
        xf->delay = xf->delayTo;
        xf->depth = xf->depthTo;
    } else {
        xf->gb += xf->gbStep;
        xf->b += xf->bStep;
        xf->a1 += xf->a1Step;
        xf->delay += xf->delayStep;
        xf->depth += xf->depthStep;
    }
    if (xf->delay != xf->tapDelay) loadTaps(xf);
}

void stepFade(QuantapCrossfeed* xf) QUANTAP_RT {
    xf->fadeAt += xf->fadeGoal > xf->fadeAt ? 1 : -1;
    xf->weight = quantap_tone_crossfade_weight((double)xf->fadeAt / (double)xf->fadeFrames);
}

} // namespace

void quantap_crossfeed_prepare(QuantapCrossfeed* xf, double sampleRate) QUANTAP_RT {
    if (xf == nullptr) return;
    QuantapCrossfeedDesign d;
    quantap_crossfeed_design(quantapCrossfeedOff, sampleRate, &d);
    xf->sampleRate = d.sampleRate;
    xf->fadeFrames = framesFor(quantap_crossfeed_fade_seconds(), d.sampleRate);
    xf->slewFrames = framesFor(quantap_crossfeed_slew_seconds(), d.sampleRate);
    quantap_crossfeed_reset(xf);
}

void quantap_crossfeed_reset(QuantapCrossfeed* xf) QUANTAP_RT {
    if (xf == nullptr) return;
    clearSignal(xf);
    xf->primed = 0;
}

void quantap_crossfeed_request(QuantapCrossfeed* xf, int32_t code) QUANTAP_RT {
    if (xf == nullptr) return;
    xf->requested.store(quantap_crossfeed_code_clamp(code), std::memory_order_release);
}

int32_t quantap_crossfeed_is_active(const QuantapCrossfeed* xf) QUANTAP_RT {
    if (xf == nullptr) return 0;
    if (xf->primed == 0) return quantap_crossfeed_code_preset(xf->requested.load(std::memory_order_acquire)) != 0 ? 1 : 0;
    return xf->fadeAt > 0 || xf->fadeGoal > 0 ? 1 : 0;
}

namespace {

bool blockInRange(const double* __restrict left, const double* __restrict right, int n) QUANTAP_RT {
    const float64x2_t vLim = vdupq_n_f64(1e6);
    uint64x2_t ok = vdupq_n_u64(~uint64_t{0});
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const uint64x2_t m0 = vcleq_f64(vabsq_f64(vld1q_f64(left + i)), vLim);
        const uint64x2_t m1 = vcleq_f64(vabsq_f64(vld1q_f64(left + i + 2)), vLim);
        const uint64x2_t m2 = vcleq_f64(vabsq_f64(vld1q_f64(right + i)), vLim);
        const uint64x2_t m3 = vcleq_f64(vabsq_f64(vld1q_f64(right + i + 2)), vLim);
        ok = vandq_u64(ok, vandq_u64(vandq_u64(m0, m1), vandq_u64(m2, m3)));
    }
    if ((vgetq_lane_u64(ok, 0) & vgetq_lane_u64(ok, 1)) == 0) {
        return false;
    }
    for (; i < n; ++i) {
        if (!(std::fabs(left[i]) <= 1e6) || !(std::fabs(right[i]) <= 1e6)) {
            return false;
        }
    }
    return true;
}

// Fixed-parameter kernel (ramped frames pass n=1 so output is block-size independent).
void kernel(QuantapCrossfeed* __restrict xf, double* __restrict left, double* __restrict right, int n) QUANTAP_RT {
    const double gb = xf->gb, b = xf->b, a1 = xf->a1, depth = xf->depth, weight = xf->weight;
    const double bassB = xf->bassB, bassA1 = xf->bassA1;
    const double h0 = xf->taps[0], h1 = xf->taps[1], h2 = xf->taps[2], h3 = xf->taps[3];
    const uint32_t base = xf->tapBase;
    double sidePrev = xf->sidePrev, bassY = xf->bassY, crossPrev = xf->crossPrev;
    double y1 = xf->y1, y1Prev = xf->y1Prev, y = xf->y;
    uint32_t w = xf->write;
    double* ring = xf->ring;
    constexpr uint32_t mask = QuantapCrossfeed::kMask;
    if (stateFinite(xf) && blockInRange(left, right, n)) {
        for (int i = 0; i < n; ++i) {
            const double l = left[i];
            const double r = right[i];
            const double side = l - r;
            bassY = bassB * (side + sidePrev) - bassA1 * bassY;
            sidePrev = side;
            const double centred = side - depth * bassY;
            ring[w & mask] = std::max(-1e6, std::min(1e6, centred));
            const uint32_t at = w - base;
            const double delayed = h0 * ring[at & mask] + h1 * ring[(at - 1) & mask] + h2 * ring[(at - 2) & mask] + h3 * ring[(at - 3) & mask];
            y1 = b * (delayed + crossPrev) - a1 * y1;
            crossPrev = delayed;
            y = gb * (y1 + y1Prev) - a1 * y;
            y1Prev = y1;
            ++w;
            const double t = weight * ((side - centred) * 0.5 + y);
            if (t != 0) {
                left[i] = l - t;
                right[i] = r + t;
            }
        }
    } else {
        for (int i = 0; i < n; ++i) {
            const double lRaw = left[i];
            const double rRaw = right[i];
            // Leave NaN/Inf untouched so runFadeSlewProcess resets state; clamp huge finite values against overflow.
            const double l = std::isfinite(lRaw) ? std::max(-1e6, std::min(1e6, lRaw)) : lRaw;
            const double r = std::isfinite(rRaw) ? std::max(-1e6, std::min(1e6, rRaw)) : rRaw;
            const double side = l - r;
            bassY = bassB * (side + sidePrev) - bassA1 * bassY;
            sidePrev = side;
            const double centred = side - depth * bassY;
            ring[w & mask] = std::isfinite(centred) ? std::max(-1e6, std::min(1e6, centred)) : centred;
            const uint32_t at = w - base;
            const double delayed = h0 * ring[at & mask] + h1 * ring[(at - 1) & mask] + h2 * ring[(at - 2) & mask] + h3 * ring[(at - 3) & mask];
            y1 = b * (delayed + crossPrev) - a1 * y1;
            crossPrev = delayed;
            y = gb * (y1 + y1Prev) - a1 * y;
            y1Prev = y1;
            ++w;
            const double t = weight * ((side - centred) * 0.5 + y);
            if (t != 0) {
                left[i] = l - t;
                right[i] = r + t;
            }
        }
    }
    xf->sidePrev = sidePrev;
    xf->bassY = flushTiny(bassY);
    xf->crossPrev = crossPrev;
    xf->y1 = flushTiny(y1);
    xf->y1Prev = flushTiny(y1Prev);
    xf->y = flushTiny(y);
    xf->write = w;
}

} // namespace

void quantap_crossfeed_process(QuantapCrossfeed* xf, double* left, double* right, int frames) QUANTAP_RT {
    quantap::dsp::runFadeSlewProcess<QuantapCrossfeed, int32_t>(
        xf, left, right, frames, snap, retarget, stepParams, stepFade, kernel, stateFinite, clearSignal);
}

namespace {

struct Preset {
    double tau;
    double cutoffHz;
    double feedRatio;
};

// Subtle −9.0 dB, Natural −6.5 dB, Speaker −5.0 dB of LF crossfeed.
constexpr Preset kPresets[4] = {
    {0, 0, 0},
    {220e-6, 1100, 0.35481338923357547},
    {261e-6, 1000, 0.4731512589614805},
    {310e-6, 950, 0.5623413251903491},
};

constexpr double kMaxDelaySeconds = 0.001;
constexpr double kMaxFeedRatio = 0.95;
constexpr double kBassHz = 100;
constexpr double kBassDepth = 0.8;
constexpr double kFadeSeconds = 0.015;
constexpr double kSlewSeconds = 0.020;

void firstOrderLowPass(double hz, double fs, double* w0, double* a1, double* b) {
    *w0 = std::tan(M_PI * hz / fs);
    *a1 = (*w0 - 1) / (*w0 + 1);
    *b = *w0 / (1 + *w0);
}

} // namespace

double quantap_crossfeed_max_delay_seconds(void) { return kMaxDelaySeconds; }
double quantap_crossfeed_fade_seconds(void) { return kFadeSeconds; }
double quantap_crossfeed_slew_seconds(void) { return kSlewSeconds; }

int32_t quantap_crossfeed_code_make(int32_t preset, int32_t bassCentre) {
    const int32_t p = preset & quantapCrossfeedPresetMask;
    if (preset < 0 || preset > quantapCrossfeedWide || p == quantapCrossfeedOff) return quantapCrossfeedOff;
    return p | (bassCentre != 0 ? quantapCrossfeedBassCentre : 0);
}

int32_t quantap_crossfeed_code_preset(int32_t code) {
    return code & quantapCrossfeedPresetMask;
}

int32_t quantap_crossfeed_code_bass_centre(int32_t code) {
    return quantap_crossfeed_code_preset(code) != quantapCrossfeedOff && (code & quantapCrossfeedBassCentre) != 0 ? 1 : 0;
}

int32_t quantap_crossfeed_code_clamp(int32_t code) {
    return quantap_crossfeed_code_make(quantap_crossfeed_code_preset(code), quantap_crossfeed_code_bass_centre(code));
}

int32_t quantap_crossfeed_restore_code(int32_t hasSaved, int32_t saved) {
    return hasSaved != 0 ? quantap_crossfeed_code_clamp(saved) : quantapCrossfeedOff;
}

void quantap_crossfeed_design(int32_t code, double sampleRate, QuantapCrossfeedDesign* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    const double fs = clampPCMRate(sampleRate);
    const int32_t c = quantap_crossfeed_code_clamp(code);
    const Preset& p = kPresets[quantap_crossfeed_code_preset(c)];
    out->sampleRate = fs;
    out->preset = quantap_crossfeed_code_preset(c);
    out->active = out->preset != quantapCrossfeedOff ? 1 : 0;
    double bassW0 = 0;
    firstOrderLowPass(kBassHz, fs, &bassW0, &out->bassA1, &out->bassB);
    out->bassDepth = quantap_crossfeed_code_bass_centre(c) != 0 ? kBassDepth : 0;
    if (out->active == 0) return;
    out->tauSeconds = p.tau;
    out->cutoffHz = p.cutoffHz;
    out->feedRatio = std::clamp(p.feedRatio, 0.0, kMaxFeedRatio);
    out->crossGain = out->feedRatio / (1 + out->feedRatio);
    // 2nd-order critically damped (Q=0.5, 12 dB/oct): -3 dB pole warp & exact DC group delay.
    out->w0 = std::tan(M_PI * p.cutoffHz / fs) / std::sqrt(std::sqrt(2.0) - 1.0);
    out->a1 = (out->w0 - 1.0) / (out->w0 + 1.0);
    out->b = out->w0 / (1.0 + out->w0);
    out->gb = out->crossGain * out->b;
    const double lowPassDelay = 1.0 / (fs * out->w0);
    const double extra = std::max(0.0, p.tau - lowPassDelay);
    out->delaySamples = std::min(extra * fs, kMaxDelaySeconds * fs);
}
