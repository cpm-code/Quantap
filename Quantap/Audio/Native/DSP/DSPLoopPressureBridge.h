#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dsp_loop_pressure_usage_floor(void);
uint64_t quantap_dsp_loop_pressure_settle_blocks(void);
double quantap_dsp_loop_pressure_overflow_window(void);

int quantap_dsp_loop_pressure_load_pressed(double usage, uint64_t blocks);
#endif

int quantap_dsp_loop_pressure_tap_in_pressed(
    uint64_t blocks,
    uint64_t overflowDrops,
    int hasLastOverflowAge,
    double lastOverflowAge,
    double inputSeconds,
    double inputCapSeconds);

int quantap_dsp_loop_pressure_is_pressed(
    double usage,
    uint64_t blocks,
    uint64_t overflowDrops,
    int hasLastOverflowAge,
    double lastOverflowAge,
    double inputSeconds,
    double inputCapSeconds);

double quantap_dsp_loop_load_warn_fire_at(void);
#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dsp_loop_load_warn_clear_at(void);
uint64_t quantap_dsp_loop_load_warn_min_blocks(void);
#endif

double quantap_dsp_loop_load_warn_live_usage(
    uint64_t totalNs,
    uint64_t holdNs,
    double budgetNs);

void quantap_dsp_loop_load_warn_next_state(
    double usageEMA,
    uint64_t blocks,
    int warned,
    int* out_fire,
    int* out_warned);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dsp_loop_starve_budget_slack(void);
int quantap_dsp_loop_starve_is_gap(uint64_t waitedNs, double budgetNs, int hadBlock);

int quantap_dsp_loop_starve_note(
    uint64_t nowNs,
    uint64_t fedNs,
    uint64_t notedNs,
    double budgetNs,
    uint64_t* _Nullable outNotedNs);
#endif

QUANTAP_C_BRIDGE_END
