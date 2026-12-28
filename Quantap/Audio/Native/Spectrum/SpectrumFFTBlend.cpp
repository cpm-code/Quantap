#include "AudioDeadlinePolicy.h"
#include "SpectrumFFTInternal.h"
#include <memory>
#include "QuantapTestHooks.h"
#include "SpectrumFFTInternal.hpp"
#include "SpectrumSharedBufferBridge.h"
#include "MixPlaybackBridge.h"

#include <cmath>
#include <limits>

namespace {

double lufsFromMsInternal(double ms, double lufsOffsetDb) {
    if (!std::isfinite(ms) || ms <= 1e-12) {
        return -INFINITY;
    }
    return lufsOffsetDb + 10.0 * std::log10(ms);
}

double peakHzInternal(const float* bins, int count, double sampleRate, int fftSize) {
    if (bins == nullptr || count <= 0 || !(sampleRate >= quantap_pcm_min_rate()) || fftSize <= 0) {
        return 0.0;
    }
    int best = 0;
    float bestDb = -std::numeric_limits<float>::infinity();
    for (int i = 1; i < count; ++i) {
        const float v = bins[i];
        if (std::isfinite(v) && v > bestDb) {
            bestDb = v;
            best = i;
        }
    }
    if (best == 0) {
        return 0.0;
    }
    return static_cast<double>(best) * sampleRate / static_cast<double>(fftSize);
}

void snapshotFromAccum(
    const QuantapSpectrumMeterAccum& acc,
    const QuantapSpectrumMeterSnapshotIn& in,
    QuantapSpectrumMeters* out) {
    const double rmsAmp = std::sqrt(std::max(acc.rmsMeanSq, 0.0));
    const double rmsDb = quantap_spectrum_amp_to_db(rmsAmp);
    const double tpDb = quantap_spectrum_amp_to_db(acc.truePeakAbs);
    const double peakRMSAmp = std::sqrt(std::max(acc.crestPeakRMS, 0.0));
    const double peakRMSDb = quantap_spectrum_amp_to_db(peakRMSAmp);
    const double crest =
        (std::isfinite(peakRMSDb) && std::isfinite(rmsDb)) ? peakRMSDb - rmsDb : 0.0;
    const double mom = lufsFromMsInternal(acc.lufsMomentaryMs, in.lufsOffsetDb);
    const double shortTerm = lufsFromMsInternal(acc.lufsShortMs, in.lufsOffsetDb);
    double integrated = -INFINITY;
    switch (acc.lufsGate) {
    case 0:
        integrated = lufsFromMsInternal(acc.lufsMomentaryMs, in.lufsOffsetDb);
        break;
    case 1:
        integrated = lufsFromMsInternal(acc.lufsGatedMs, in.lufsOffsetDb);
        break;
    default:
        integrated = -INFINITY;
        break;
    }
    const double bias = in.rmsBiasDb;
    double shownRMS = rmsDb;
    if (in.usesLUFS != 0) {
        shownRMS = in.meteringIsLUFSSL != 0 ? shortTerm : mom;
    } else if (std::isfinite(rmsDb)) {
        shownRMS = rmsDb + bias;
    }
    out->rmsDb = shownRMS;
    out->truePeakDb = tpDb;
    out->lufsIntegrated = integrated;
    out->crestDb = crest;
    out->clipCount = acc.clipCount;
    out->truePeakClipCount = acc.truePeakClipCount;
}

} // namespace

void quantap_spectrum_fft_blend_average(
    double* mag,
    double* slot,
    int n,
    int* has,
    int* count,
    int infinite,
    double alpha) {
    if (mag == nullptr || slot == nullptr || n <= 0 || has == nullptr || count == nullptr) {
        return;
    }
    if (*has == 0) {
        std::memcpy(slot, mag, static_cast<size_t>(n) * sizeof(double));
        *has = 1;
        *count = 1;
        return;
    }
    if (infinite != 0) {
        *count += 1;
        const double invN = 1.0 / static_cast<double>(std::max(*count, 1));
        const float64x2_t vInvN = vdupq_n_f64(invN);
        int i = 0;
        for (; i + 2 <= n; i += 2) {
            const float64x2_t vm = vld1q_f64(mag + i);
            const float64x2_t vs = vld1q_f64(slot + i);
            const float64x2_t next = vaddq_f64(vs, vmulq_f64(vsubq_f64(vm, vs), vInvN));
            vst1q_f64(slot + i, next);
            vst1q_f64(mag + i, next);
        }
        for (; i < n; ++i) {
            slot[i] += (mag[i] - slot[i]) * invN;
            mag[i] = slot[i];
        }
        return;
    }
    const double a = std::min(1.0, std::max(0.0, alpha));
    const float64x2_t va = vdupq_n_f64(a);
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        const float64x2_t vm = vld1q_f64(mag + i);
        const float64x2_t vs = vld1q_f64(slot + i);
        const float64x2_t next = vaddq_f64(vs, vmulq_f64(vsubq_f64(vm, vs), va));
        vst1q_f64(slot + i, next);
        vst1q_f64(mag + i, next);
    }
    for (; i < n; ++i) {
        slot[i] += (mag[i] - slot[i]) * a;
        mag[i] = slot[i];
    }
}

void quantap_spectrum_fft_raw_db(const double* mag, int n, double floorDb, float* db) {
    if (mag == nullptr || db == nullptr || n <= 0) {
        return;
    }
    const double floor = std::isfinite(floorDb) ? floorDb : kFloorDb;
    thread_local std::vector<double> tlsRawLog;
    if (static_cast<int>(tlsRawLog.size()) < n) {
        tlsRawLog.resize(std::max(static_cast<size_t>(n), static_cast<size_t>(quantapSpectrumMaxBins)));
    }
    double* logWork = tlsRawLog.data();
    vvlog10(logWork, mag, &n);
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    const float64x2_t vZero = vdupq_n_f64(0.0);
    const float64x2_t vTwenty = vdupq_n_f64(20.0);
    const float64x2_t vFloor = vdupq_n_f64(floor);
    int k = 0;
    for (; k + 2 <= n; k += 2) {
        const float64x2_t vMag = vld1q_f64(mag + k);
        const uint64x2_t badMag = vorrq_u64(
            vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vMag), expMask), expMask),
            vcleq_f64(vMag, vZero));
        float64x2_t vVal = vmulq_f64(vld1q_f64(logWork + k), vTwenty);
        const uint64x2_t badVal = vorrq_u64(
            badMag,
            vorrq_u64(vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vVal), expMask), expMask), vcltq_f64(vVal, vFloor)));
        vVal = vbslq_f64(badVal, vFloor, vVal);
        vst1_f32(db + k, vcvt_f32_f64(vVal));
    }
    for (; k < n; ++k) {
        double val = ampToDb(mag[k]);
        if (!std::isfinite(val) || val < floor) {
            val = floor;
        }
        db[k] = static_cast<float>(val);
    }
}

QuantapSpectrumRing* quantap_spectrum_ring_create(int capacityFrames, int maxWriteFrames) {
    return std::make_unique<QuantapSpectrumRing>(capacityFrames, maxWriteFrames).release();
}
void quantap_spectrum_ring_destroy(QuantapSpectrumRing* ring) {
    auto owned = std::unique_ptr<QuantapSpectrumRing>(ring);
}
uint32_t* quantap_spectrum_ring_armed_word(QuantapSpectrumRing* ring) QUANTAP_RT {
    return ring ? &ring->armedFlag : nullptr;
}
int quantap_spectrum_ring_is_armed(const QuantapSpectrumRing* ring) QUANTAP_RT {
    return (ring && quantap_atomic_load32(&ring->armedFlag) != 0) ? 1 : 0;
}
void quantap_spectrum_ring_set_armed(QuantapSpectrumRing* ring, int on) QUANTAP_RT {
    if (!ring) return;
    quantap_atomic_store32(&ring->armedFlag, on != 0 ? 1u : 0u);
    if (on == 0) spectrumRingClearImpl(ring);
}
void quantap_spectrum_ring_clear(QuantapSpectrumRing* ring) QUANTAP_RT { spectrumRingClearImpl(ring); }
uint64_t quantap_spectrum_ring_published_count(const QuantapSpectrumRing* ring) QUANTAP_RT {
    if (!ring || spectrumRingClearPending(ring)) return 0;
    return quantap_atomic_load64(&ring->framesWritten);
}
uint64_t quantap_spectrum_ring_published_source_cursor(const QuantapSpectrumRing* ring) QUANTAP_RT {
    if (!ring || spectrumRingClearPending(ring)) return 0;
    return quantap_atomic_load64(&ring->sourceCursor);
}
double quantap_spectrum_ring_published_sample_rate(const QuantapSpectrumRing* ring) QUANTAP_RT {
    return spectrumRingPublishedSampleRateImpl(ring);
}
void quantap_spectrum_ring_write_interleaved(
    QuantapSpectrumRing* ring, const float* src, int frames, double sampleRate, int hasEnd, uint64_t end) QUANTAP_RT {
    spectrumRingWriteInterleavedImpl(ring, src, frames, sampleRate, hasEnd, end);
}
void quantap_spectrum_ring_write_planar_double(
    QuantapSpectrumRing* ring, const double* left, const double* right, int frames, double sampleRate, int hasEnd, uint64_t end) QUANTAP_RT {
    spectrumRingWritePlanarDoubleImpl(ring, left, right, frames, sampleRate, hasEnd, end);
}
int quantap_spectrum_ring_copy_latest(
    const QuantapSpectrumRing* ring, float* dest, int maxFrames, double* outRate, uint64_t* outSeq) QUANTAP_RT {
    return spectrumRingCopyLatestImpl(ring, dest, maxFrames, outRate, outSeq);
}
int quantap_spectrum_ring_copy_ending(
    const QuantapSpectrumRing* ring, uint64_t end, float* dest, int maxFrames, int stride, int phase, double* outRate, uint64_t* outSeq) QUANTAP_RT {
    return spectrumRingCopyEndingImpl(ring, end, dest, maxFrames, stride, phase, outRate, outSeq);
}
uint64_t quantap_spectrum_ring_source_cursor(const QuantapSpectrumRing* ring, uint64_t end) QUANTAP_RT {
    return spectrumRingSourceCursorAt(ring, end);
}
int quantap_spectrum_block_average_decimate(
    const float* source, int sourceFrames, int stride, float* dest, int maxFrames) QUANTAP_RT {
    return spectrumBlockAverageDecimateImpl(source, sourceFrames, stride, dest, maxFrames);
}
double quantap_spectrum_amp_to_db(double amp) {
    return ampToDb(amp);
}

double quantap_spectrum_lufs_from_ms(double ms, double lufsOffsetDb) {
    return lufsFromMsInternal(ms, lufsOffsetDb);
}

double quantap_spectrum_peak_hz(const float* bins, int count, double sampleRate, int fftSize) {
    return peakHzInternal(bins, count, sampleRate, fftSize);
}

void quantap_spectrum_meter_snapshot(
    const QuantapSpectrumMeterSnapshotIn* in,
    QuantapSpectrumMeters* out) {
    if (out == nullptr) {
        return;
    }
    if (in == nullptr || in->meters == nullptr || in->hop == nullptr) {
        *out = quantap_spectrum_meters_silent();
        return;
    }
    QuantapSpectrumMeterAccum acc{};
    quantap_spectrum_meter_kernel_copy(in->meters, &acc);
    snapshotFromAccum(acc, *in, out);
}

double quantap_spectrum_axis_t(double hz, double fMin, double fMax) {
    return spectrumAxisT(hz, fMin, fMax);
}
double quantap_spectrum_axis_hz(double t, double fMin, double fMax) {
    return spectrumAxisHz(t, fMin, fMax);
}
void quantap_spectrum_trace_build_column_map(
    int binCount, int fftSize, int pixels, double sampleRate, double fMin, double fMax, int32_t* outColumns) {
    spectrumTraceBuildColumnMapImpl(binCount, fftSize, pixels, sampleRate, fMin, fMax, outColumns);
}
int quantap_spectrum_trace_hold_edges(double sampleRate, double fMax) {
    const double nyquist = sampleRate * 0.5;
    if (!std::isfinite(fMax) || !std::isfinite(nyquist) || !(nyquist > 0.0)) {
        return quantapSpectrumTraceHoldBoth;
    }
    return fMax > nyquist * 1.01 ? quantapSpectrumTraceHoldLeft : quantapSpectrumTraceHoldBoth;
}

int quantap_spectrum_trace_curve_samples(
    const float* bins, const int32_t* columns, int binCount, int pixels, double floorDb, double* outT, double* outDb, int maxSamples, int holdToPlotEdge) {
    return spectrumTraceCurveSamplesImpl(bins, columns, binCount, pixels, floorDb, outT, outDb, maxSamples, holdToPlotEdge);
}
