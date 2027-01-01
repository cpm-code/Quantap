#include "UpsamplerDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"
#include "QuantapHannWindow.hpp"
#include "PCMRateConverter.h"
#include <Accelerate/Accelerate.h>
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <vector>

using namespace quantap_dsp_design;

extern "C" void quantap_dsp_apply_halfband(double* taps, long count) {
    if (!taps || count <= 0) {
        return;
    }
    const long center = (count - 1) / 2;
    for (long i = 0; i < count; ++i) {
        if (i != center && (((i - center) & 1) == 0)) {
            taps[static_cast<size_t>(i)] = 0.0;
        }
    }
}

extern "C" void quantap_dsp_fill_remez_or_wls(double* taps, long length, long multiplier, double cutoff) {
    if (!taps || length <= 0) {
        return;
    }
    if (length <= 1023 && (length & 1) == 1 && remezTypeI(taps, length, cutoff, multiplier)) {
        return;
    }
    weightedLeastSquares(taps, length, multiplier, cutoff);
}

extern "C" long quantap_dsp_peak_index(const double* taps, long count) {
    if (!taps || count <= 0) {
        return 0;
    }
    long best = 0, i = 0;
    double mag = 0.0;
    for (; i + 2 <= count; i += 2) {
        const float64x2_t va = vabsq_f64(vld1q_f64(taps + i));
        if (vmaxnmvq_f64(va) > mag) {
            const double a0 = vgetq_lane_f64(va, 0), a1 = vgetq_lane_f64(va, 1);
            if (a0 > mag) {
                mag = a0;
                best = i;
            }
            if (a1 > mag) {
                mag = a1;
                best = i + 1;
            }
        }
    }
    for (; i < count; ++i) {
        const double a = std::fabs(taps[i]);
        if (a > mag) {
            mag = a;
            best = i;
        }
    }
    return best;
}

extern "C" int quantap_dsp_delay_visual_peak_index(
    int tapCount,
    int multiplier,
    int phase,
    int convolve,
    int prototypePeakMin,
    int prototypePeakScaled) {
    return delayVisualPeakIndex(tapCount, multiplier, phase, convolve, prototypePeakMin, prototypePeakScaled);
}

extern "C" int quantap_dsp_delay_presentation_multiplier(int liveMultiplier, int fallbackMultiplier) {
    if (liveMultiplier > 0) return liveMultiplier;
    if (fallbackMultiplier > 0) return fallbackMultiplier;
    return 1;
}

extern "C" void quantap_dsp_zero_stuff(
    const float* interleaved, long frames, long channels, long multiplier, double* left, double* right) {
    if (!interleaved || !left || !right || frames <= 0 || multiplier <= 0) {
        return;
    }
    const long outFrames = frames * multiplier;
    vDSP_vclrD(left, 1, static_cast<vDSP_Length>(outFrames));
    vDSP_vclrD(right, 1, static_cast<vDSP_Length>(outFrames));
    long i = 0;
    if (channels > 1) {
        if (channels == 2) {
            for (; i + 2 <= frames; i += 2) {
                const float32x2x2_t lr = vld2_f32(interleaved + i * 2);
                const float64x2_t l64 = vcvt_f64_f32(lr.val[0]), r64 = vcvt_f64_f32(lr.val[1]);
                left[i * multiplier] = vgetq_lane_f64(l64, 0);
                left[(i + 1) * multiplier] = vgetq_lane_f64(l64, 1);
                right[i * multiplier] = vgetq_lane_f64(r64, 0);
                right[(i + 1) * multiplier] = vgetq_lane_f64(r64, 1);
            }
        }
        for (; i < frames; ++i) {
            left[i * multiplier] = static_cast<double>(interleaved[i * channels]);
            right[i * multiplier] = static_cast<double>(interleaved[i * channels + 1]);
        }
    } else {
        for (; i + 2 <= frames; i += 2) {
            const float64x2_t s64 = vcvt_f64_f32(vld1_f32(interleaved + i));
            const double s0 = vgetq_lane_f64(s64, 0), s1 = vgetq_lane_f64(s64, 1);
            left[i * multiplier] = s0;
            right[i * multiplier] = s0;
            left[(i + 1) * multiplier] = s1;
            right[(i + 1) * multiplier] = s1;
        }
        for (; i < frames; ++i) {
            const double s = static_cast<double>(interleaved[i]);
            left[i * multiplier] = s;
            right[i * multiplier] = s;
        }
    }
}

extern "C" void quantap_dsp_make_passband_linear_phase(double* taps, long count, long multiplier) {
    if (!taps) {
        return;
    }
    const int L = std::max(static_cast<int>(multiplier), 1);
    const double fc = 0.5 / static_cast<double>(L);
    const double delayFrac = std::min(0.42, std::max(0.10, 0.5 / static_cast<double>(L) + 0.08));
    const double tau = delayFrac * static_cast<double>(count - 1);
    minPhaseDesignToTaps(taps, count, [=](int nyquist, int n, double* re, double* im, long) {
        int kp = std::max(2, static_cast<int>(floor(0.82 * fc * static_cast<double>(n))));
        int ks = static_cast<int>(ceil(1.18 * fc * static_cast<double>(n)));
        ks = std::min(nyquist - 1, std::max(kp + 1, ks));
        for (int k = 0; k <= nyquist; ++k) {
            const double mag = hypot(re[static_cast<size_t>(k)], im[static_cast<size_t>(k)]);
            const double phMin = atan2(im[static_cast<size_t>(k)], re[static_cast<size_t>(k)]);
            const double f = static_cast<double>(k) / static_cast<double>(n);
            const double phLin = -2.0 * kDSPPi * f * tau;
            double ph = phMin;
            if (k <= kp) {
                ph = phLin;
            } else if (k < ks) {
                double t = static_cast<double>(k - kp) / static_cast<double>(ks - kp);
                t = 0.5 - 0.5 * cos(kDSPPi * t);
                ph = phLin + t * wrapToPi(phMin - phLin);
            }
            re[static_cast<size_t>(k)] = mag * cos(ph);
            im[static_cast<size_t>(k)] = mag * sin(ph);
        }
    });
}

static double kaiserBetaForTapCount(long count) {
    if (count >= 524288) {
        return 18.0;
    }
    if (count >= 262144) {
        return 17.0;
    }
    if (count >= 65536) {
        return 16.0;
    }
    if (count >= 16384) {
        return 12.0;
    }
    return 10.0;
}

extern "C" void quantap_dsp_make_kaiser_sinc(double* taps, long count, long multiplier, double cutoff) {
    if (!taps || count < 3 || multiplier < 1 || !(cutoff > 0) || !std::isfinite(cutoff)) {
        return;
    }
    const double beta = kaiserBetaForTapCount(count);
    const double invI0 = 1.0 / quantap_src_bessel_i0(beta);
    const double gain = static_cast<double>(multiplier);
    const long half = count / 2;
    fillSymmetricSincHalf(taps, count, cutoff, gain, [&](long i, long, double, double m) {
        const double n = m > 0 ? (2.0 * static_cast<double>(i) / m) - 1.0 : 0.0;
        const double inside = std::max(0.0, 1.0 - n * n);
        const double x = beta * std::sqrt(inside);
        return std::isfinite(x) ? quantap_src_bessel_i0(x) * invI0 : std::fabs(x) * invI0;
    });
    if ((count & 1) != 0) {
        taps[static_cast<size_t>(half)] = cutoff * gain;
    }
}

extern "C" void quantap_dsp_make_hann_sinc(double* taps, long count, long multiplier, double cutoff) {
    if (!taps || count < 3 || multiplier < 1) {
        return;
    }
    const double denom = static_cast<double>(count) - 1.0;
    const double gain = static_cast<double>(multiplier);
    const long half = count / 2;
    fillSymmetricSincHalf(taps, count, cutoff, gain, [&](long i, long, double, double) {
        return quantap::dsp::hannWeight(static_cast<double>(i), denom, kDSPPi);
    });
    if ((count & 1) != 0) {
        const double w = quantap::dsp::hannWeight(static_cast<double>(half), denom, kDSPPi);
        taps[static_cast<size_t>(half)] = cutoff * w * gain;
    }
}

static const double kGaussianSigmaPerMultiplier = 0.28;

extern "C" double quantap_dsp_gaussian_sigma_per_multiplier(void) {
    return kGaussianSigmaPerMultiplier;
}

extern "C" double quantap_dsp_kernel_sum(const double* taps, long count) {
    if (!taps || count <= 0) {
        return 0.0;
    }
    double sum = 0.0;
    for (long i = 0; i < count; ++i) {
        sum += taps[i];
    }
    return sum;
}

extern "C" void quantap_dspdc_match_to_sum(double* taps, long count, double toSum) {
    if (!taps || count <= 0) {
        return;
    }
    const double sumK = quantap_dsp_kernel_sum(taps, count);
    if (!(std::fabs(sumK) > 1e-18)) {
        return;
    }
    const double scale = toSum / sumK;
    if (std::fabs(scale - 1.0) < 1e-18) {
        return;
    }
    for (long i = 0; i < count; ++i) {
        taps[i] *= scale;
    }
}

extern "C" double quantap_dsp_hann_interpolator_dc(long count, long multiplier) {
    const long L = multiplier > 1 ? multiplier : 1;
    const double cutoff = 1.0 / static_cast<double>(L);
    const double center = (static_cast<double>(count) - 1.0) / 2.0;
    const double denom = static_cast<double>(count) - 1.0;
    const double gain = static_cast<double>(L);
    double sum = 0.0;
    for (long i = 0; i < count; ++i) {
        double val;
        if (static_cast<double>(i) == center) {
            val = cutoff;
        } else {
            const double x = kDSPPi * (static_cast<double>(i) - center);
            val = std::sin(cutoff * x) / x;
        }
        const double w = quantap::dsp::hannWeight(static_cast<double>(i), denom, kDSPPi);
        sum += val * w * gain;
    }
    return sum;
}

static double hannBuiltDC(long count, long multiplier) {
    std::vector<double> hann(static_cast<size_t>(count > 0 ? count : 0), 0.0);
    if (hann.empty()) {
        return 0.0;
    }
    quantap_dsp_make_hann_sinc(hann.data(), count, multiplier, 1.0 / static_cast<double>(multiplier));
    return quantap_dsp_kernel_sum(hann.data(), count);
}

static void fillCausalSincBump(
    double* taps, long count, long multiplier, long peak, double lobeWidth, bool cosineWindow) {
    const double cutoff = 1.0 / static_cast<double>(multiplier);
    const double gain = static_cast<double>(multiplier);
    for (long i = 0; i < count; ++i) {
        const double n = static_cast<double>(i - peak);
        if (std::fabs(n) >= lobeWidth) {
            taps[static_cast<size_t>(i)] = 0.0;
            continue;
        }
        double sinc = n == 0.0 ? cutoff : std::sin(cutoff * kDSPPi * n) / (kDSPPi * n);
        if (cosineWindow) {
            sinc *= 0.5 * (1.0 + std::cos(kDSPPi * n / lobeWidth));
        }
        taps[static_cast<size_t>(i)] = sinc * gain;
    }
}

extern "C" void quantap_dsp_make_main_lobe_sinc(double* taps, long count, long multiplier) {
    if (!taps || count < 3 || multiplier < 1) {
        return;
    }
    fillCausalSincBump(taps, count, multiplier, multiplier - 1, static_cast<double>(multiplier), true);
    quantap_dspdc_match_to_sum(taps, count, hannBuiltDC(count, multiplier));
}

extern "C" void quantap_dsp_make_gaussian_kernel(double* taps, long count, long multiplier) {
    if (!taps || count < 3 || multiplier < 1) {
        return;
    }
    const double sigma = kGaussianSigmaPerMultiplier * static_cast<double>(multiplier);
    const double invTwoSigma2 = 1.0 / (2.0 * sigma * sigma);
    for (long i = 0; i < count; ++i) {
        const double x = static_cast<double>(i);
        taps[static_cast<size_t>(i)] = std::exp(-x * x * invTwoSigma2);
    }
    quantap_dspdc_match_to_sum(taps, count, hannBuiltDC(count, multiplier));
}

extern "C" void quantap_dsp_make_minimum_phase(double* taps, long count) {
    if (!taps) {
        return;
    }
    minPhaseDesignToTaps(taps, count, nullptr);
}

extern "C" void quantap_dsp_make_liftered_phase(double* taps, long count, double alpha) {
    if (!taps) {
        return;
    }
    const double a = std::max(0.0, std::min(1.0, alpha));
    DesignSpectrum spec;
    if (!openDesignSpectrum(count, spec)) {
        return;
    }
    for (long i = 0; i < count; ++i) {
        spec.re[static_cast<size_t>(i)] = taps[i];
    }
    DSPDoubleSplitComplex split{spec.re.data(), spec.im.data()};
    vDSP_fft_zipD(spec.setup, &split, 1, static_cast<vDSP_Length>(spec.log2n), FFT_FORWARD);
    cepstrumLogMagnitudes(spec.re.data(), spec.im.data(), spec.n);

    const double invN = 1.0 / static_cast<double>(spec.n);
    vDSP_fft_zipD(spec.setup, &split, 1, static_cast<vDSP_Length>(spec.log2n), FFT_INVERSE);
    vDSP_vsmulD(spec.re.data(), 1, &invN, spec.re.data(), 1, static_cast<vDSP_Length>(spec.n));
    vDSP_vsmulD(spec.im.data(), 1, &invN, spec.im.data(), 1, static_cast<vDSP_Length>(spec.n));

    const int nyquist = spec.n / 2;
    std::vector<double> even(static_cast<size_t>(spec.n), 0.0);
    for (int i = 0; i < spec.n; ++i) {
        even[static_cast<size_t>(i)] = spec.re[static_cast<size_t>(i)];
    }
    spec.im[0] = 0.0;
    spec.im[static_cast<size_t>(nyquist)] = 0.0;
    for (int i = 1; i < nyquist; ++i) {
        spec.re[static_cast<size_t>(i)] = even[static_cast<size_t>(i)] * (2.0 - a);
        spec.im[static_cast<size_t>(i)] = 0.0;
        spec.re[static_cast<size_t>(spec.n - i)] = even[static_cast<size_t>(spec.n - i)] * a;
        spec.im[static_cast<size_t>(spec.n - i)] = 0.0;
    }

    vDSP_fft_zipD(spec.setup, &split, 1, static_cast<vDSP_Length>(spec.log2n), FFT_FORWARD);

    for (int i = 0; i < spec.n; ++i) {
        const double mag = exp(spec.re[static_cast<size_t>(i)]);
        const double ph = spec.im[static_cast<size_t>(i)];
        spec.re[static_cast<size_t>(i)] = mag * cos(ph);
        spec.im[static_cast<size_t>(i)] = mag * sin(ph);
    }

    vDSP_fft_zipD(spec.setup, &split, 1, static_cast<vDSP_Length>(spec.log2n), FFT_INVERSE);
    vDSP_vsmulD(spec.re.data(), 1, &invN, spec.re.data(), 1, static_cast<vDSP_Length>(spec.n));
    const long shift = static_cast<long>(std::llround(a * 0.5 * static_cast<double>(count - 1)));
    for (long i = 0; i < count; ++i) {
        long src = (i - shift) % spec.n;
        if (src < 0) src += spec.n;
        taps[i] = spec.re[static_cast<size_t>(src)];
    }
}

extern "C" void quantap_dsp_make_intermediate_phase(double* taps, long count) {
    if (!taps) {
        return;
    }
    const double tau = 0.5 * static_cast<double>(count - 1);
    constexpr double kBlend = 0.5;
    minPhaseDesignToTaps(taps, count, [=](int nyquist, int n, double* re, double* im, long) {
        double phMinPrev = 0.0;
        double phMinUnwrapped = 0.0;
        for (int k = 0; k <= nyquist; ++k) {
            const double mag = hypot(re[static_cast<size_t>(k)], im[static_cast<size_t>(k)]);
            const double phMin = atan2(im[static_cast<size_t>(k)], re[static_cast<size_t>(k)]);
            if (k == 0) {
                phMinUnwrapped = phMin;
            } else {
                phMinUnwrapped += wrapToPi(phMin - phMinPrev);
            }
            phMinPrev = phMin;
            const double f = static_cast<double>(k) / static_cast<double>(n);
            const double phLin = -2.0 * kDSPPi * f * tau;
            const double ph = phLin + kBlend * (phMinUnwrapped - phLin);
            re[static_cast<size_t>(k)] = mag * cos(ph);
            im[static_cast<size_t>(k)] = mag * sin(ph);
        }
    });
}
