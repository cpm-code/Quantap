#pragma once

#include "QuantapCBridge.h"
#include "SpectrumFFT.h"

QUANTAP_C_BRIDGE_BEGIN

/// Deinterleave L/R once for `forward_loaded` (avoids re-converting for underlay).
void quantap_spectrum_fft_kernel_load(QuantapSpectrumFFTKernel* _Nullable kernel, const float* _Nullable interleaved);

/// Quantize float32 to int16/24 (`bits` 16 or 24, else 24) and promote to float64; display only.
void quantap_spectrum_fft_kernel_load_grid(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    int bits);

/// Single-sided FFT (`fftN/2+1`); requires `load` on this hop.
void quantap_spectrum_fft_kernel_forward_loaded(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    QuantapSpectrumFFTChannel channel,
    double* _Nullable mag);

void quantap_spectrum_fft_kernel_smooth_into(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double* _Nullable out);

/// `infinite` is Inf running mean. Else EMA with `alpha` clamped 0…1.
void quantap_spectrum_fft_blend_average(
    double* _Nullable mag,
    double* _Nullable slot,
    int n,
    int* _Nullable has,
    int* _Nullable count,
    int infinite,
    double alpha);

void quantap_spectrum_fft_raw_db(
    const double* _Nullable mag,
    int n,
    double floorDb,
    float* _Nullable db);

QuantapSpectrumMeterKernel* quantap_spectrum_meter_create(void);

void quantap_spectrum_meter_kernel_destroy(QuantapSpectrumMeterKernel* _Nullable kernel);

void quantap_spectrum_meter_kernel_reset(QuantapSpectrumMeterKernel* _Nullable kernel);

void quantap_spectrum_meter_kernel_set_rate(QuantapSpectrumMeterKernel* _Nullable kernel, double sampleRate);

/// `gridBits` 16/24 clips at Source Out rail (`(scale−1)/scale`, −1.0); else 1.0.
void quantap_spectrum_meter_kernel_push(
    QuantapSpectrumMeterKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    int frames,
    double sampleRate,
    double rmsTauSeconds,
    int gridBits);

void quantap_spectrum_meter_kernel_copy(const QuantapSpectrumMeterKernel* _Nullable kernel, QuantapSpectrumMeterAccum* _Nullable out);

/// Candidate minus reference in dB; above reference Nyquist, reference defaults to `floorDb`.
void quantap_spectrum_delta_db(
    const float* _Nullable reference,
    int referenceCount,
    double referenceRate,
    int referenceFFT,
    const float* _Nullable candidate,
    int candidateCount,
    double candidateRate,
    int candidateFFT,
    double floorDb,
    double clipDb,
    float* _Nullable out);

QuantapSpectrumHopState* quantap_spectrum_hop_create(void);

void quantap_spectrum_hop_state_destroy(QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_trio_create(QuantapSpectrumTrio* _Nullable out);

void quantap_spectrum_trio_destroy(QuantapSpectrumTrio* _Nullable trio);

int quantap_spectrum_push(const QuantapSpectrumPushRequest* _Nullable request);

/// Paint Mix-rate passband lane (`passbandReq->fftN/2+1`) from pipe-rate `mag` (`pipeHop`), avoiding decimation droop, aliasing, and cross-Nyquist bleed.
int quantap_spectrum_paint_passband_from_pipe(
    const QuantapSpectrumPushRequest* _Nullable passbandReq,
    QuantapSpectrumHopState* _Nullable pipeHop);

/// Resize ring (`fftN` frames) and bins (`fftN/2+1`), floor-fill paint buffers, and clear FIFO/averages.
void quantap_spectrum_hop_state_rebuild(QuantapSpectrumHopState* _Nullable hop, int fftN, float floorDb);

void quantap_spectrum_hop_state_clear_fifo(QuantapSpectrumHopState* _Nullable hop);

int quantap_spectrum_hop_state_pending_frames(const QuantapSpectrumHopState* _Nullable hop);

/// Append `frames`, keeping newest `capacity`; capacity change replaces ring.
void quantap_spectrum_hop_state_append_fifo(
    QuantapSpectrumHopState* _Nullable hop,
    const float* _Nullable src,
    int frames,
    int capacity);

void quantap_spectrum_hop_state_linearize_fifo(QuantapSpectrumHopState* _Nullable hop, int capacity);

const float* _Nullable quantap_spectrum_hop_state_linear_samples(const QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_hop_state_clear_averages(QuantapSpectrumHopState* _Nullable hop);

/// Floor-fill the secondary hold and zero its until-times. Does not touch the spare.
void quantap_spectrum_hop_state_reset_secondary(QuantapSpectrumHopState* _Nullable hop, float floorDb);

void quantap_spectrum_hop_state_reset_paint(QuantapSpectrumHopState* _Nullable hop, float floorDb);

int quantap_spectrum_hop_state_bin_count(const QuantapSpectrumHopState* _Nullable hop);

/// `other` ≠ 0 is the underlay plane.
double* _Nullable quantap_spectrum_hop_state_mag(QuantapSpectrumHopState* _Nullable hop, int other);

void quantap_spectrum_hop_state_blend_average(
    QuantapSpectrumHopState* _Nullable hop,
    int other,
    int infinite,
    double alpha);

/// Slot 0=primary, 1=underlay, 2=peak-hold; swaps live/spare and reallocates if size != `count`.
float* _Nullable quantap_spectrum_hop_state_rotate_paint(
    QuantapSpectrumHopState* _Nullable hop,
    int slot,
    int count,
    float fill);

const float* _Nullable quantap_spectrum_hop_state_paint_spare(const QuantapSpectrumHopState* _Nullable hop, int slot);

int quantap_spectrum_hop_state_paint_live_count(const QuantapSpectrumHopState* _Nullable hop, int slot);

double* _Nullable quantap_spectrum_hop_state_power_work(QuantapSpectrumHopState* _Nullable hop, int count);

double* _Nullable quantap_spectrum_hop_state_hold_until(QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_hop_state_clear_secondary(QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_hop_state_ensure_secondary(QuantapSpectrumHopState* _Nullable hop, int count, float fill);

const float* _Nullable quantap_spectrum_hop_state_mag_db(const QuantapSpectrumHopState* _Nullable hop, int other);

int quantap_spectrum_hop_state_secondary_count(const QuantapSpectrumHopState* _Nullable hop);

const float* _Nullable quantap_spectrum_hop_state_secondary(const QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_hop_state_lane(
    const QuantapSpectrumHopState* _Nullable hop,
    int slot,
    int wantSecondary,
    QuantapSpectrumHopLane* _Nullable out);

QUANTAP_C_BRIDGE_END
