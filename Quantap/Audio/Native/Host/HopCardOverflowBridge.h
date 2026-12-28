#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef enum QuantapHopCardSlot {
    quantapHopCardSlotMusic = 0,
    quantapHopCardSlotTap = 1,
    quantapHopCardSlotDSP = 2,
    quantapHopCardSlotHTTPTx = 3,
    quantapHopCardSlotHTTPRx = 4,
    quantapHopCardSlotDAC = 5,
    quantapHopCardSlotCount = 6
} QuantapHopCardSlot;

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_hop_card_slice_width(void);
double quantap_hop_card_min_expanded_width(void);
double quantap_hop_card_outer_spacing(void);
double quantap_hop_card_group_spacing(void);
#endif
double quantap_hop_card_group_weight(int shown, int collapsed);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Hide-first order: HTTP Rx, HTTP Tx, DSP, Tap, DAC, Music. Lower is hidden first.
int quantap_hop_card_overflow_priority(int slot);
#endif

/// Same split as `StageCardRowLayout.columnWidths`; returns 0 if count is 0 or pointers missing.
int quantap_stage_card_row_column_widths(
    double totalWidth,
    double spacing,
    const double* _Nullable weights,
    const double* _Nullable hugIdeals,
    int count,
    double* _Nullable outWidths);

/// Mask bits use `(1 << slot)`; user-collapsed bits are never set; overflow-hidden cards leave the row.
int32_t quantap_hop_card_overflow_hide_mask(
    double totalWidth,
    int32_t presentMask,
    int32_t userCollapsedMask,
    double musicHugWidth);

QUANTAP_C_BRIDGE_END
