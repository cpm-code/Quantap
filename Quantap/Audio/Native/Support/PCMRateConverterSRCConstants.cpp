#pragma clang fp contract(off)
#include "PCMRateConverterInternal.hpp"
#include <arm_neon.h>
#include <limits>
#include <memory>
#include "AudioDeadlineShared.h"
#include <Accelerate/Accelerate.h>

extern "C" {

double quantap_src_stopband_db(void) { return kStopbandDB; }
double quantap_src_passband_fraction(void) { return kPassbandFraction; }
int quantap_src_phases_per_lobe(void) { return kPhasesPerLobe; }
int quantap_src_min_phases(void) { return kMinPhases; }
int quantap_src_max_phases(void) { return kMaxPhases; }
int quantap_src_max_half_width(void) { return kMaxHalfWidth; }
double quantap_src_min_rate(void) { return kPCMMinRate; }
int quantap_src_max_input_frames(void) { return kMaxInputFrames; }
int quantap_src_max_output_frames(void) { return kMaxOutputFrames; }
double quantap_src_beta(void) { return 0.1102 * (kStopbandDB - 8.7); }

int quantap_src_supports(double inRate, double outRate) {
    return liveRate(inRate) && liveRate(outRate);
}

int quantap_src_same_rate(double a, double b) {
    return std::fabs(a - b) < 0.5;
}

double quantap_src_lower_nyquist(double inRate, double outRate) {
    return std::min(inRate, outRate) / (2 * inRate);
}

double quantap_src_cutoff(double inRate, double outRate) {
    return quantap_src_lower_nyquist(inRate, outRate) * (1 + kPassbandFraction) / 2;
}

double quantap_src_transition(double inRate, double outRate) {
    return quantap_src_lower_nyquist(inRate, outRate) * (1 - kPassbandFraction);
}

int quantap_src_half_width(double inRate, double outRate) {
    constexpr double kPi = 0x1.921fb54442d18p+1;
    double dw = 2 * kPi * quantap_src_transition(inRate, outRate);
    if (!(dw > 0) || !std::isfinite(dw)) return kMaxHalfWidth;
    double n = std::ceil((kStopbandDB - 8) / (2.285 * dw));
    if (!std::isfinite(n)) return kMaxHalfWidth;
    double half = std::floor((n + 1) / 2);
    if (!std::isfinite(half)) return kMaxHalfWidth;
    int ih = (int)half;
    if (ih < 1) ih = 1;
    if (ih > kMaxHalfWidth) ih = kMaxHalfWidth;
    return ih;
}

int quantap_src_phases(double cutoff) {
    double p = std::ceil((double)kPhasesPerLobe * 2 * cutoff);
    if (!std::isfinite(p)) return kMinPhases;
    int ip = (int)p;
    if (ip < kMinPhases) return kMinPhases;
    if (ip > kMaxPhases) return kMaxPhases;
    return ip;
}

void quantap_src_lagrange_weights(double u, double* w0, double* w1, double* w2, double* w3) {
    double um1 = u - 1;
    double um2 = u - 2;
    double up1 = u + 1;
    if (w0) *w0 = -u * um1 * um2 / 6;
    if (w1) *w1 = up1 * um1 * um2 / 2;
    if (w2) *w2 = -up1 * u * um2 / 2;
    if (w3) *w3 = up1 * u * um1 / 6;
}

double quantap_src_bessel_i0(double x) { return besselI0(x); }

double quantap_src_kernel_continuous(double t, double cutoff, int halfWidth, double beta) {
    return kernelAt(t, cutoff, (double)halfWidth + 0.5, beta, 1 / besselI0(beta));
}

QuantapSRCTable* quantap_src_kernel_table_create(double inRate, double outRate) {
    auto tableOwned = std::make_unique<QuantapSRCTable>();
    QuantapSRCTable* table = tableOwned.get();
    int h = quantap_src_half_width(inRate, outRate);
    double fc = quantap_src_cutoff(inRate, outRate);
    int p = quantap_src_phases(fc);
    double beta = quantap_src_beta();
    int m = 2 * h + 2;
    table->inRate = inRate;
    table->outRate = outRate;
    table->halfWidth = h;
    table->taps = m;
    table->phases = p;
    table->cutoff = fc;
    table->beta = beta;
    table->table.assign((size_t)(p + 3) * (size_t)m, 0);
    double invI0 = 1 / besselI0(beta);
    double half = (double)h + 0.5;
    double hd = (double)h;
    double pd = (double)p;
    for (int phase = -1; phase <= p + 1; phase++) {
        int row = (phase + 1) * m;
        int mirror = p - phase;
        if (mirror < phase) {
            int src = (mirror + 1) * m;
            for (int j = 0; j < m; j++) {
                table->table[(size_t)row + (size_t)j] = table->table[(size_t)src + (size_t)(2 * h + 1 - j)];
            }
        } else {
            double phi = (double)phase / pd;
            for (int j = 0; j < m; j++) {
                table->table[(size_t)row + (size_t)j] = kernelAt(
                    phi + hd - (double)j, fc, half, beta, invI0);
            }
        }
    }
    return tableOwned.release();
}

void quantap_src_table_kernel_table_destroy(QuantapSRCTable* table) {
    auto owned = std::unique_ptr<QuantapSRCTable>(table);
}

int quantap_ir_resample_lead(double inRate, double outRate) {
    if (!(inRate > 0) || !(outRate > 0) || !std::isfinite(inRate) || !std::isfinite(outRate)) return 0;
    if (quantap_src_same_rate(inRate, outRate)) return 0;
    const std::shared_ptr<const QuantapSRCTable> table = cachedIRKernelTable(inRate, outRate);
    const double step = inRate / outRate;
    return (int)std::ceil((double)table->halfWidth / step);
}

int quantap_ir_resample(const double* in, int inCount, double inRate, double outRate, double* out, int outCount) {
    if (in == nullptr || out == nullptr || inCount <= 0 || outCount <= 0) return 0;
    if (!(inRate > 0) || !(outRate > 0) || !std::isfinite(inRate) || !std::isfinite(outRate)) return 0;
    if (quantap_src_same_rate(inRate, outRate)) {
        int n = std::min(inCount, outCount);
        std::memcpy(out, in, (size_t)n * sizeof(double));
        if (n < outCount) std::memset(out + n, 0, (size_t)(outCount - n) * sizeof(double));
        return outCount;
    }
    const std::shared_ptr<const QuantapSRCTable> table = cachedIRKernelTable(inRate, outRate);
    int m = table->taps;
    int h = table->halfWidth;
    int p = table->phases;
    double pd = (double)p;
    double step = inRate / outRate;
    if (!(step > 0.0) || !std::isfinite(step)) return 0;
    const auto clampToInt = [](double v) -> int {
        if (!std::isfinite(v) || v <= 0.0) return 0;
        const double kMax = static_cast<double>(std::numeric_limits<int>::max());
        return v >= kMax ? std::numeric_limits<int>::max() : static_cast<int>(v);
    };
    const int idealLead = clampToInt(std::ceil((double)h / step));
    const int coreOut = std::max(1, clampToInt(std::ceil((double)inCount / step)));
    const int lead = std::min(idealLead, std::max(0, outCount - coreOut));
    int startOut = 0;
    if (coreOut > outCount) {
        int peakIn = 0;
        double peakMag = -1.0;
        for (int i = 0; i < inCount; ++i) {
            const double a = std::fabs(in[i]);
            if (a > peakMag) {
                peakMag = a;
                peakIn = i;
            }
        }
        const int peakOut = clampToInt(std::round((double)peakIn / step));
        startOut = std::clamp(peakOut - outCount / 2, 0, coreOut - outCount);
    }
    // Zero history on both sides (2*h left pad preserves t < 0 pre-roll for causal IRs).
    const size_t paddedLen = (size_t)inCount + (size_t)m + (size_t)h + 2;
    std::vector<double> padded(paddedLen, 0.0);
    std::memcpy(padded.data() + 2 * h, in, (size_t)inCount * sizeof(double));
    const double* t = table->table.data();
    for (int j = 0; j < outCount; j++) {
        double position = ((double)j + (double)startOut - (double)lead) * step;
        int n0 = (int)std::floor(position);
        int idx = n0 + h;
        if (idx < 0) {
            out[j] = 0.0;
            continue;
        }
        if ((size_t)idx + (size_t)m > paddedLen) {
            std::memset(out + j, 0, (size_t)(outCount - j) * sizeof(double));
            break;
        }
        double q = (position - (double)n0) * pd;
        int pi = (int)std::floor(q);
        if (pi > p - 1) pi = p - 1;
        if (pi < 0) pi = 0;
        double w0, w1, w2, w3;
        quantap_src_lagrange_weights(q - (double)pi, &w0, &w1, &w2, &w3);
        const double* b0 = t + (size_t)pi * (size_t)m;
        const double* b1 = b0 + m;
        const double* b2 = b0 + 2 * m;
        const double* b3 = b0 + 3 * m;
        const double* x = padded.data() + idx;
        const float64x2_t vw0 = vdupq_n_f64(w0);
        const float64x2_t vw1 = vdupq_n_f64(w1);
        const float64x2_t vw2 = vdupq_n_f64(w2);
        const float64x2_t vw3 = vdupq_n_f64(w3);
        float64x2_t vy = vdupq_n_f64(0.0);
        int k = 0;
        for (; k + 2 <= m; k += 2) {
            const float64x2_t c01 = vaddq_f64(
                vmulq_f64(vw0, vld1q_f64(b0 + k)),
                vmulq_f64(vw1, vld1q_f64(b1 + k)));
            const float64x2_t c23 = vaddq_f64(
                vmulq_f64(vw2, vld1q_f64(b2 + k)),
                vmulq_f64(vw3, vld1q_f64(b3 + k)));
            vy = vaddq_f64(vy, vmulq_f64(vaddq_f64(c01, c23), vld1q_f64(x + k)));
        }
        double y = vgetq_lane_f64(vy, 0) + vgetq_lane_f64(vy, 1);
        for (; k < m; k++) {
            double c = w0 * b0[k] + w1 * b1[k] + w2 * b2[k] + w3 * b3[k];
            y += c * x[k];
        }
        // The kernel has unity passband gain for signals; an IR sampled at
        // a higher rate has proportionally more taps, so its gain scales by
        // inRate / outRate.
        out[j] = y * step;
    }
    return outCount;
}

int quantap_src_table_kernel_half_width(const QuantapSRCTable* table) { return table ? table->halfWidth : 0; }
int quantap_src_table_kernel_taps(const QuantapSRCTable* table) { return table ? table->taps : 0; }
int quantap_src_table_kernel_phases(const QuantapSRCTable* table) { return table ? table->phases : 0; }
int quantap_src_table_kernel_rows(const QuantapSRCTable* table) { return table ? table->phases + 3 : 0; }
int quantap_src_table_kernel_count(const QuantapSRCTable* table) { return table ? (int)table->table.size() : 0; }
int quantap_src_table_kernel_bytes(const QuantapSRCTable* table) { return quantap_src_table_kernel_count(table) * (int)sizeof(double); }
double quantap_src_table_kernel_step(const QuantapSRCTable* table) {
    return (table && table->outRate != 0) ? table->inRate / table->outRate : 0;
}
double quantap_src_table_kernel_cutoff(const QuantapSRCTable* table) { return table ? table->cutoff : 0; }
double quantap_src_table_kernel_beta(const QuantapSRCTable* table) { return table ? table->beta : 0; }
int quantap_src_table_kernel_matches(const QuantapSRCTable* table, double inRate, double outRate) {
    if (table == nullptr) return 0;
    return quantap_src_same_rate(table->inRate, inRate) && quantap_src_same_rate(table->outRate, outRate);
}
double quantap_src_table_kernel_entry(const QuantapSRCTable* table, int phase, int tap) {
    if (table == nullptr) return 0;
    int index = (phase + 1) * table->taps + tap;
    if (index < 0 || index >= (int)table->table.size()) return 0;
    return table->table[(size_t)index];
}

} // extern "C"
