#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapDSPTruePeakLimiterState QuantapDSPTruePeakLimiterState;

QuantapDSPTruePeakLimiterState* _Nonnull quantap_dsp_true_peak_limiter_create(void);
void quantap_dsp_true_peak_limiter_state_destroy(QuantapDSPTruePeakLimiterState* _Nonnull state);

/// Allocate delay/OS work for `maxBlock` output-rate frames (re-calling with <= `maxBlock` won't grow); `multiplier` keeps look-ahead TAP frames on-grid.
void quantap_dsp_true_peak_limiter_state_prepare(
    QuantapDSPTruePeakLimiterState* _Nonnull state,
    double outputRate,
    int maxBlock,
    int multiplier);

/// Rate / L only (no allocation if `prepare` covered this block size).
void quantap_dsp_true_peak_limiter_state_set_rate(
    QuantapDSPTruePeakLimiterState* _Nonnull state,
    double outputRate,
    int multiplier);

void quantap_dsp_true_peak_limiter_state_set_ceiling_db(QuantapDSPTruePeakLimiterState* _Nonnull state, double db);
void quantap_dsp_true_peak_limiter_state_set_enabled(QuantapDSPTruePeakLimiterState* _Nonnull state, int enabled);
void quantap_dsp_true_peak_limiter_state_reset(QuantapDSPTruePeakLimiterState* _Nonnull state);

/// In-place planar stereo at the interpolator output rate.
void quantap_dsp_true_peak_limiter_state_process_planar(
    QuantapDSPTruePeakLimiterState* _Nonnull state,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

/// Output-rate delay (look-ahead + cascade delay), exact multiple of L.
int quantap_dsp_true_peak_limiter_state_look_ahead_samples(const QuantapDSPTruePeakLimiterState* _Nonnull state);
int quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(const QuantapDSPTruePeakLimiterState* _Nonnull state);
float quantap_dsp_true_peak_limiter_state_last_gain(const QuantapDSPTruePeakLimiterState* _Nonnull state);
float quantap_dsp_true_peak_limiter_state_true_peak_in(const QuantapDSPTruePeakLimiterState* _Nonnull state);
double quantap_dsp_true_peak_limiter_state_ceiling_db(const QuantapDSPTruePeakLimiterState* _Nonnull state);
float quantap_dsp_true_peak_limiter_state_overshoot(const QuantapDSPTruePeakLimiterState* _Nonnull state);
int quantap_dsp_true_peak_limiter_state_delay_capacity(const QuantapDSPTruePeakLimiterState* _Nonnull state);
int quantap_dsp_true_peak_limiter_state_work_capacity(const QuantapDSPTruePeakLimiterState* _Nonnull state);

/// Detection oversampling (2/4/8/16) so `rate * OS` >= 1.4 MHz.
int quantap_dsp_true_peak_limiter_state_oversampling(const QuantapDSPTruePeakLimiterState* _Nonnull state);
double quantap_dsp_true_peak_limiter_state_detection_rate(const QuantapDSPTruePeakLimiterState* _Nonnull state);
/// Half-band cascade group delay in output-rate samples.
int quantap_dsp_true_peak_limiter_state_cascade_delay_samples(const QuantapDSPTruePeakLimiterState* _Nonnull state);
int quantap_dsp_true_peak_limiter_state_stage_count(const QuantapDSPTruePeakLimiterState* _Nonnull state);
int quantap_dsp_true_peak_limiter_oversampling_for_rate(double outputRate);
int quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(int oversampling);
/// Taps of 255-tap Kaiser half-band stage `stage` (0 outside).
int quantap_dsp_true_peak_limiter_stage_taps(int stage);

QUANTAP_C_BRIDGE_END
