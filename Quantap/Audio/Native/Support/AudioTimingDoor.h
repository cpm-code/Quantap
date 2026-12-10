#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

typedef struct QuantapTimingHealthCounts {
    uint64_t tapOverloads;
    uint64_t dacOverloads;
    uint64_t renderUnderruns;
    uint64_t abnormalStops;
    uint64_t tapDrops;
} QuantapTimingHealthCounts;

void quantap_timing_copy_health(QuantapTimingHealthCounts* _Nullable out);

double quantap_timing_live_delay_ms(void);

void quantap_timing_reset_peaks(void);

const char* _Nonnull quantap_timing_stage_help(const char* _Nullable label);

int quantap_timing_copy_text(char* _Nullable dst, int cap);

enum {
    quantapTimingGridKindSection = 0,
    quantapTimingGridKindStage = 1,
    quantapTimingGridKindSummary = 2,
    quantapTimingGridKindOther = 3
};

#define QUANTAP_TIMING_GRID_COLS 9
#define QUANTAP_TIMING_GRID_ROWS 32

typedef struct QuantapTimingGridRow {
    int kind;
    /// Stage >20% of block, or thread headroom <20%.
    int warn;
    char cells[QUANTAP_TIMING_GRID_COLS][32];
} QuantapTimingGridRow;

typedef struct QuantapTimingGrid {
    int rowCount;
    char title[64];
    char headline[100];
    char caption[160];
    char coreLoad[120];
    char total[100];
    char counts[100];
    QuantapTimingGridRow rows[QUANTAP_TIMING_GRID_ROWS];
} QuantapTimingGrid;

int quantap_timing_copy_grid(QuantapTimingGrid* _Nullable out);

const char* _Nonnull quantap_timing_grid_cell(const QuantapTimingGrid* _Nullable grid, int row, int col);

const char* _Nonnull quantap_timing_grid_header(int col);

QUANTAP_EXTERN_C_END
