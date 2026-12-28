#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `GridHuntOrderPreset` CaseIterable order.
enum {
    quantapGridHuntOrderProduction = 0,
    quantapGridHuntOrderHiResFirst = 1,
    quantapGridHuntOrderHiResLadder = 2,
    quantapGridHuntOrderDescending = 3,
    quantapGridHuntOrderCustom = 4
};

void quantap_grid_hunt_order_preset_title(int32_t code, char* buf, int32_t cap);
void quantap_grid_hunt_order_preset_help(int32_t code, char* buf, int32_t cap);

/// Writes canonical Hz for a fixed preset. Returns count, or 0 for custom.
int32_t quantap_grid_hunt_order_preset_rates(int32_t code, double* out, int32_t cap);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_mix_hop_snapped_hz(double hz, double* outHz);
int quantap_mix_hop_rate_key(double hz, int32_t* outKey);

uint64_t quantap_mix_hop_target_word(double hz);
int quantap_mix_set_lag_delta_ms(uint64_t earlierNs, uint64_t laterNs, int32_t* outMs);
#endif

QUANTAP_C_BRIDGE_END
