#include "SpectrumFFTInternal.hpp"
#include "SpectrumFFTInternal.h"
#include "QuantapStereoConvert.hpp"
#include <memory>
#include "SpectrumSharedBufferBridge.h"

QuantapSpectrumFFTKernel* quantap_spectrum_fft_create(void) {
    return std::make_unique<QuantapSpectrumFFTKernel>().release();
}

void quantap_spectrum_trio_create(QuantapSpectrumTrio* out) {
    if (out == nullptr) return;
    *out = QuantapSpectrumTrio{};
    out->fft = quantap_spectrum_fft_create();
    out->meters = quantap_spectrum_meter_create();
    out->hop = quantap_spectrum_hop_create();
}

void quantap_spectrum_trio_destroy(QuantapSpectrumTrio* trio) {
    if (trio == nullptr) return;
    quantap_spectrum_fft_kernel_destroy(trio->fft);
    quantap_spectrum_meter_kernel_destroy(trio->meters);
    quantap_spectrum_hop_state_destroy(trio->hop);
    trio->fft = nullptr;
    trio->meters = nullptr;
    trio->hop = nullptr;
}

void quantap_spectrum_fft_kernel_destroy(QuantapSpectrumFFTKernel* kernel) {
    auto owned = std::unique_ptr<QuantapSpectrumFFTKernel>(kernel);
}

void quantap_spectrum_fft_kernel_set_size(
    QuantapSpectrumFFTKernel* kernel,
    int fftN,
    QuantapSpectrumFFTWindow window) {
    if (kernel == nullptr || !isPow2AtLeast(fftN, 2)) {
        return;
    }
    if (window < quantapSpectrumFFTWindowHann || window > quantapSpectrumFFTWindowRectangular) {
        window = quantapSpectrumFFTWindowHann;
    }
    const bool sizeChanged = kernel->fftN != fftN;
    const bool windowChanged = kernel->windowKind != window;
    if (!sizeChanged && !windowChanged && kernel->setup != nullptr) {
        return;
    }
    kernel->windowKind = window;
    if (sizeChanged || kernel->setup == nullptr) {
        if (sizeChanged) {
            kernel->fftN = fftN;
            kernel->log2n = static_cast<int>(log2Pow2(fftN));
            kernel->window.assign(static_cast<size_t>(fftN), 0.0);
            kernel->left.assign(static_cast<size_t>(fftN), 0.0);
            kernel->right.assign(static_cast<size_t>(fftN), 0.0);
            kernel->realWork.assign(static_cast<size_t>(fftN), 0.0);
            kernel->fftRe.assign(static_cast<size_t>(fftN / 2), 0.0);
            kernel->fftIm.assign(static_cast<size_t>(fftN / 2), 0.0);
            kernel->dbWork.assign(static_cast<size_t>(fftN / 2 + 1), 0.0);
            kernel->planarLoaded = false;
            if (kernel->setup) {
                vDSP_destroy_fftsetupD(kernel->setup);
                kernel->setup = nullptr;
            }
        }
        if (kernel->setup == nullptr) {
            kernel->setup = vDSP_create_fftsetupD(
                static_cast<vDSP_Length>(std::max(kernel->log2n, 1)),
                kFFTRadix2);
        }
        if (kernel->setup == nullptr) {
            return;
        }
    }
    const int n = kernel->fftN;
    if (n <= 1) {
        kernel->window = {1.0};
        return;
    }
    for (int i = 0; i < n; ++i) {
        const double t = 2.0 * M_PI * static_cast<double>(i) / static_cast<double>(n);
        switch (window) {
        case quantapSpectrumFFTWindowBlackman:
            kernel->window[static_cast<size_t>(i)] =
                0.42 - 0.5 * std::cos(t) + 0.08 * std::cos(2.0 * t);
            break;
        case quantapSpectrumFFTWindowRectangular:
            kernel->window[static_cast<size_t>(i)] = 1.0;
            break;
        default:
            kernel->window[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(t);
            break;
        }
    }
}

void quantap_spectrum_fft_kernel_load(QuantapSpectrumFFTKernel* kernel, const float* interleaved) {
    if (kernel == nullptr || interleaved == nullptr || kernel->fftN <= 1) {
        return;
    }
    const int n = kernel->fftN;
    quantap::stereo::deinterleaveFloatToPlanarDoubleNeon(interleaved, kernel->left.data(), kernel->right.data(), n);
    kernel->planarLoaded = true;
}

void quantap_spectrum_fft_kernel_load_grid(
    QuantapSpectrumFFTKernel* kernel,
    const float* interleaved,
    int bits) {
    if (kernel == nullptr || interleaved == nullptr || kernel->fftN <= 1) {
        return;
    }
    const int n = kernel->fftN;
    const double scale = spectrumGridScale(bits);
    spectrumGridLoadPlanar(interleaved, n, scale, kernel->left.data(), kernel->right.data());
    kernel->planarLoaded = true;
}

void quantap_spectrum_grid_quantize_interleaved(float* interleaved, int frames, int bits) {
    if (interleaved == nullptr || frames <= 0) {
        return;
    }
    const int useBits = (bits == 16 || bits == 24) ? bits : 24;
    const double scale = spectrumGridScale(useBits);
    spectrumGridQuantizeBody(interleaved, frames * 2, scale);
}

void quantap_spectrum_fft_kernel_forward_loaded(
    QuantapSpectrumFFTKernel* kernel,
    QuantapSpectrumFFTChannel channel,
    double* mag) {
    if (kernel == nullptr || mag == nullptr || kernel->setup == nullptr || kernel->fftN <= 1 || !kernel->planarLoaded) {
        return;
    }
    if (channel < quantapSpectrumFFTChannelLeft || channel > quantapSpectrumFFTChannelDifference) {
        channel = quantapSpectrumFFTChannelSum;
    }
    const int n = kernel->fftN;
    const int half = n / 2;
    const double* lPtr = kernel->left.data();
    const double* rPtr = kernel->right.data();
    const double* wPtr = kernel->window.data();
    double* rp = kernel->fftRe.data();
    double* ip = kernel->fftIm.data();
    // Keep fused NEON M/S mix+window+ctozD in registers instead of 3-4 separate vDSP passes.
    int i = 0;
    if (channel == quantapSpectrumFFTChannelLeft) {
        for (; i + 4 <= n; i += 4) {
            const float64x2_t a = vmulq_f64(vld1q_f64(lPtr + i), vld1q_f64(wPtr + i));
            const float64x2_t b = vmulq_f64(vld1q_f64(lPtr + i + 2), vld1q_f64(wPtr + i + 2));
            vst1q_f64(rp + (i >> 1), vuzp1q_f64(a, b));
            vst1q_f64(ip + (i >> 1), vuzp2q_f64(a, b));
        }
        for (; i < n; ++i) {
            const double v = lPtr[i] * wPtr[i];
            ((i & 1) == 0 ? rp : ip)[i >> 1] = v;
        }
    } else if (channel == quantapSpectrumFFTChannelRight) {
        for (; i + 4 <= n; i += 4) {
            const float64x2_t a = vmulq_f64(vld1q_f64(rPtr + i), vld1q_f64(wPtr + i));
            const float64x2_t b = vmulq_f64(vld1q_f64(rPtr + i + 2), vld1q_f64(wPtr + i + 2));
            vst1q_f64(rp + (i >> 1), vuzp1q_f64(a, b));
            vst1q_f64(ip + (i >> 1), vuzp2q_f64(a, b));
        }
        for (; i < n; ++i) {
            const double v = rPtr[i] * wPtr[i];
            ((i & 1) == 0 ? rp : ip)[i >> 1] = v;
        }
    } else if (channel == quantapSpectrumFFTChannelDifference) {
        for (; i + 4 <= n; i += 4) {
            const float64x2_t a = vmulq_f64(vsubq_f64(vld1q_f64(lPtr + i), vld1q_f64(rPtr + i)), vld1q_f64(wPtr + i));
            const float64x2_t b = vmulq_f64(vsubq_f64(vld1q_f64(lPtr + i + 2), vld1q_f64(rPtr + i + 2)), vld1q_f64(wPtr + i + 2));
            vst1q_f64(rp + (i >> 1), vuzp1q_f64(a, b));
            vst1q_f64(ip + (i >> 1), vuzp2q_f64(a, b));
        }
        for (; i < n; ++i) {
            const double v = (lPtr[i] - rPtr[i]) * wPtr[i];
            ((i & 1) == 0 ? rp : ip)[i >> 1] = v;
        }
    } else {
        for (; i + 4 <= n; i += 4) {
            const float64x2_t a = vmulq_f64(vaddq_f64(vld1q_f64(lPtr + i), vld1q_f64(rPtr + i)), vld1q_f64(wPtr + i));
            const float64x2_t b = vmulq_f64(vaddq_f64(vld1q_f64(lPtr + i + 2), vld1q_f64(rPtr + i + 2)), vld1q_f64(wPtr + i + 2));
            vst1q_f64(rp + (i >> 1), vuzp1q_f64(a, b));
            vst1q_f64(ip + (i >> 1), vuzp2q_f64(a, b));
        }
        for (; i < n; ++i) {
            const double v = (lPtr[i] + rPtr[i]) * wPtr[i];
            ((i & 1) == 0 ? rp : ip)[i >> 1] = v;
        }
    }
    DSPDoubleSplitComplex split{rp, ip};
    vDSP_fft_zripD(kernel->setup, &split, 1, static_cast<vDSP_Length>(kernel->log2n), FFT_FORWARD);
    const double cg = std::max(coherentGain(kernel->windowKind), 1e-12);
    const double chScale = (channel == quantapSpectrumFFTChannelLeft || channel == quantapSpectrumFFTChannelRight) ? 1.0 : 0.5;
    // vDSP_fft_zripD scales forward outputs by 2x relative to vDSP_fft_zipD.
    const double dcScale = 0.5 * chScale / (static_cast<double>(n) * cg);
    const double scale = chScale / (static_cast<double>(n) * cg);
    mag[0] = std::fabs(rp[0]) * dcScale;
    mag[half] = std::fabs(ip[0]) * dcScale;
    const int bins = half - 1;
    if (bins > 0) {
        // Keep fused NEON hypot+scale instead of vDSP_zvabsD followed by vDSP_vsmulD.
        const float64x2_t vScale = vdupq_n_f64(scale);
        int k = 1;
        for (; k + 2 <= half; k += 2) {
            const float64x2_t re = vld1q_f64(rp + k);
            const float64x2_t im = vld1q_f64(ip + k);
            const float64x2_t m = vmulq_f64(vsqrtq_f64(vfmaq_f64(vmulq_f64(re, re), im, im)), vScale);
            vst1q_f64(mag + k, m);
        }
        for (; k < half; ++k) {
            mag[k] = std::hypot(rp[k], ip[k]) * scale;
        }
    }
}

void quantap_spectrum_fft_kernel_forward(
    QuantapSpectrumFFTKernel* kernel,
    const float* interleaved,
    QuantapSpectrumFFTChannel channel,
    double* mag) {
    quantap_spectrum_fft_kernel_load(kernel, interleaved);
    quantap_spectrum_fft_kernel_forward_loaded(kernel, channel, mag);
}

void quantap_spectrum_fft_kernel_prepare_paint(
    QuantapSpectrumFFTKernel* kernel,
    int binCount,
    double sampleRate,
    int fftSize,
    double fractionOfOctave,
    double slopeDbPerOctave) {
    if (kernel == nullptr || binCount <= 0) {
        return;
    }
    const bool same = kernel->paintN == binCount && std::fabs(kernel->paintFs - sampleRate) < 0.5 && kernel->paintFFT == fftSize && std::fabs(kernel->paintFrac - fractionOfOctave) < 1e-12 && std::fabs(kernel->paintSlope - slopeDbPerOctave) < 1e-12 && static_cast<int>(kernel->slopeAdd.size()) == binCount && static_cast<int>(kernel->smoothLo.size()) == binCount;
    if (same) {
        return;
    }
    kernel->paintN = binCount;
    kernel->paintFs = sampleRate;
    kernel->paintFFT = fftSize;
    kernel->paintFrac = fractionOfOctave;
    kernel->paintSlope = slopeDbPerOctave;
    kernel->slopeAdd.assign(static_cast<size_t>(binCount), 0.0);
    kernel->smoothLo.assign(static_cast<size_t>(binCount), 1);
    kernel->smoothHi.assign(static_cast<size_t>(binCount), 1);
    kernel->powerPrefix.assign(static_cast<size_t>(binCount + 1), 0.0);
    kernel->finitePrefix.assign(static_cast<size_t>(binCount + 1), 0);
    const double fftN = static_cast<double>(std::max(fftSize, 1));
    const double half = fractionOfOctave > 0.0 ? fractionOfOctave * 0.5 * std::log(2.0) : 0.0;
    const double loScale = half > 0.0 ? std::exp(-half) : 1.0;
    const double hiScale = half > 0.0 ? std::exp(half) : 1.0;
    for (int k = 0; k < binCount; ++k) {
        const double hz = static_cast<double>(k) * sampleRate / fftN;
        kernel->slopeAdd[static_cast<size_t>(k)] = slopeGainDb(std::max(hz, 1.0), slopeDbPerOctave);
        if (fractionOfOctave > 0.0 && k >= 1 && k < binCount - 1 && hz > 0.0 && sampleRate >= kPCMMinRate) {
            int lo = static_cast<int>(std::floor(static_cast<double>(k) * loScale));
            int hi = static_cast<int>(std::ceil(static_cast<double>(k) * hiScale));
            lo = std::max(1, lo);
            hi = std::min(binCount - 1, std::max(lo, hi));
            kernel->smoothLo[static_cast<size_t>(k)] = lo;
            kernel->smoothHi[static_cast<size_t>(k)] = hi;
        }
    }
}

void quantap_spectrum_fft_kernel_smooth_into(
    QuantapSpectrumFFTKernel* kernel,
    const double* mag,
    int n,
    double* out) {
    if (kernel == nullptr || mag == nullptr || out == nullptr || n <= 0) {
        return;
    }
    if (static_cast<int>(kernel->powerPrefix.size()) != n + 1) {
        kernel->powerPrefix.assign(static_cast<size_t>(n + 1), 0.0);
        kernel->finitePrefix.assign(static_cast<size_t>(n + 1), 0);
    }
    const int* lo =
        static_cast<int>(kernel->smoothLo.size()) == n ? kernel->smoothLo.data() : nullptr;
    const int* hi =
        static_cast<int>(kernel->smoothHi.size()) == n ? kernel->smoothHi.data() : nullptr;
    smoothPower(
        mag,
        n,
        kernel->paintFrac,
        kernel->paintFs,
        lo,
        hi,
        kernel->powerPrefix.data(),
        kernel->finitePrefix.data(),
        out);
}

void quantap_spectrum_fft_kernel_paint_db(
    QuantapSpectrumFFTKernel* kernel,
    const double* mag,
    int n,
    double floorDb,
    float* db) {
    quantap_spectrum_fft_kernel_paint_grid_db(kernel, mag, n, floorDb, 0, db);
}

void quantap_spectrum_fft_kernel_paint_grid_db(
    QuantapSpectrumFFTKernel* kernel,
    const double* mag,
    int n,
    double floorDb,
    int gridBits,
    float* db) {
    if (mag == nullptr || db == nullptr || n <= 0) {
        return;
    }
    const double floor = std::isfinite(floorDb) ? floorDb : kFloorDb;
    const double* slope = nullptr;
    if (kernel != nullptr && static_cast<int>(kernel->slopeAdd.size()) == n) {
        slope = kernel->slopeAdd.data();
    }
    const bool grid = gridBits == 16 || gridBits == 24;
    const double mark = grid ? gridMarkDb(gridBits) : 0.0;
    const double pg = grid && kernel != nullptr
                          ? processingGainDb(kernel->fftN, kernel->windowKind)
                          : 0.0;
    double* logWork = nullptr;
    if (kernel != nullptr) {
        if (static_cast<int>(kernel->dbWork.size()) < n) {
            kernel->dbWork.resize(static_cast<size_t>(n));
        }
        logWork = kernel->dbWork.data();
    } else {
        thread_local std::vector<double> tlsLogWork;
        if (static_cast<int>(tlsLogWork.size()) < n) {
            tlsLogWork.resize(std::max(static_cast<size_t>(n), static_cast<size_t>(quantapSpectrumMaxBins)));
        }
        logWork = tlsLogWork.data();
    }
    vvlog10(logWork, mag, &n);
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const float64x2_t vTwenty = vdupq_n_f64(20.0);
    const float64x2_t vFloor = vdupq_n_f64(floor);
    const float64x2_t vMark = vdupq_n_f64(mark);
    const float64x2_t vPg = vdupq_n_f64(pg);
    int k = 0;
    for (; k + 2 <= n; k += 2) {
        const float64x2_t vMag = vld1q_f64(mag + k);
        const uint64x2_t magNonFin = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vMag), expMask), expMask);
        const uint64x2_t magLeZero = vcleq_f64(vMag, vZero);
        float64x2_t vVal = vmulq_f64(vld1q_f64(logWork + k), vTwenty);
        const uint64x2_t valNonFin =
            vorrq_u64(vorrq_u64(magNonFin, magLeZero), vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vVal), expMask), expMask));
        if (slope != nullptr) {
            const float64x2_t vSlope = vld1q_f64(slope + k);
            vVal = vbslq_f64(valNonFin, vVal, vaddq_f64(vVal, vSlope));
        }
        const uint64x2_t afterNonFin =
            vorrq_u64(valNonFin, vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vVal), expMask), expMask));
        const uint64x2_t silenced = vorrq_u64(afterNonFin, vcleq_f64(vVal, vFloor));
        vVal = vbslq_f64(silenced, vFloor, vVal);
        if (grid) {
            const uint64x2_t belowMark = vcltq_f64(vVal, vMark);
            const float64x2_t lifted = vminq_f64(vaddq_f64(vVal, vPg), vMark);
            const float64x2_t elseVal = vbslq_f64(silenced, vMark, vVal);
            vVal = vbslq_f64(belowMark, lifted, elseVal);
        }
        vst1_f32(db + k, vcvt_f32_f64(vVal));
    }
    for (; k < n; ++k) {
        double val = ampToDb(mag[k]);
        if (std::isfinite(val) && slope != nullptr) {
            val += slope[k];
        }
        const bool silenced = !std::isfinite(val) || val <= floor;
        if (silenced) {
            val = floor;
        }
        if (grid) {
            if (val < mark) {
                val = std::min(val + pg, mark);
            } else if (silenced) {
                val = mark;
            }
        }
        db[k] = static_cast<float>(val);
    }
}
