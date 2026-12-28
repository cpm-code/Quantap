#pragma once

#include <stdint.h>

#include "DSPParameterPresentationBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `mode`: 0 FIR, 1 hybrid, 2 bandwidth, 3 halfband.
typedef struct QuantapDSPRenderMode {
    int mode;
    int phaseTransient;
    int spectralMix;
} QuantapDSPRenderMode;

/// Nonzero when the sink cannot accept 24-bit at the source rate or at any allowed multiple
/// (unknown capabilities return 0).
int quantap_dsp_pointless(
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* _Nullable allowed,
    int allowedCount,
    const double* _Nullable rates,
    int rateCount,
    const double* _Nullable modeRates,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_accepts24_any(
    int isUnknown,
    int noSharedModes,
    const int* _Nullable modeDepths,
    int modeCount,
    const int* _Nullable bitDepths,
    int depthCount);
#endif

/// Nonzero when a live chrome multiplier may be adopted: L ≥ 2, or L = 1 while DSP is live.
int quantap_dsp_chrome_adopts_multiplier(int L, int dspLive);

int quantap_dsp_uses_dual_interpolators(int phase);
int quantap_dsp_uses_passband(int phase);

int quantap_dsp_applies_spectral_mix(int convolve, int phase);
int quantap_dsp_applies_halfband(int convolve, int phase, int multiplier);
int quantap_dsp_applies_bandwidth_mix(int convolve, int phase, int multiplier);
int quantap_dsp_shows_solo_delta(int convolve, int phase, int multiplier);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_render_mode(
    int phase, int convolve, int multiplier, QuantapDSPRenderMode* out);
#endif

int quantap_dsp_allowed_convolves(int phase, int* _Nullable out, int outCap);

int quantap_dsp_allows_convolve(int convolve, int phase);
int quantap_dsp_clamp_convolve(int convolve, int phase);

int quantap_dsp_kernel_applies(int convolve, int phase, int multiplier);
int quantap_dsp_passband_applies(int phase, int convolve, int multiplier);
int quantap_dsp_prototype_applies(int phase, int convolve, int multiplier);
int quantap_dsp_phase_math_applies(int phase, int convolve, int multiplier);
int quantap_dsp_split_applies(int phase, int convolve, int multiplier);
int quantap_dsp_clamp_solo_delta(int on, int phase, int convolve, int multiplier);

/// OPRA band type → tone kind code, or -1 when unsupported.
int quantap_opra_kind(const char* _Nullable type);

int quantap_opra_slope_legal(int slope);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_kernel_cache_cap(void);
int quantap_dsp_kernel_cache_put_evict(int orderCount, int keyAlreadyPresent);
#endif

int quantap_dsp_cold_multiplier_before_reconcile(void);
int quantap_dsp_cold_reconfigure_before_first_handshake(void);
int quantap_dsp_cold_should_reconfigure_after_reconcile(
    int sessionOnBefore, int sessionOnAfter);

QUANTAP_C_BRIDGE_END
