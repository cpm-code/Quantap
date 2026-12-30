#include "DSPToneEQ.h"
#include "DSPToneEQSOSInternal.hpp"
#include "QuantapOverlapFeeder.hpp"
#include "DSPToneEQInternal.hpp"
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstring>
#include <mutex>

// Right-channel parametric EQ feeder (L runs on caller, R on worker; falls back to caller if missing/busy/aliased).
// Copies caller FTZ/DAZ; no allocations on process path.

namespace {

struct SOSJob {
    const double* coeffs = nullptr;
    double* state = nullptr;
    double* samples = nullptr;
    int nSections = 0;
    int frames = 0;
};

void runJob(const SOSJob& job) {
    sosChannel(job.coeffs, job.nSections, job.state, job.samples, job.frames);
}

quantapOverlap::Feeder<SOSJob> feeder;

} // namespace

void quantap_dsp_tone_eq_sos_prepare(void) {
    feeder.prepare(&runJob);
}

void quantap_dsp_tone_eq_process_sos_overlap(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    if (coeffs == nullptr || stateL == nullptr || stateR == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (nSections <= 0 || frames <= 0) return;
    // Skip waking Quantap.R for light PEQ where single-core NEON matches 2-core scalar without semaphore overhead.
    constexpr int kOverlapMinWork = 8192;
    if (frames * nSections < kOverlapMinWork) {
        quantap_dsp_tone_eq_process_sos(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    const int stateN = nSections * 4;
    SOSJob rightJob;
    rightJob.coeffs = coeffs;
    rightJob.state = stateR;
    rightJob.samples = right;
    rightJob.nSections = nSections;
    rightJob.frames = frames;
    const quantapOverlap::Range leftBufs[] = {{left, frames}, {stateL, stateN}};
    const quantapOverlap::Range rightBufs[] = {{right, frames}, {stateR, stateN}};
    if (feeder.serialOn() || !quantapOverlap::allApart(leftBufs, rightBufs) || !feeder.post(rightJob)) {
        quantap_dsp_tone_eq_process_sos(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    sosChannel(coeffs, nSections, stateL, left, frames);
    feeder.wait();
}

QUANTAP_OVERLAP_TEST_HOOKS(
    quantap_dsp_tone_eq_sos_set_test_serial,
    quantap_dsp_tone_eq_sos_worker_live_for_test,
    quantap_dsp_tone_eq_sos_overlap_posts_for_test,
    feeder)

SOS makeOrfanidisPeak(double f0, double q, double gainDb, double fs) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double g0 = 1.0;
    const double g = fromDb(gainDb);
    const double g1 = analogPeak(kPi, w0, q, g);
    const double gb = std::sqrt(std::fabs(g * g1));
    const double den = g * (gb * gb - 1.0);
    if (!(std::fabs(den) > 1e-18)) return {};
    const double ratio = (g * g - gb * gb) / den;
    if (!(ratio > 0.0)) return {};
    const double dw = (w0 / q) * std::sqrt(ratio);
    return orfanidis(w0, dw, g0, g1, g, gb);
}

SOS makeOrfanidisShelf(int kind, double f0, double q, double gainDb, double fs, int matchPlateau) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double v0 = fromDb(gainDb);
    double g0;
    double g1;
    double g;
    if (kind == kLowShelf) {
        g0 = v0;
        g1 = analogLowShelf(kPi, w0, q, v0);
        g = matchPlateau ? 1.0 : analogLowShelf(w0, w0, q, v0);
    } else {
        g0 = 1.0;
        g1 = analogHighShelf(kPi, w0, q, v0);
        g = matchPlateau ? v0 : analogHighShelf(w0, w0, q, v0);
    }
    const double gb = std::sqrt(std::fabs(g * g1));
    return orfanidis(w0, w0 / q, g0, g1, g, gb);
}

SOS shelfFromHighpass(int kind, double f0, double q, double gainLinear, double fs) {
    const SOS hp = makeMatchedHighpass(f0, q, fs);
    if (!hp.ok) return {};
    if (kind == kLowShelf) {
        const double k = 1.0 - gainLinear;
        return SOS::yes(
            gainLinear + k * hp.b0,
            gainLinear * hp.a1 + k * hp.b1,
            gainLinear * hp.a2 + k * hp.b2,
            hp.a1,
            hp.a2);
    }
    const double k = gainLinear - 1.0;
    return SOS::yes(1.0 + k * hp.b0, hp.a1 + k * hp.b1, hp.a2 + k * hp.b2, hp.a1, hp.a2);
}

double analogDispatch(double omega, void* ctx) {
    auto* c = static_cast<AnalogCtx*>(ctx);
    if (c->kind == kHighCut) return analogLowpass(omega, c->w0, c->q);
    if (c->kind == kLowShelf) return analogLowShelf(omega, c->w0, c->q, c->gain);
    return analogHighShelf(omega, c->w0, c->q, c->gain);
}

ToneInterp::ToneInterp(const double* nodeHz, const double* nodeDb, int count) {
    if (nodeHz == nullptr || nodeDb == nullptr || count <= 0) return;
    hz.assign(nodeHz, nodeHz + count);
    db.assign(nodeDb, nodeDb + count);
    logHz.resize(static_cast<size_t>(count));
    for (int i = 0; i < count; i++) logHz[static_cast<size_t>(i)] = ::log(std::max(hz[static_cast<size_t>(i)], 1.0));
    ascending = true;
    int i = 1;
    while (ascending && i < count) {
        ascending = hz[static_cast<size_t>(i - 1)] <= hz[static_cast<size_t>(i)];
        i += 1;
    }
}

int ToneInterp::segmentEnd(double query) const {
    const int count = static_cast<int>(hz.size());
    if (std::isnan(query)) return count;
    if (ascending) {
        int lo = 1;
        int hi = count - 1;
        while (lo < hi) {
            const int mid = (lo + hi) >> 1;
            if (query <= hz[static_cast<size_t>(mid)])
                hi = mid;
            else
                lo = mid + 1;
        }
        return lo;
    }
    for (int i = 1; i < count; ++i) {
        if (query <= hz[static_cast<size_t>(i)]) return i;
    }
    return count;
}

double ToneInterp::dbAt(double query) const {
    if (hz.empty()) return 0;
    if (query <= hz.front()) return db.front();
    if (query >= hz.back()) return db.back();
    const int i = segmentEnd(query);
    if (i >= static_cast<int>(hz.size())) return db.back();
    const double lo = logHz[static_cast<size_t>(i - 1)];
    const double hi = logHz[static_cast<size_t>(i)];
    const double queryLog = ::log(std::max(query, 1.0));
    const double span = std::max(hi - lo, 1e-9);
    const double t = (queryLog - lo) / span;
    const double a = db[static_cast<size_t>(i - 1)];
    const double b = db[static_cast<size_t>(i)];
    const double prod = t * (b - a);
    return a + prod;
}

int graphicTapsForRate(double sampleRate) {
    if (!std::isfinite(sampleRate) || sampleRate == 0.0) return kGraphicTaps;
    const bool linearPhase = sampleRate < 0.0;
    const double absRate = std::abs(sampleRate);
    const double octaves = std::ceil(absRate / kGraphicReferenceHz);
    int taps = linearPhase ? kGraphicLinearTaps : kGraphicTaps;
    const int cap = linearPhase ? kGraphicLinearMaxTaps : kGraphicMaxTaps;
    double step = 1.0;
    while (step < octaves && taps < cap) {
        step *= 2.0;
        taps *= 2;
    }
    return taps;
}

extern "C" double quantap_tone_from_db(double db) { return fromDb(db); }

extern "C" int quantap_tone_sos_make(
    int kind, int topology, int enabled,
    double frequency, double gainDb, double q, double sampleRate,
    QuantapToneSOSCoeff* out) {
    if (out == nullptr || !shapes(kind, enabled, gainDb)) return 0;
    const double fs = std::max(sampleRate, 1.0);
    const double nyquist = fs / 2.0;
    const double f0 = std::min(std::max(frequency, quantap_dsp_tone_band_min_hz()), nyquist * 0.90);
    const double qq = std::min(std::max(q, quantap_dsp_tone_q_min()), quantap_dsp_tone_q_max());
    const SOS cookbook = makeCookbook(kind, f0, qq, gainDb, fs);
    SOS chosen = cookbook;
    if (topology != 0 && kind != kNotch && kind != kBandPass && kind != kBandStop) {
        const double w0 = 2.0 * kPi * f0 / fs;
        switch (kind) {
        case kHighCut: {
            AnalogCtx ctx{kHighCut, w0, qq, 1.0};
            SOS cands[3] = {
                makeMassbergLowpass(f0, qq, fs, true),
                makeMassbergLowpass(f0, qq, fs, false),
                makeMatchedLowpass(f0, qq, fs)};
            SOS best = bestAnalog(analogDispatch, &ctx, fs, f0, cands, 3);
            if (best.ok) chosen = best;
            break;
        }
        case kLowCut: {
            SOS hp = stableOf(makeMatchedHighpass(f0, qq, fs));
            if (hp.ok) chosen = hp;
            break;
        }
        case kPeak: {
            const double g = fromDb(gainDb);
            SOS orf = stableOf(makeOrfanidisPeak(f0, qq, gainDb, fs));
            if (orf.ok) {
                chosen = orf;
            } else {
                const double analogNy = analogPeak(kPi, w0, qq, g);
                SOS vic = stableOf(makeMatchedPeak(f0, qq, gainDb, fs));
                if (vic.ok && cookbook.ok && nyquistErrorDb(vic, analogNy, fs) + 0.05 < nyquistErrorDb(cookbook, analogNy, fs)) {
                    chosen = vic;
                }
            }
            break;
        }
        case kLowShelf:
        case kHighShelf: {
            const double v0 = fromDb(gainDb);
            AnalogCtx ctx{kind, w0, qq, v0};
            SOS cands[3] = {
                makeOrfanidisShelf(kind, f0, qq, gainDb, fs, 0),
                makeOrfanidisShelf(kind, f0, qq, gainDb, fs, 1),
                shelfFromHighpass(kind, f0, qq, v0, fs)};
            SOS best = bestAnalog(analogDispatch, &ctx, fs, f0, cands, 3);
            if (best.ok) chosen = best;
            break;
        }
        default:
            break;
        }
    }
    if (!chosen.ok) return 0;
    out->b0 = chosen.b0;
    out->b1 = chosen.b1;
    out->b2 = chosen.b2;
    out->a1 = chosen.a1;
    out->a2 = chosen.a2;
    return 1;
}

extern "C" double quantap_tone_sos_coeff_magnitude(const QuantapToneSOSCoeff* sos, double frequency, double sampleRate) {
    if (sos == nullptr) return 0;
    SOS s = SOS::yes(sos->b0, sos->b1, sos->b2, sos->a1, sos->a2);
    return sosMagnitude(s, frequency, sampleRate);
}

extern "C" double quantap_tone_analog_lowpass(double omega, double omega0, double q) {
    return analogLowpass(omega, omega0, q);
}
extern "C" double quantap_tone_analog_highpass(double omega, double omega0, double q) {
    return analogHighpass(omega, omega0, q);
}
extern "C" double quantap_tone_analog_peak(double omega, double omega0, double q, double gainLinear) {
    return analogPeak(omega, omega0, q, gainLinear);
}
extern "C" double quantap_tone_analog_low_shelf(double omega, double omega0, double q, double gainLinear) {
    return analogLowShelf(omega, omega0, q, gainLinear);
}
extern "C" double quantap_tone_analog_high_shelf(double omega, double omega0, double q, double gainLinear) {
    return analogHighShelf(omega, omega0, q, gainLinear);
}

extern "C" int quantap_tone_segment_end(const double* hz, int nodes, double queryHz) {
    if (hz == nullptr || nodes <= 0) {
        if (std::isnan(queryHz)) return 0;
        return 1;
    }
    std::vector<double> dummy(static_cast<size_t>(nodes), 0.0);
    return ToneInterp(hz, dummy.data(), nodes).segmentEnd(queryHz);
}

extern "C" double quantap_tone_interp_db(const double* hz, const double* db, int nodes, double queryHz) {
    if (hz == nullptr || db == nullptr || nodes <= 0) return 0;
    return ToneInterp(hz, db, nodes).dbAt(queryHz);
}

extern "C" int quantap_tone_graphic_tap_count(void) { return kGraphicTaps; }
extern "C" int quantap_tone_graphic_max_tap_count(void) { return kGraphicLinearMaxTaps; }
extern "C" int quantap_tone_graphic_tap_count_for_rate(double sampleRate) { return graphicTapsForRate(sampleRate); }

namespace {

FFTSetupD cachedToneFFTSetup(vDSP_Length log2m) {
    static constexpr size_t kMaxLog2 = 22;
    static std::mutex sMu;
    static FFTSetupD sCache[kMaxLog2] = {};
    if (log2m >= kMaxLog2) return vDSP_create_fftsetupD(log2m, kFFTRadix2);
    std::lock_guard<std::mutex> lock(sMu);
    if (sCache[log2m] == nullptr) {
        sCache[log2m] = vDSP_create_fftsetupD(log2m, kFFTRadix2);
    }
    return sCache[log2m];
}

double besselI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    const double y = 0.25 * x * x;
    for (int k = 1; k < 40; ++k) {
        term *= y / static_cast<double>(k * k);
        sum += term;
        if (term <= sum * 1e-15) break;
    }
    return sum;
}

float64x2_t besselI0Neon(float64x2_t x) {
    const float64x2_t vOne = vdupq_n_f64(1.0);
    const float64x2_t vEps = vdupq_n_f64(1e-15);
    const float64x2_t y = vmulq_n_f64(vmulq_f64(x, x), 0.25);
    float64x2_t sum = vOne;
    float64x2_t term = vOne;
    for (int k = 1; k < 40; ++k) {
        const double invK2 = 1.0 / static_cast<double>(k * k);
        term = vmulq_f64(term, vmulq_n_f64(y, invK2));
        sum = vaddq_f64(sum, term);
        const uint64x2_t done = vcleq_f64(term, vmulq_f64(sum, vEps));
        if ((vgetq_lane_u64(done, 0) & vgetq_lane_u64(done, 1)) != 0) break;
    }
    return sum;
}

void buildLinearPhaseTypeIFIR(
    const double* magBins,
    int n,
    int m,
    double* ir) {
    const int half = m / 2;
    const int oddN = n - 1;
    const int center = (oddN - 1) / 2;
    // Zero-phase real IFFT (imaginary bins = 0) + circular shift by `center` is strictly real and faster than complex FFT.
    std::vector<double> re(static_cast<size_t>(half), 0.0);
    std::vector<double> im(static_cast<size_t>(half), 0.0);
    re[0] = magBins[0];
    im[0] = magBins[half];
    for (int k = 1; k < half; ++k) {
        re[static_cast<size_t>(k)] = magBins[k];
    }
    vDSP_Length log2m = 0;
    while ((vDSP_Length{1} << log2m) < static_cast<vDSP_Length>(m)) ++log2m;
    FFTSetupD setup = cachedToneFFTSetup(log2m);
    if (setup == nullptr) {
        std::fill(ir, ir + n, 0.0);
        return;
    }
    DSPDoubleSplitComplex split{re.data(), im.data()};
    vDSP_fft_zripD(setup, &split, 1, log2m, FFT_INVERSE);
    if (log2m >= 22) vDSP_destroy_fftsetupD(setup);
    // vDSP_fft_zripD inverse computes the unscaled IDFT (scale = 1.0 / m).
    const double scale = 1.0 / static_cast<double>(m);
    const double halfSpan = 0.5 * static_cast<double>(std::max(oddN - 1, 1));
    const double invHalfSpan = 1.0 / halfSpan;
    // Kaiser beta=8.0 gives a ~35-40% narrower main lobe than 4-term Blackman-Harris while keeping ~80 dB stopband rejection.
    constexpr double kKaiserBeta = 8.0;
    const double invI0Beta = 1.0 / besselI0(kKaiserBeta);
    const double scaleInvI0 = scale * invI0Beta;
    const int symPairs = oddN / 2;
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const float64x2_t vOne = vdupq_n_f64(1.0);
    const float64x2_t vHalfSpan = vdupq_n_f64(halfSpan);
    const float64x2_t vStep2 = vdupq_n_f64(2.0);
    float64x2_t vIdx = {0.0, 1.0};
    auto sampleIFFT = [&](int idx) -> double {
        const int srcIdx = (idx - center + m) & (m - 1);
        return (srcIdx & 1) == 0 ? re[static_cast<size_t>(srcIdx >> 1)] : im[static_cast<size_t>(srcIdx >> 1)];
    };
    int i = 0;
    for (; i + 2 <= symPairs; i += 2) {
        const float64x2_t u = vmulq_n_f64(vsubq_f64(vIdx, vHalfSpan), invHalfSpan);
        const float64x2_t rad = vmaxq_f64(vZero, vsubq_f64(vOne, vmulq_f64(u, u)));
        const float64x2_t w = vmulq_n_f64(besselI0Neon(vmulq_n_f64(vsqrtq_f64(rad), kKaiserBeta)), scaleInvI0);
        const int j0 = oddN - 1 - i;
        const int j1 = oddN - 2 - i;
        const double sym0 = 0.5 * (sampleIFFT(i) + sampleIFFT(j0)) * vgetq_lane_f64(w, 0);
        const double sym1 = 0.5 * (sampleIFFT(i + 1) + sampleIFFT(j1)) * vgetq_lane_f64(w, 1);
        ir[i] = sym0;
        ir[j0] = sym0;
        ir[i + 1] = sym1;
        ir[j1] = sym1;
        vIdx = vaddq_f64(vIdx, vStep2);
    }
    for (; i < symPairs; ++i) {
        const double u = (static_cast<double>(i) - halfSpan) * invHalfSpan;
        const double rad = std::max(0.0, 1.0 - u * u);
        const double w = besselI0(kKaiserBeta * std::sqrt(rad)) * scaleInvI0;
        const int j = oddN - 1 - i;
        const double sym = 0.5 * (sampleIFFT(i) + sampleIFFT(j)) * w;
        ir[i] = sym;
        ir[j] = sym;
    }
    if ((oddN & 1) != 0) {
        ir[center] = sampleIFFT(center) * scale;
    }
    ir[oddN] = 0.0;
}

} // namespace

extern "C" int quantap_tone_graphic_make(
    const double* hz, const double* db, int nodes, double sampleRate, double* ir) {
    if (ir == nullptr) return 0;
    const int n = graphicTapsForRate(sampleRate);
    const int m = n * 4;
    const int half = m / 2;

    // Negative `nodes` with null `db` selects Type I odd-length linear-phase PEQ FIR
    // directly from `-nodes` packed SOS sections ([b0, b1, b2, a1, a2, ...]).
    if (nodes < 0 && hz != nullptr && db == nullptr) {
        const int nLin = graphicTapsForRate(-std::abs(sampleRate));
        const int mLin = nLin * 4;
        const int halfLin = mLin / 2;
        const int nSections = -nodes;
        std::vector<double> w(static_cast<size_t>(halfLin + 1), 0.0);
        std::vector<double> cosW(static_cast<size_t>(halfLin + 1), 0.0);
        std::vector<double> sinW(static_cast<size_t>(halfLin + 1), 0.0);
        for (int k = 0; k <= halfLin; ++k) {
            w[static_cast<size_t>(k)] = 2.0 * kPi * static_cast<double>(k) / static_cast<double>(mLin);
        }
        int wCount = halfLin + 1;
        vvsincos(sinW.data(), cosW.data(), w.data(), &wCount);
        std::vector<double> magBins(static_cast<size_t>(halfLin + 1), 1.0);
        for (int k = 0; k <= halfLin; ++k) {
            const double cw = cosW[static_cast<size_t>(k)];
            const double sw = sinW[static_cast<size_t>(k)];
            const double c2 = 2.0 * cw * cw - 1.0;
            const double s2 = 2.0 * sw * cw;
            double magSq = 1.0;
            for (int s = 0; s < nSections; ++s) {
                const double* c = hz + s * 5;
                const double nr = c[0] + c[1] * cw + c[2] * c2;
                const double ni = -c[1] * sw - c[2] * s2;
                const double dr = 1.0 + c[3] * cw + c[4] * c2;
                const double di = -c[3] * sw - c[4] * s2;
                const double den = dr * dr + di * di;
                magSq *= den > 0.0 ? (nr * nr + ni * ni) / den : 1.0;
            }
            magBins[static_cast<size_t>(k)] = std::sqrt(std::max(magSq, 1e-24));
        }
        buildLinearPhaseTypeIFIR(magBins.data(), nLin, mLin, ir);
        for (int i = 0; i < nLin; ++i) {
            if (!std::isfinite(ir[i])) {
                std::fill(ir, ir + nLin, 0.0);
                return 0;
            }
        }
        return 1;
    }

    // Negative `sampleRate` with positive `nodes` selects Type I odd-length linear-phase Graphic EQ.
    if (sampleRate < 0.0 && nodes > 0 && hz != nullptr && db != nullptr) {
        const double fsLin = std::max(-sampleRate, 1.0);
        const int nLin = graphicTapsForRate(sampleRate);
        const int mLin = nLin * 4;
        const int halfLin = mLin / 2;
        const ToneInterp curve(hz, db, nodes);
        std::vector<double> magBins(static_cast<size_t>(halfLin + 1), 1.0);
        for (int k = 0; k <= halfLin; ++k) {
            const double f = static_cast<double>(k) * fsLin / static_cast<double>(mLin);
            magBins[static_cast<size_t>(k)] = std::max(fromDb(curve.dbAt(f)), 1e-12);
        }
        buildLinearPhaseTypeIFIR(magBins.data(), nLin, mLin, ir);
        for (int i = 0; i < nLin; ++i) {
            if (!std::isfinite(ir[i])) {
                std::fill(ir, ir + nLin, 0.0);
                return 0;
            }
        }
        return 1;
    }

    const double fs = std::max(sampleRate, 1.0);
    std::vector<double> re(static_cast<size_t>(m), 0.0);
    std::vector<double> im(static_cast<size_t>(m), 0.0);
    std::vector<double> mags(static_cast<size_t>(half + 1), 1.0);
    const ToneInterp curve(hz, db, nodes);
    for (int k = 0; k <= half; ++k) {
        const double f = static_cast<double>(k) * fs / static_cast<double>(m);
        mags[static_cast<size_t>(k)] = std::max(fromDb(curve.dbAt(f)), 1e-12);
    }
    int magCount = half + 1;
    vvlog(re.data(), mags.data(), &magCount);
    for (int k = 1; k < half; ++k) {
        re[static_cast<size_t>(m - k)] = re[static_cast<size_t>(k)];
    }
    vDSP_Length log2m = 0;
    while ((vDSP_Length{1} << log2m) < static_cast<vDSP_Length>(m)) ++log2m;
    FFTSetupD setup = cachedToneFFTSetup(log2m);
    if (setup == nullptr) {
        std::fill(ir, ir + n, 0.0);
        return 0;
    }
    DSPDoubleSplitComplex split{re.data(), im.data()};
    vDSP_fft_zipD(setup, &split, 1, log2m, FFT_INVERSE);
    const double scale = 1.0 / static_cast<double>(m);
    vDSP_vsmulD(re.data(), 1, &scale, re.data(), 1, static_cast<vDSP_Length>(m));
    vDSP_vclrD(im.data(), 1, static_cast<vDSP_Length>(m));
    for (int k = 1; k < half; ++k) {
        re[static_cast<size_t>(k)] *= 2.0;
    }
    vDSP_vclrD(re.data() + half + 1, 1, static_cast<vDSP_Length>(m - half - 1));
    vDSP_fft_zipD(setup, &split, 1, log2m, FFT_FORWARD);
    std::vector<double> rExp(static_cast<size_t>(m), 0.0);
    std::vector<double> sAng(static_cast<size_t>(m), 0.0);
    std::vector<double> cAng(static_cast<size_t>(m), 0.0);
    int mCount = m;
    vvexp(rExp.data(), re.data(), &mCount);
    vvsincos(sAng.data(), cAng.data(), im.data(), &mCount);
    vDSP_vmulD(rExp.data(), 1, cAng.data(), 1, re.data(), 1, static_cast<vDSP_Length>(m));
    vDSP_vmulD(rExp.data(), 1, sAng.data(), 1, im.data(), 1, static_cast<vDSP_Length>(m));
    vDSP_fft_zipD(setup, &split, 1, log2m, FFT_INVERSE);
    if (log2m >= 22) vDSP_destroy_fftsetupD(setup);
    vDSP_vsmulD(re.data(), 1, &scale, ir, 1, static_cast<vDSP_Length>(n));
    for (int i = 0; i < n; ++i) {
        if (!std::isfinite(ir[i])) {
            std::fill(ir, ir + n, 0.0);
            return 0;
        }
    }
    return 1;
}

namespace {

constexpr int kSOSTileFrames = 128;

inline bool sosApart(const double* a, int lenA, const double* b, int lenB) {
    return (a + lenA <= b) || (b + lenB <= a);
}

inline void sosStereoTiledNeon(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    for (int offset = 0; offset < frames; offset += kSOSTileFrames) {
        const int n = std::min(kSOSTileFrames, frames - offset);
        double* pxL = left + offset;
        double* pxR = right + offset;
        for (int s = 0; s < nSections; ++s) {
            const double* c = coeffs + s * 5;
            const double b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
            double* stL = stateL + s * 4;
            double* stR = stateR + s * 4;
            float64x2_t x2 = {stL[0], stR[0]};
            float64x2_t x1 = {stL[1], stR[1]};
            float64x2_t y2 = {stL[2], stR[2]};
            float64x2_t y1 = {stL[3], stR[3]};
            for (int i = 0; i < n; ++i) {
                const float64x2_t x0 = {pxL[i], pxR[i]};
                float64x2_t y0 = vmulq_n_f64(x0, b0);
                y0 = vfmaq_n_f64(y0, x1, b1);
                y0 = vfmaq_n_f64(y0, x2, b2);
                y0 = vfmsq_n_f64(y0, y1, a1);
                y0 = vfmsq_n_f64(y0, y2, a2);
                x2 = x1;
                x1 = x0;
                y2 = y1;
                y1 = y0;
                pxL[i] = vgetq_lane_f64(y0, 0);
                pxR[i] = vgetq_lane_f64(y0, 1);
            }
            stL[0] = vgetq_lane_f64(x2, 0);
            stL[1] = vgetq_lane_f64(x1, 0);
            stL[2] = vgetq_lane_f64(y2, 0);
            stL[3] = vgetq_lane_f64(y1, 0);
            if (!std::isfinite(stL[2]) || !std::isfinite(stL[3])) {
                stL[0] = stL[1] = stL[2] = stL[3] = 0.0;
            }
            stR[0] = vgetq_lane_f64(x2, 1);
            stR[1] = vgetq_lane_f64(x1, 1);
            stR[2] = vgetq_lane_f64(y2, 1);
            stR[3] = vgetq_lane_f64(y1, 1);
            if (!std::isfinite(stR[2]) || !std::isfinite(stR[3])) {
                stR[0] = stR[1] = stR[2] = stR[3] = 0.0;
            }
        }
    }
}

} // namespace

void sosChannel(
    const double* coeffs,
    int nSections,
    double* state,
    double* x,
    int frames) {
    if (coeffs == nullptr || state == nullptr || x == nullptr || nSections <= 0 || frames <= 0) return;
    for (int offset = 0; offset < frames; offset += kSOSTileFrames) {
        const int n = std::min(kSOSTileFrames, frames - offset);
        double* px = x + offset;
        for (int s = 0; s < nSections; ++s) {
            const double* c = coeffs + s * 5;
            const double b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
            double* st = state + s * 4;
            double x2 = st[0], x1 = st[1], y2 = st[2], y1 = st[3];
            for (int i = 0; i < n; ++i) {
                const double x0 = px[i];
                double y0 = b0 * x0;
                y0 = std::fma(x1, b1, y0);
                y0 = std::fma(x2, b2, y0);
                y0 = std::fma(-y1, a1, y0);
                y0 = std::fma(-y2, a2, y0);
                x2 = x1;
                x1 = x0;
                y2 = y1;
                y1 = y0;
                px[i] = y0;
            }
            st[0] = x2;
            st[1] = x1;
            st[2] = y2;
            st[3] = y1;
            if (!std::isfinite(st[2]) || !std::isfinite(st[3])) {
                st[0] = st[1] = st[2] = st[3] = 0.0;
            }
        }
    }
}

void quantap_dsp_tone_eq_process_sos(
    const double* coeffs,
    int nSections,
    double* stateL,
    double* stateR,
    double* left,
    double* right,
    int frames) {
    if (coeffs == nullptr || stateL == nullptr || stateR == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (nSections <= 0 || frames <= 0) {
        return;
    }
    if (sosApart(left, frames, right, frames) && sosApart(stateL, nSections * 4, stateR, nSections * 4)) {
        sosStereoTiledNeon(coeffs, nSections, stateL, stateR, left, right, frames);
        return;
    }
    // Serial fallback when buffers overlap.
    sosChannel(coeffs, nSections, stateL, left, frames);
    sosChannel(coeffs, nSections, stateR, right, frames);
}

void quantap_dsp_tone_eq_process_graphic_scalar(
    const double* ir,
    int taps,
    double* histL,
    double* histR,
    int* write,
    double* left,
    double* right,
    int frames) {
    if (ir == nullptr || histL == nullptr || histR == nullptr || write == nullptr || left == nullptr || right == nullptr) {
        return;
    }
    if (taps <= 0 || frames <= 0) {
        return;
    }
    int w = *write;
    if (w < 0 || w >= taps) {
        w = 0;
    }
    for (int i = 0; i < frames; ++i) {
        histL[w] = left[i];
        histR[w] = right[i];
        double accL = 0.0;
        double accR = 0.0;
        int j = w;
        for (int t = 0; t < taps; ++t) {
            accL += ir[t] * histL[j];
            accR += ir[t] * histR[j];
            if (j == 0) {
                j = taps - 1;
            } else {
                --j;
            }
        }
        left[i] = accL;
        right[i] = accR;
        ++w;
        if (w == taps) {
            w = 0;
        }
    }
    *write = w;
}

void quantap_dsp_tone_eq_process_graphic(
    const double* ir,
    int taps,
    double* hist,
    double* work,
    double* x,
    int frames) {
    if (ir == nullptr || x == nullptr || frames <= 0 || taps <= 0) {
        return;
    }
    if (taps == 1) {
        const double g = ir[0];
        vDSP_vsmulD(x, 1, &g, x, 1, static_cast<vDSP_Length>(frames));
        return;
    }
    if (hist == nullptr || work == nullptr) {
        return;
    }
    const int histN = taps - 1;
    std::memcpy(work, hist, static_cast<size_t>(histN) * sizeof(double));
    std::memcpy(work + histN, x, static_cast<size_t>(frames) * sizeof(double));
    // Split impulses > 44.1/48 length into pieces and sum (`work` holds `frames` doubles after input window).
    const int direct = quantap_tone_graphic_tap_count();
    if (direct > 0 && taps > direct) {
        double* acc = work + histN + frames;
        int offset = 0;
        bool first = true;
        while (offset < taps) {
            const int seg = std::min(direct, taps - offset);
            const double* signal = work + (histN - (offset + seg - 1));
            double* dest = first ? x : acc;
            vDSP_convD(
                signal,
                1,
                ir + offset + seg - 1,
                -1,
                dest,
                1,
                static_cast<vDSP_Length>(frames),
                static_cast<vDSP_Length>(seg));
            if (!first) {
                vDSP_vaddD(x, 1, acc, 1, x, 1, static_cast<vDSP_Length>(frames));
            }
            first = false;
            offset += seg;
        }
    } else {
        // Stride −1 on the last tap: C[n] = sum_p A[n+p] * h[P-1-p] = convolution.
        vDSP_convD(
            work,
            1,
            ir + taps - 1,
            -1,
            x,
            1,
            static_cast<vDSP_Length>(frames),
            static_cast<vDSP_Length>(taps));
    }
    std::memcpy(hist, work + frames, static_cast<size_t>(histN) * sizeof(double));
}
