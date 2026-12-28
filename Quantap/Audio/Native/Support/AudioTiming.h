#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

enum {
    kTStTapIOProc = 0,
    kTStHandoff,
    kTStGrid,
    kTStHunt,
    kTStConvert,
    kTStTapRing,
    kTStDSPIn,
    kTStLift,
    kTStPEQ,
    kTStLoudness,
    kTStCrossfeed,
    kTStFIR,
    kTStLimiter,
    kTStPack,
    kTStABWrite,
    kTStEgress,
    kTStDACRender,
    kTStDevice,
    kTStCount
};

enum {
    kTThTapIO = 0,
    kTThTapPack,
    kTThDSP,
    kTThDAC,
    kTThCount
};

enum {
    kTWnOverBudget = 1 << 0,
    kTWnHeadroom = 1 << 1,
    kTWnSkip = 1 << 2,
    kTWnUnderrun = 1 << 3,
    kTWnStarve = 1 << 4,
    kTWnStale = 1 << 5
};

typedef struct QuantapTimingRow {
    int stage;
    int thread;
    double avgUs;
    double maxUs;
    double sessMaxUs;
    double avgPct;
    double maxPct;
    double sessMaxPct;
    double latMs;
    double latMinMs;
    double latMaxMs;
    int present;
    int warn;
} QuantapTimingRow;

typedef struct QuantapTimingTable {
    QuantapTimingRow rows[kTStCount];
    double threadAvgPct[kTThCount];
    double threadMaxPct[kTThCount];
    double threadSessMaxPct[kTThCount];
    /// Thread CPU per call, from the same nanoseconds as the stage rows (sum of stages per call).
    double threadAvgUs[kTThCount];
    double threadMaxUs[kTThCount];
    double threadSessMaxUs[kTThCount];
    double headroomPct[kTThCount];
    int threadPresent[kTThCount];
    /// Allowed block window for each thread (frames and period), used for Other and labels.
    int threadBlockFrames[kTThCount];
    double threadPeriodMs[kTThCount];
    double totalCorePct;
    double totalLatMs;
    double totalLatMinMs;
    double totalLatMaxMs;
    uint64_t skips;
    uint64_t underruns;
    uint64_t overBudget;
    uint64_t tapDrops;
    /// DSP input gaps: a block came more than 1.5 block periods after the last one.
    uint64_t dspInStarve;
    int warn;
    double windowAgeS;
    double tapHz;
    double dacHz;
    int multiplier;
    /// DSP block size (Source frames); `tapHz` is the Source rate.
    int blockFrames;
    int dacFrames;
    /// TAP capture to DAC output (carried stamp + FIR, limiter and device rows).
    int e2ePresent;
    double e2eMs;
    double e2eMinMs;
    double e2eMaxMs;
    double e2eSessMaxMs;
    int lineCount;
    char lines[40][100];
    char logLine[416];
    char warnLine[416];
} QuantapTimingTable;

void quantap_timing_copy_table(QuantapTimingTable* out);
/// Leftover of that thread's allowed block period. usOn is 0 when the period is unknown.
void quantap_timing_other_of_thread(
    const QuantapTimingTable* t, int thread, int* usOn, double us[3], double pct[3]);
/// Non-RT chrome tick: logs a timing line on change or new warning, plus every 30 s.
void quantap_timing_log_tick(void);

QUANTAP_EXTERN_C_END
