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

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_hal_stage_ema_seconds(void);

double quantap_hal_io_usage_cap(void);

double quantap_hal_io_usage_clamped(double raw);

double quantap_hal_stage_ema_alpha(double dt);
#endif

void quantap_stage_ema_bank(
    double* _Nullable values,
    const double* _Nullable samples,
    int count,
    double dtSeconds,
    int* _Nullable primed);

#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_hal_rt_log_min_interval_ns(void);
#endif

QUANTAP_C_BRIDGE_END
