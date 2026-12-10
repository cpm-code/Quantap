#include "DSPCrossfeed.hpp"
#include "DSPBlock.h"
#include <cmath>
#include <cstring>
#include "DSPCrossfeed.h"
#include "AudioDeadlineShared.h"
#include <algorithm>

namespace {

// Flush recursive state below this to prevent denormal tails if FTZ/DAZ is off.
constexpr double kTiny = 1e-30;

double flushTiny(double v) QUANTAP_RT { return std::fabs(v) < kTiny ? 0.0 : v; }

int32_t framesFor(double seconds, double fs) QUANTAP_RT {
    const double n = std::round(seconds * fs);
    return n < 1 ? 1 : (int32_t)n;
}

void clearSignal(QuantapCrossfeed* xf) QUANTAP_RT {
    std::memset(xf->ring, 0, sizeof(xf->ring));
    xf->write = 0;
    xf->sidePrev = 0;
    xf->bassY = 0;
    xf->crossPrev = 0;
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
    xf->a1 = xf->a1To = d.a1;
    xf->delay = xf->delayTo = d.delaySamples;
    xf->depth = xf->depthTo = d.bassDepth;
    xf->bassB = d.bassB;
    xf->bassA1 = d.bassA1;
    xf->slewLeft = 0;
    loadTaps(xf);
}

void slewTo(QuantapCrossfeed* xf, const QuantapCrossfeedDesign& d) QUANTAP_RT {
    if (xf->gb == d.gb && xf->a1 == d.a1 && xf->delay == d.delaySamples && xf->depth == d.bassDepth) {
        xf->slewLeft = 0;
        xf->gbTo = d.gb;
        xf->a1To = d.a1;
        xf->delayTo = d.delaySamples;
        xf->depthTo = d.bassDepth;
        return;
    }
    const double n = (double)xf->slewFrames;
    xf->gbTo = d.gb;
    xf->a1To = d.a1;
    xf->delayTo = d.delaySamples;
    xf->depthTo = d.bassDepth;
    xf->gbStep = (xf->gbTo - xf->gb) / n;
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
    return std::isfinite(xf->y) && std::isfinite(xf->bassY) && std::isfinite(xf->crossPrev) && std::isfinite(xf->sidePrev);
}

void stepParams(QuantapCrossfeed* xf) QUANTAP_RT {
    if (--xf->slewLeft == 0) {
        xf->gb = xf->gbTo;
        xf->a1 = xf->a1To;
        xf->delay = xf->delayTo;
        xf->depth = xf->depthTo;
    } else {
        xf->gb += xf->gbStep;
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

// Fixed-parameter kernel (ramped frames pass n=1 so output is block-size independent).
void kernel(QuantapCrossfeed* __restrict xf, double* __restrict left, double* __restrict right, int n) QUANTAP_RT {
    const double gb = xf->gb, a1 = xf->a1, depth = xf->depth, weight = xf->weight;
    const double bassB = xf->bassB, bassA1 = xf->bassA1;
    const double h0 = xf->taps[0], h1 = xf->taps[1], h2 = xf->taps[2], h3 = xf->taps[3];
    const uint32_t base = xf->tapBase;
    double sidePrev = xf->sidePrev, bassY = xf->bassY, crossPrev = xf->crossPrev, y = xf->y;
    uint32_t w = xf->write;
    double* ring = xf->ring;
    constexpr uint32_t mask = QuantapCrossfeed::kMask;
    for (int i = 0; i < n; ++i) {
        const double l = left[i];
        const double r = right[i];
        const double side = l - r;
        bassY = flushTiny(bassB * (side + sidePrev) - bassA1 * bassY);
        sidePrev = side;
        const double centred = side - depth * bassY;
        ring[w & mask] = centred;
        const uint32_t at = w - base;
        const double delayed = h0 * ring[at & mask] + h1 * ring[(at - 1) & mask] + h2 * ring[(at - 2) & mask] + h3 * ring[(at - 3) & mask];
        y = flushTiny(gb * (delayed + crossPrev) - a1 * y);
        crossPrev = delayed;
        ++w;
        const double t = weight * ((side - centred) * 0.5 + y);
        if (t != 0) {
            left[i] = l - t;
            right[i] = r + t;
        }
    }
    xf->sidePrev = sidePrev;
    xf->bassY = bassY;
    xf->crossPrev = crossPrev;
    xf->y = y;
    xf->write = w;
}

} // namespace

void quantap_crossfeed_process(QuantapCrossfeed* xf, double* left, double* right, int frames) QUANTAP_RT {
    if (xf == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    const int32_t want = xf->requested.load(std::memory_order_acquire);
    if (xf->primed == 0) {
        snap(xf, want);
    } else if (want != xf->code) {
        retarget(xf, want);
    }
    if (xf->fadeAt == 0 && xf->fadeGoal == 0) return;

    int i = 0;
    while (i < frames) {
        if (xf->slewLeft > 0 || xf->fadeAt != xf->fadeGoal) {
            if (xf->slewLeft > 0) stepParams(xf);
            if (xf->fadeAt != xf->fadeGoal) stepFade(xf);
            kernel(xf, left + i, right + i, 1);
            ++i;
        } else {
            kernel(xf, left + i, right + i, frames - i);
            i = frames;
        }
    }

    if (!stateFinite(xf)) clearSignal(xf);
    if (xf->fadeAt == 0 && xf->fadeGoal == 0) clearSignal(xf);
}

namespace {

struct Preset {
    double tau;
    double cutoffHz;
    double feedRatio;
};

// Subtle −8 dB, Natural −6 dB, Wide −5 dB of LF crossfeed (gx = 10^(−5/20)).
constexpr Preset kPresets[4] = {
    {0, 0, 0},
    {220e-6, 750, 0.40},
    {261e-6, 700, 0.50},
    {310e-6, 650, 0.5623413251903491},
};

constexpr double kMinRate = kPCMMinRate;
constexpr double kMaxRate = kPCMMaxRate;
constexpr double kMaxDelaySeconds = 0.001;
constexpr double kMaxFeedRatio = 0.95;
constexpr double kBassHz = 100;
constexpr double kBassDepth = 0.8;
constexpr double kFadeSeconds = 0.015;
constexpr double kSlewSeconds = 0.020;

double clampRate(double fs) {
    if (!(fs >= kMinRate)) return kMinRate;
    return std::min(fs, kMaxRate);
}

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
    const double fs = clampRate(sampleRate);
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
    firstOrderLowPass(p.cutoffHz, fs, &out->w0, &out->a1, &out->b);
    out->gb = out->crossGain * out->b;
    // Bilinear one-pole LF group delay is exactly 1 / (2·fs·w0) seconds.
    const double lowPassDelay = 1 / (2 * fs * out->w0);
    const double extra = std::max(0.0, p.tau - lowPassDelay);
    out->delaySamples = std::min(extra * fs, kMaxDelaySeconds * fs);
}
