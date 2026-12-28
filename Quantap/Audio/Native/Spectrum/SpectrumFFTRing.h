#pragma once

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

typedef struct QuantapSpectrumRing QuantapSpectrumRing;

QuantapSpectrumRing* _Nullable quantap_spectrum_ring_create(
    int capacityFrames,
    int maxWriteFrames);
void quantap_spectrum_ring_destroy(QuantapSpectrumRing* _Nullable ring);
#if defined(__cplusplus) || !defined(__OBJC__)
uint32_t* _Nullable quantap_spectrum_ring_armed_word(QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;
#endif
int quantap_spectrum_ring_is_armed(const QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;
void quantap_spectrum_ring_set_armed(QuantapSpectrumRing* _Nullable ring, int on) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_ring_clear(QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;
#endif
uint64_t quantap_spectrum_ring_published_count(const QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;
uint64_t quantap_spectrum_ring_published_source_cursor(const QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;
double quantap_spectrum_ring_published_sample_rate(const QuantapSpectrumRing* _Nullable ring) QUANTAP_RT;

void quantap_spectrum_ring_write_interleaved(
    QuantapSpectrumRing* _Nullable ring,
    const float* _Nullable src,
    int frames,
    double sampleRate,
    int hasSourceCursorEnd,
    uint64_t sourceCursorEnd) QUANTAP_RT;
void quantap_spectrum_ring_write_planar_double(
    QuantapSpectrumRing* _Nullable ring,
    const double* _Nullable left,
    const double* _Nullable right,
    int frames,
    double sampleRate,
    int hasSourceCursorEnd,
    uint64_t sourceCursorEnd) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_spectrum_ring_copy_latest(
    const QuantapSpectrumRing* _Nullable ring,
    float* _Nullable dest,
    int maxFrames,
    double* _Nullable outSampleRate,
    uint64_t* _Nullable outSeq) QUANTAP_RT;
#endif
int quantap_spectrum_ring_copy_ending(
    const QuantapSpectrumRing* _Nullable ring,
    uint64_t end,
    float* _Nullable dest,
    int maxFrames,
    int stride,
    int phase,
    double* _Nullable outSampleRate,
    uint64_t* _Nullable outSeq) QUANTAP_RT;
uint64_t quantap_spectrum_ring_source_cursor(
    const QuantapSpectrumRing* _Nullable ring,
    uint64_t end) QUANTAP_RT;

int quantap_spectrum_block_average_decimate(
    const float* _Nullable source,
    int sourceFrames,
    int stride,
    float* _Nullable dest,
    int maxFrames) QUANTAP_RT;
#if defined(__cplusplus) || !defined(__OBJC__)
/// Positive finite amplitude to dB. Calls inline `ampToDb`.
/// Non-finite, non-positive, and a non-finite product are −∞.
double quantap_spectrum_amp_to_db(double amp);
#endif
/// Log-frequency fraction in [0, 1]. Calls inline `spectrumAxisT` (the column
/// map's log). Non-finite or non-positive `fMin` is 20 Hz.
double quantap_spectrum_axis_t(double hz, double fMin, double fMax);
/// Inverse. Non-finite `t` is 0; otherwise `t` clamps to [0, 1]. Same ends
/// as `quantap_spectrum_axis_t`.
double quantap_spectrum_axis_hz(double t, double fMin, double fMax);
void quantap_spectrum_trace_build_column_map(
    int binCount,
    int fftSize,
    int pixels,
    double sampleRate,
    double fMin,
    double fMax,
    int32_t* _Nullable outColumns);
enum {
    quantapSpectrumTraceHoldNone = 0,
    quantapSpectrumTraceHoldBoth = 1,
    quantapSpectrumTraceHoldLeft = 2
};

int quantap_spectrum_trace_hold_edges(double sampleRate, double fMax);

int quantap_spectrum_trace_curve_samples(
    const float* _Nullable bins,
    const int32_t* _Nullable columns,
    int binCount,
    int pixels,
    double floorDb,
    double* _Nullable outT,
    double* _Nullable outDb,
    int maxSamples,
    int holdToPlotEdge);

QUANTAP_EXTERN_C_END
