#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

double quantap_hal_pressure_usage_floor(void);
uint64_t quantap_hal_pressure_quiet_callbacks(void);
int quantap_hal_pressure_tap_overload_count(void);
double quantap_hal_pressure_overload_window(void);

int quantap_hal_pressure_is_pressed(
    double usage,
    uint64_t callbacks,
    int tapOverloads,
    int hasLastEventAge,
    double lastEventAge);

double quantap_hal_io_load_warn_fire_at(void);
double quantap_hal_io_load_warn_clear_at(void);
uint64_t quantap_hal_io_load_warn_min_callbacks(void);
double quantap_hal_io_load_warn_cold_start_cap(void);
double quantap_hal_io_load_warn_ema_keep(void);
double quantap_hal_io_load_warn_ema_blend(void);

double quantap_hal_io_load_warn_next_ema(double previous, double sample);

void quantap_hal_io_load_warn_next_state(
    double usageEMA,
    uint64_t callbacks,
    int warned,
    int* out_fire,
    int* out_warned);

/// Clamps sub-floor rate to 48 kHz so IO budget doesn't make usage infinite.
double quantap_hal_io_budget_sample_rate(double sampleRate);

double quantap_hal_stage_ema_seconds(void);

double quantap_hal_io_usage_cap(void);

double quantap_hal_io_usage_clamped(double raw);

double quantap_hal_stage_ema_alpha(double dt);

void quantap_stage_ema_bank(
    double* _Nullable values,
    const double* _Nullable samples,
    int count,
    double dtSeconds,
    int* _Nullable primed);

void quantap_hal_io_cycle_metrics(
    double totalNanoseconds,
    double budgetNanoseconds,
    double dtSeconds,
    double* _Nonnull outUsage,
    double* _Nonnull outAlpha);

uint64_t quantap_hal_rt_log_min_interval_ns(void);

int quantap_hal_rt_log_may_emit(uint64_t nowNs, uint64_t lastNs);

QUANTAP_C_BRIDGE_END
