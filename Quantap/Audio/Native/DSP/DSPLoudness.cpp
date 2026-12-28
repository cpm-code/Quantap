#include "DSPLoudness.hpp"
#include "QuantapDbLin.hpp"
#include "DSPBlock.h"
#include "DSPStageFadeSlew.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstring>

namespace {

using quantap::dsp::clampPCMRate;
using quantap::dsp::framesFor;

constexpr double kFadeSeconds = 0.025;
constexpr double kSlewSeconds = 0.040;
constexpr double kRefPhon = 80.0;
constexpr double kMinPhon = 20.0;
constexpr double kMaxAttenDb = 40.0;

// ISO 226:2003/2023 parameters at 30 Hz, 80 Hz, 1000 Hz, 3150 Hz, and 14000 Hz.
struct ISO226Band {
    double freqHz;
    double alpha;
    double lU;
    double threshold;
};

constexpr ISO226Band kISO30Hz{30.0, 0.506, -34.2, 60.4};
constexpr ISO226Band kISO80Hz{80.0, 0.371, -13.1, 29.8};
constexpr ISO226Band kISO1kHz{1000.0, 0.250, 0.0, 2.4};
constexpr ISO226Band kISO3150Hz{3150.0, 0.201, 6.2, -4.0};
constexpr ISO226Band kISO14kHz{14000.0, 0.258, -14.0, 28.0};

double iso226SPL(const ISO226Band& b, double phon) QUANTAP_RT {
    const double aF = 4.47e-3 * (std::pow(10.0, 0.025 * phon) - 1.15) + std::pow(0.4 * std::pow(10.0, (b.threshold + b.lU) * 0.1 - 9.0), b.alpha);
    return (10.0 / b.alpha) * std::log10(std::max(aF, 1e-18)) - b.lU + 94.0;
}

double iso226DeltaFromRef(const ISO226Band& b, double phon) QUANTAP_RT {
    const double atCur = iso226SPL(b, phon) - iso226SPL(kISO1kHz, phon);
    const double atRef = iso226SPL(b, kRefPhon) - iso226SPL(kISO1kHz, kRefPhon);
    return std::max(0.0, atCur - atRef);
}

double iso226SignedDeltaFromRef(const ISO226Band& b, double phon) QUANTAP_RT {
    const double atCur = iso226SPL(b, phon) - iso226SPL(kISO1kHz, phon);
    const double atRef = iso226SPL(b, kRefPhon) - iso226SPL(kISO1kHz, kRefPhon);
    return atCur - atRef;
}

void setIdentity(double* c) QUANTAP_RT {
    c[0] = 1.0;
    c[1] = 0.0;
    c[2] = 0.0;
    c[3] = 0.0;
    c[4] = 0.0;
}

// 2nd-order peaking EQ for ISO 226:2023 presence contour (3.15 kHz).
void designMatchedPeak(double fc, double q, double gainDb, double fs, double* c) QUANTAP_RT {
    if (std::abs(gainDb) < 1e-6 || fc >= 0.45 * fs) {
        setIdentity(c);
        return;
    }
    const double w0 = 2.0 * M_PI * fc / fs;
    const double sqrtG = std::pow(10.0, gainDb / 40.0);
    const double alpha = std::sin(w0) / (2.0 * std::max(q, 0.1));
    const double cosW0 = std::cos(w0);
    const double rb0 = 1.0 + alpha * sqrtG;
    const double rb1 = -2.0 * cosW0;
    const double rb2 = 1.0 - alpha * sqrtG;
    const double ra0 = 1.0 + alpha / sqrtG;
    const double ra1 = -2.0 * cosW0;
    const double ra2 = 1.0 - alpha / sqrtG;
    const double invRa0 = 1.0 / ra0;
    c[0] = rb0 * invRa0;
    c[1] = rb1 * invRa0;
    c[2] = rb2 * invRa0;
    c[3] = ra1 * invRa0;
    c[4] = ra2 * invRa0;
}

void designShelf(bool highShelf, double fc, double q, double gainDb, double fs, double* c) QUANTAP_RT {
    const double nyqLimit = highShelf ? 0.49 * fs : 0.45 * fs;
    if (std::abs(gainDb) < 1e-6 || fc >= nyqLimit) {
        setIdentity(c);
        return;
    }
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * M_PI * fc / fs;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / (2.0 * q);
    const double twoSqrtAAlpha = 2.0 * std::sqrt(a) * alpha;
    double b0, b1, b2, a0, a1, a2;
    if (highShelf) {
        b0 = a * ((a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha);
        b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosW0);
        b2 = a * ((a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha);
        a0 = (a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha;
        a1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosW0);
        a2 = (a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha;
    } else {
        b0 = a * ((a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha);
        b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosW0);
        b2 = a * ((a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha);
        a0 = (a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha;
        a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosW0);
        a2 = (a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha;
    }
    const double invA0 = 1.0 / a0;
    c[0] = b0 * invA0;
    c[1] = b1 * invA0;
    c[2] = b2 * invA0;
    c[3] = a1 * invA0;
    c[4] = a2 * invA0;
}

double biquadMagSq(const double* c, double cosW, double cos2W, double sinW, double sin2W) QUANTAP_RT {
    const double nr = c[0] + c[1] * cosW + c[2] * cos2W;
    const double ni = -c[1] * sinW - c[2] * sin2W;
    const double dr = 1.0 + c[3] * cosW + c[4] * cos2W;
    const double di = -c[3] * sinW - c[4] * sin2W;
    const double den = dr * dr + di * di;
    return den > 0.0 ? (nr * nr + ni * ni) / den : 1.0;
}

double cascadeGainDbAt(const double* coeffs, double hz, double fs) QUANTAP_RT {
    if (hz >= 0.49 * fs) return 0.0;
    const double w = 2.0 * M_PI * hz / fs;
    const double cosW = std::cos(w);
    const double sinW = std::sin(w);
    const double cos2W = std::cos(2.0 * w);
    const double sin2W = std::sin(2.0 * w);
    double magSq = 1.0;
    for (int s = 0; s < QuantapLoudness::kSections; ++s) {
        magSq *= biquadMagSq(coeffs + s * 5, cosW, cos2W, sinW, sin2W);
    }
    return 10.0 * std::log10(std::max(magSq, 1e-18));
}

void clearState(QuantapLoudness* ld) QUANTAP_RT {
    std::memset(ld->stateL, 0, sizeof(ld->stateL));
    std::memset(ld->stateR, 0, sizeof(ld->stateR));
}

void designLoudnessCoeffs(double attenDb, double strength, double fs, double* coeffs) QUANTAP_RT {
    for (int s = 0; s < QuantapLoudness::kSections; ++s) {
        setIdentity(coeffs + s * 5);
    }
    if (attenDb <= 0.0 || strength <= 0.0) {
        return;
    }
    const double phon = std::clamp(kRefPhon - attenDb, kMinPhon, kRefPhon);
    const double d30 = iso226DeltaFromRef(kISO30Hz, phon) * strength;
    const double d80 = iso226DeltaFromRef(kISO80Hz, phon) * strength;
    const double d3150 = std::clamp(iso226SignedDeltaFromRef(kISO3150Hz, phon) * strength, -4.0, 4.0);
    const double d14k = iso226DeltaFromRef(kISO14kHz, phon) * strength;

    const double gMid = d80;
    const double gSub = std::max(0.0, d30 - 0.85 * gMid);
    const double gHigh = d14k;

    designShelf(false, 38.0, 0.65, gSub, fs, coeffs + 0);
    designShelf(false, 105.0, 0.55, gMid, fs, coeffs + 5);
    designMatchedPeak(3150.0, 1.2, d3150, fs, coeffs + 10);
    designShelf(true, 7500.0, 0.65, gHigh, fs, coeffs + 15);
}

void setParams(QuantapLoudness* ld, const QuantapLoudnessDesign& d) QUANTAP_RT {
    for (int i = 0; i < QuantapLoudness::kCoeffs; ++i) {
        ld->coeffs[i] = d.coeffs[i];
    }
    ld->attenCur = ld->attenTo = d.attenDb;
    ld->attenStep = 0.0;
    ld->strengthCur = ld->strengthTo = d.strength;
    ld->strengthStep = 0.0;
    ld->gain = ld->gainTo = d.headroomGain;
    ld->gainStep = 0.0;
    ld->slewLeft = 0;
    ld->slewCountdown = 0;
}

void slewTo(QuantapLoudness* ld, const QuantapLoudnessDesign& d) QUANTAP_RT {
    if (ld->slewFrames <= 1) {
        setParams(ld, d);
        return;
    }
    const double n = (double)ld->slewFrames;
    ld->attenTo = d.attenDb;
    ld->attenStep = (d.attenDb - ld->attenCur) / n;
    ld->strengthTo = d.strength;
    ld->strengthStep = (d.strength - ld->strengthCur) / n;
    ld->gainTo = d.headroomGain;
    ld->gainStep = (d.headroomGain - ld->gain) / n;
    ld->slewLeft = ld->slewFrames;
    ld->slewCountdown = 0;
}

void snap(QuantapLoudness* ld, uint64_t code) QUANTAP_RT {
    QuantapLoudnessDesign d;
    quantap_loudness_design(code, ld->sampleRate, &d);
    ld->code = code;
    clearState(ld);
    setParams(ld, d);
    ld->fadeAt = ld->fadeGoal = d.active != 0 ? ld->fadeFrames : 0;
    ld->weight = d.active != 0 ? 1.0 : 0.0;
    ld->primed = 1;
}

void retarget(QuantapLoudness* ld, uint64_t code) QUANTAP_RT {
    QuantapLoudnessDesign d;
    quantap_loudness_design(code, ld->sampleRate, &d);
    ld->code = code;
    if (d.active == 0) {
        ld->fadeGoal = 0;
        return;
    }
    if (ld->fadeAt == 0) {
        clearState(ld);
        setParams(ld, d);
    } else {
        slewTo(ld, d);
    }
    ld->fadeGoal = ld->fadeFrames;
}

bool stateFinite(const QuantapLoudness* ld) QUANTAP_RT {
    for (double v : ld->stateL) {
        if (!std::isfinite(v)) return false;
    }
    for (double v : ld->stateR) {
        if (!std::isfinite(v)) return false;
    }
    return true;
}

void stepParams(QuantapLoudness* ld) QUANTAP_RT {
    if (--ld->slewLeft == 0) {
        ld->attenCur = ld->attenTo;
        ld->strengthCur = ld->strengthTo;
        ld->gain = ld->gainTo;
        designLoudnessCoeffs(ld->attenCur, ld->strengthCur, ld->sampleRate, ld->coeffs);
        ld->slewCountdown = 0;
    } else {
        ld->attenCur += ld->attenStep;
        ld->strengthCur += ld->strengthStep;
        ld->gain += ld->gainStep;
        if (ld->slewCountdown <= 0) {
            designLoudnessCoeffs(ld->attenCur, ld->strengthCur, ld->sampleRate, ld->coeffs);
            ld->slewCountdown = QuantapLoudness::kSlewDesignStride;
        } else {
            --ld->slewCountdown;
        }
    }
}

void stepFade(QuantapLoudness* ld) QUANTAP_RT {
    ld->fadeAt += ld->fadeGoal > ld->fadeAt ? 1 : -1;
    ld->weight = quantap_tone_crossfade_weight((double)ld->fadeAt / (double)ld->fadeFrames);
}

void kernel(QuantapLoudness* __restrict ld, double* __restrict left, double* __restrict right, int n) QUANTAP_RT {
    const double w = ld->weight;
    const double g = ld->gain;
    const double* c = ld->coeffs;
    const float64x2_t vw = vdupq_n_f64(w);
    const float64x2_t vg = vdupq_n_f64(g);
    const float64x2_t vTiny = vdupq_n_f64(1e-30);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const auto flush2 = [vTiny, vZero](float64x2_t v) QUANTAP_RT {
        return vbslq_f64(vcagtq_f64(v, vTiny), v, vZero);
    };
    float64x2_t s0_0 = {ld->stateL[0], ld->stateR[0]};
    float64x2_t s0_1 = {ld->stateL[1], ld->stateR[1]};
    float64x2_t s1_0 = {ld->stateL[2], ld->stateR[2]};
    float64x2_t s1_1 = {ld->stateL[3], ld->stateR[3]};
    float64x2_t s2_0 = {ld->stateL[4], ld->stateR[4]};
    float64x2_t s2_1 = {ld->stateL[5], ld->stateR[5]};
    float64x2_t s3_0 = {ld->stateL[6], ld->stateR[6]};
    float64x2_t s3_1 = {ld->stateL[7], ld->stateR[7]};

    for (int i = 0; i < n; ++i) {
        const float64x2_t dry = {left[i], right[i]};
        float64x2_t x = vmulq_f64(dry, vg);
        float64x2_t y = vfmaq_n_f64(s0_0, x, c[0]);
        s0_0 = vsubq_f64(vfmaq_n_f64(s0_1, x, c[1]), vmulq_n_f64(y, c[3]));
        s0_1 = vsubq_f64(vmulq_n_f64(x, c[2]), vmulq_n_f64(y, c[4]));

        x = y;
        y = vfmaq_n_f64(s1_0, x, c[5]);
        s1_0 = vsubq_f64(vfmaq_n_f64(s1_1, x, c[6]), vmulq_n_f64(y, c[8]));
        s1_1 = vsubq_f64(vmulq_n_f64(x, c[7]), vmulq_n_f64(y, c[9]));

        x = y;
        y = vfmaq_n_f64(s2_0, x, c[10]);
        s2_0 = vsubq_f64(vfmaq_n_f64(s2_1, x, c[11]), vmulq_n_f64(y, c[13]));
        s2_1 = vsubq_f64(vmulq_n_f64(x, c[12]), vmulq_n_f64(y, c[14]));

        x = y;
        y = vfmaq_n_f64(s3_0, x, c[15]);
        s3_0 = vsubq_f64(vfmaq_n_f64(s3_1, x, c[16]), vmulq_n_f64(y, c[18]));
        s3_1 = vsubq_f64(vmulq_n_f64(x, c[17]), vmulq_n_f64(y, c[19]));

        const float64x2_t out = vfmaq_f64(dry, vsubq_f64(y, dry), vw);
        left[i] = vgetq_lane_f64(out, 0);
        right[i] = vgetq_lane_f64(out, 1);
    }

    // Flush once per block (DSP worker runs with ARM64 hardware FTZ/DAZ enabled).
    s0_0 = flush2(s0_0);
    s0_1 = flush2(s0_1);
    s1_0 = flush2(s1_0);
    s1_1 = flush2(s1_1);
    s2_0 = flush2(s2_0);
    s2_1 = flush2(s2_1);
    s3_0 = flush2(s3_0);
    s3_1 = flush2(s3_1);

    ld->stateL[0] = vgetq_lane_f64(s0_0, 0);
    ld->stateL[1] = vgetq_lane_f64(s0_1, 0);
    ld->stateL[2] = vgetq_lane_f64(s1_0, 0);
    ld->stateL[3] = vgetq_lane_f64(s1_1, 0);
    ld->stateL[4] = vgetq_lane_f64(s2_0, 0);
    ld->stateL[5] = vgetq_lane_f64(s2_1, 0);
    ld->stateL[6] = vgetq_lane_f64(s3_0, 0);
    ld->stateL[7] = vgetq_lane_f64(s3_1, 0);
    ld->stateR[0] = vgetq_lane_f64(s0_0, 1);
    ld->stateR[1] = vgetq_lane_f64(s0_1, 1);
    ld->stateR[2] = vgetq_lane_f64(s1_0, 1);
    ld->stateR[3] = vgetq_lane_f64(s1_1, 1);
    ld->stateR[4] = vgetq_lane_f64(s2_0, 1);
    ld->stateR[5] = vgetq_lane_f64(s2_1, 1);
    ld->stateR[6] = vgetq_lane_f64(s3_0, 1);
    ld->stateR[7] = vgetq_lane_f64(s3_1, 1);
}

} // namespace

void quantap_loudness_prepare(QuantapLoudness* ld, double sampleRate) QUANTAP_RT {
    if (ld == nullptr) return;
    const double fs = clampPCMRate(sampleRate);
    ld->sampleRate = fs;
    ld->fadeFrames = framesFor(kFadeSeconds, fs);
    ld->slewFrames = framesFor(kSlewSeconds, fs);
    quantap_loudness_reset(ld);
}

void quantap_loudness_reset(QuantapLoudness* ld) QUANTAP_RT {
    if (ld == nullptr) return;
    clearState(ld);
    ld->primed = 0;
}

void quantap_loudness_request(QuantapLoudness* ld, uint64_t code) QUANTAP_RT {
    if (ld == nullptr) return;
    ld->requested.store(quantap_loudness_code_clamp(code), std::memory_order_release);
}

namespace {

int32_t codeIsActive(uint64_t code) QUANTAP_RT {
    return (quantap_loudness_code_enabled(code) != 0 &&
            quantap_loudness_code_atten_db(code) > 0.0 &&
            quantap_loudness_code_strength_pct(code) > 0)
               ? 1
               : 0;
}

} // namespace

int32_t quantap_loudness_is_active(const QuantapLoudness* ld) QUANTAP_RT {
    if (ld == nullptr) return 0;
    if (ld->primed == 0) {
        return codeIsActive(ld->requested.load(std::memory_order_acquire));
    }
    return (ld->fadeAt > 0 || ld->fadeGoal > 0) ? 1 : 0;
}

int32_t quantap_loudness_wanted(const QuantapLoudness* ld) QUANTAP_RT {
    if (ld == nullptr) return 0;
    if (codeIsActive(ld->requested.load(std::memory_order_acquire)) != 0) return 1;
    return quantap_loudness_is_active(ld);
}

void quantap_loudness_process(QuantapLoudness* ld, double* left, double* right, int frames) QUANTAP_RT {
    quantap::dsp::runFadeSlewProcess<QuantapLoudness, uint64_t>(
        ld, left, right, frames, snap, retarget, stepParams, stepFade, kernel, stateFinite, clearState);
}

uint64_t quantap_loudness_code_make(int32_t enabled, double attenDb, int32_t strengthPct) {
    const uint64_t en = enabled != 0 ? 1ULL : 0ULL;
    const double clampedAtten = std::isfinite(attenDb) ? std::clamp(attenDb, 0.0, kMaxAttenDb) : 0.0;
    const uint64_t attenTenths = static_cast<uint64_t>(std::llround(clampedAtten * 10.0));
    const uint64_t strength = static_cast<uint64_t>(std::clamp(strengthPct, 0, 100));
    return en | ((attenTenths & 0x3FFULL) << 1) | ((strength & 0xFFULL) << 11);
}

int32_t quantap_loudness_code_enabled(uint64_t code) {
    return (code & 1ULL) != 0 ? 1 : 0;
}

double quantap_loudness_code_atten_db(uint64_t code) {
    const uint64_t raw = (code >> 1) & 0x3FFULL;
    return std::min(static_cast<double>(raw) * 0.1, kMaxAttenDb);
}

int32_t quantap_loudness_code_strength_pct(uint64_t code) {
    const int32_t raw = static_cast<int32_t>((code >> 11) & 0xFFULL);
    return std::clamp(raw, 0, 100);
}

uint64_t quantap_loudness_code_clamp(uint64_t code) {
    return quantap_loudness_code_make(
        quantap_loudness_code_enabled(code),
        quantap_loudness_code_atten_db(code),
        quantap_loudness_code_strength_pct(code));
}

void quantap_loudness_design(uint64_t code, double sampleRate, QuantapLoudnessDesign* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    const double fs = clampPCMRate(sampleRate);
    const uint64_t c = quantap_loudness_code_clamp(code);
    const int32_t enabled = quantap_loudness_code_enabled(c);
    const double attenDb = quantap_loudness_code_atten_db(c);
    const int32_t strengthPct = quantap_loudness_code_strength_pct(c);
    const double strength = static_cast<double>(strengthPct) * 0.01;

    out->sampleRate = fs;
    out->attenDb = attenDb;
    out->strength = strength;
    out->enabled = enabled;
    out->headroomGain = 1.0;
    for (int s = 0; s < QuantapLoudness::kSections; ++s) {
        setIdentity(out->coeffs + s * 5);
    }

    if (enabled == 0 || attenDb <= 0.0 || strength <= 0.0) {
        out->active = 0;
        return;
    }
    out->active = 1;

    designLoudnessCoeffs(attenDb, strength, fs, out->coeffs);

    const double fHi = 0.48 * fs;
    double maxDb = std::max(0.0, cascadeGainDbAt(out->coeffs, 0.0, fs));
    constexpr int kGrid = 96;
    const double logLo = std::log(10.0);
    const double logHi = std::log(std::max(fHi, 11.0));
    for (int i = 0; i < kGrid; ++i) {
        const double f = std::exp(logLo + (logHi - logLo) * (double)i / (double)(kGrid - 1));
        maxDb = std::max(maxDb, cascadeGainDbAt(out->coeffs, f, fs));
    }

    out->bassBoostDb = std::max(0.0, cascadeGainDbAt(out->coeffs, 50.0, fs));
    out->trebleBoostDb = std::max(0.0, cascadeGainDbAt(out->coeffs, 10000.0, fs));
    out->headroomDb = -maxDb;
    out->headroomGain = quantap::dbToLin(out->headroomDb);
}
