#pragma once

#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_make_minimum_phase(double* _Nonnull taps, long count);
void quantap_dsp_make_intermediate_phase(double* _Nonnull taps, long count);
void quantap_dsp_make_passband_linear_phase(double* _Nonnull taps, long count, long multiplier);
/// Real-cepstrum lifter: alpha 0 = min-phase, 0.5 = intermediate, 1 = zero-phase.
void quantap_dsp_make_liftered_phase(double* _Nonnull taps, long count, double alpha);
#endif
/// Kaiser interpolating sinc (beta scales 10..18 on long kernels; cutoff 1/L = original Nyquist).
void quantap_dsp_make_kaiser_sinc(double* _Nonnull taps, long count, long multiplier, double cutoff);
void quantap_dsp_make_hann_sinc(double* _Nonnull taps, long count, long multiplier, double cutoff);
double quantap_dsp_gaussian_sigma_per_multiplier(void);
double quantap_dsp_kernel_sum(const double* _Nullable taps, long count);
/// Scale `taps` to DC `toSum` (no-op on zero/NaN sum or unit scale).
void quantap_dspdc_match_to_sum(double* _Nonnull taps, long count, double toSum);
double quantap_dsp_hann_interpolator_dc(long count, long multiplier);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_make_main_lobe_sinc(double* _Nonnull taps, long count, long multiplier);
void quantap_dsp_make_gaussian_kernel(double* _Nonnull taps, long count, long multiplier);
void quantap_dsp_apply_halfband(double* _Nonnull taps, long count);
/// Parks-McClellan with WLS fallback.
void quantap_dsp_fill_remez_or_wls(double* _Nonnull taps, long count, long multiplier, double cutoff);
#endif
long quantap_dsp_peak_index(const double* _Nullable taps, long count);

/// Tap-fill meter peak index; prototypePeak* scale min/intermediate/passband-linear prototypes.
int quantap_dsp_delay_visual_peak_index(
    int tapCount,
    int multiplier,
    int phase,
    int convolve,
    int prototypePeakMin,
    int prototypePeakScaled);

int quantap_dsp_delay_presentation_multiplier(int liveMultiplier, int fallbackMultiplier);

/// Unified interpolator kernel designer with 8-entry cache (returns `count`, or 0 on invalid args / `count < 3`).
int quantap_dsp_kernel_fill(
    double* _Nonnull dst,
    int count,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Pre-warm kernel cache before interpolators exist so load_designed hits cache.
void quantap_dsp_kernel_warm(
    int length,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath);
#endif
void quantap_dsp_zero_stuff(
    const float* _Nonnull interleaved,
    long frames,
    long channels,
    long multiplier,
    double* _Nonnull left,
    double* _Nonnull right);

QUANTAP_C_BRIDGE_END
