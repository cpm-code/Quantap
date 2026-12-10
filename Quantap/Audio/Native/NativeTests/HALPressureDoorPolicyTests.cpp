#include "DSPLoopPressureDoor.h"
#include "HALPressureDoor.h"
#include "LivePipelineDoor.h"
#include "NativeTestAssert.hpp"

#include <array>
#include <cmath>

namespace {
struct PressedRow {
    double usage;
    uint64_t callbacks;
    int overload;
    int startup;
    double overloadSec;
    int expect;
};

constexpr std::array kPressedRows{
    PressedRow{0.9, 3, 4, 1, 0.1, 0},
    PressedRow{0.2, 80, 1, 1, 0.2, 0},
    PressedRow{0.2, 80, 2, 1, 0.2, 1},
    PressedRow{0.7, 80, 0, 0, 0.0, 1},
    PressedRow{0.2, 80, 5, 1, 8.0, 0},
    PressedRow{0.9, 15, 8, 1, 0.1, 0},
    PressedRow{0.55, 16, 0, 0, 0.0, 1},
    PressedRow{0.54, 80, 2, 0, 0.0, 0},
    PressedRow{0.2, 80, 2, 1, 2.0, 0},
    PressedRow{0.2, 80, 2, 1, 1.999, 1},
};

struct EmaRow {
    double prior;
    double sample;
    double expect;
};

constexpr std::array kEmaRows{
    EmaRow{0.0, 0.10, 0.10},
    EmaRow{0.0, 0.0, 0.0},
    EmaRow{0.0, 2.60, 0.35},
    EmaRow{0.0, 0.35, 0.35},
    EmaRow{0.0, -1.0, -1.0},
    EmaRow{0.20, 0.40, 0.20 * 0.85 + 0.40 * 0.15},
};

struct BudgetRateRow {
    double in;
    double expect;
};

constexpr std::array kBudgetRows{
    BudgetRateRow{kPCMRate44100, kPCMRate44100},
    BudgetRateRow{kPCMRate48000, kPCMRate48000},
    BudgetRateRow{44099.0, kPCMRate48000},
    BudgetRateRow{0.0, kPCMRate48000},
    BudgetRateRow{-1.0, kPCMRate48000},
    BudgetRateRow{-INFINITY, kPCMRate48000},
    BudgetRateRow{NAN, kPCMRate48000},
};

struct WarnLatchRow {
    double usage;
    uint64_t callbacks;
    int priorWarned;
    int expectFire;
    int expectWarned;
};

constexpr std::array kWarnLatchRows{
    WarnLatchRow{0.70, 15, 0, 0, 0},
    WarnLatchRow{0.70, 16, 0, 1, 1},
    WarnLatchRow{0.70, 17, 1, 0, 1},
    WarnLatchRow{0.40, 18, 1, 0, 0},
    WarnLatchRow{0.70, 19, 0, 1, 1},
    WarnLatchRow{0.44, 20, 1, 0, 0},
};

void testConstants() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_pressure_usage_floor(), 0.55);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pressure_quiet_callbacks(), (uint64_t)16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pressure_tap_overload_count(), 2);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_pressure_overload_window(), 2.0);
}

// Mirrors CaptureTCCStartupSkipCycleIsNotHALPressureTests rows.
void testIsPressedStartupSkipAndUsageOverload() {
    for (const auto& row : kPressedRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_hal_pressure_is_pressed(
                row.usage, row.callbacks, row.overload, row.startup, row.overloadSec),
            row.expect);
    }
}

void testIOLoadWarnConstants() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_fire_at(), 0.70);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_clear_at(), 0.45);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_io_load_warn_min_callbacks(), (uint64_t)16);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_cold_start_cap(), 0.35);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_ema_keep(), 0.85);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_ema_blend(), 0.15);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_io_load_warn_min_callbacks(), quantap_hal_pressure_quiet_callbacks());
}

// Mirrors HALHealthLabelTests rows (cold start + blend).
void testNextEMAColdStartAndBlend() {
    for (const auto& row : kEmaRows) {
        QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_next_ema(row.prior, row.sample), row.expect);
    }
    QUANTAP_NATIVE_EXPECT(
        quantap_hal_io_load_warn_next_ema(0.0, -INFINITY) == -INFINITY);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_load_warn_next_ema(0.0, INFINITY), 0.35);
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_hal_io_load_warn_next_ema(0.0, NAN)));
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_hal_io_load_warn_next_ema(0.20, NAN)));
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_hal_io_load_warn_next_ema(NAN, 0.20)));
}

// Mirrors HALHealthLabelTests latch rows.
void testNextWarnStateLatch() {
    int fire = 0;
    int warned = 0;
    for (const auto& row : kWarnLatchRows) {
        quantap_hal_io_load_warn_next_state(row.usage, row.callbacks, row.priorWarned, &fire, &warned);
        QUANTAP_NATIVE_EXPECT_EQ(fire, row.expectFire);
        QUANTAP_NATIVE_EXPECT_EQ(warned, row.expectWarned);
    }
}

void testIOBudgetSampleRate() {
    for (const auto& row : kBudgetRows) {
        QUANTAP_NATIVE_EXPECT_DBL(quantap_hal_io_budget_sample_rate(row.in), row.expect);
    }
    QUANTAP_NATIVE_EXPECT(quantap_hal_io_budget_sample_rate(INFINITY) == INFINITY);
}

struct LoopPressedRow {
    double usage;
    uint64_t blocks;
    int overload;
    int startup;
    double overloadSec;
    double stageCap;
    double window;
    int expect;
};

constexpr std::array kLoopPressedRows{
    LoopPressedRow{1.2, 3, 4, 1, 0.1, 1.9, 2.0, 0},
    LoopPressedRow{0.2, 20, 1, 1, 0.2, 0.1, 2.0, 1},
    LoopPressedRow{0.45, 40, 54, 1, 8.0, 0.1, 8.0, 0},
    LoopPressedRow{0.9, 20, 0, 0, 0.0, 0.1, 2.0, 1},
    LoopPressedRow{0.2, 20, 0, 0, 0.0, 1.4, 2.0, 1},
    LoopPressedRow{0.4, 40, 0, 0, 0.0, 0.2, 2.0, 0},
};

struct LoopWarnLatchRow {
    double usage;
    uint64_t blocks;
    int priorWarned;
    int expectFire;
    int expectWarned;
};

constexpr std::array kLoopWarnLatchRows{
    LoopWarnLatchRow{0.45, 20, 0, 0, 0},
    LoopWarnLatchRow{0.90, 3, 0, 0, 0},
    LoopWarnLatchRow{0.90, 20, 0, 1, 1},
    LoopWarnLatchRow{0.90, 21, 1, 0, 1},
    LoopWarnLatchRow{0.40, 22, 1, 0, 0},
    LoopWarnLatchRow{0.90, 23, 0, 1, 1},
};

void testPressureConstants() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_loop_pressure_usage_floor(), 0.85);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_pressure_settle_blocks(), (uint64_t)8);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_loop_pressure_overflow_window(), 2.0);
}

// Mirrors DSPParametricEQGraphicFFTests.testLoopPressureIgnoresStartupThenFlagsOverflow.
void testIsPressedStartupOverflowAndCap() {
    for (const auto& row : kLoopPressedRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dsp_loop_pressure_is_pressed(
                row.usage,
                row.blocks,
                row.overload,
                row.startup,
                row.overloadSec,
                row.stageCap,
                row.window),
            row.expect);
    }
}

void testLoadPressedOnly() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_pressure_load_pressed(0.84, 20), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_pressure_load_pressed(0.85, 7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_pressure_load_pressed(0.85, 8), 1);
}

void testLoadWarnConstantsAndLiveUsage() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_loop_load_warn_fire_at(), 0.85);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_loop_load_warn_clear_at(), 0.55);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_load_warn_min_blocks(), (uint64_t)8);

    const double budget = 1000.0;
    const uint64_t liveNs = 400;
    const uint64_t holdNs = 600;
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_dsp_loop_load_warn_live_usage(liveNs + holdNs, holdNs, budget), 0.40, 0.02);
}

// Mirrors testLoopLoadWarnIgnoresHoldSpikeAndLatchesOnEMA rows.
void testLoopNextWarnStateLatch() {
    int fire = 0;
    int warned = 0;
    for (const auto& row : kLoopWarnLatchRows) {
        quantap_dsp_loop_load_warn_next_state(row.usage, row.blocks, row.priorWarned, &fire, &warned);
        QUANTAP_NATIVE_EXPECT_EQ(fire, row.expectFire);
        QUANTAP_NATIVE_EXPECT_EQ(warned, row.expectWarned);
    }
}

void testStageEMAUsageCapAndRTLogGate() {
    QUANTAP_NATIVE_EXPECT(quantap_hal_stage_ema_seconds() == 2.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_io_usage_cap() == 8.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_io_usage_clamped(3.0) == 3.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_io_usage_clamped(9.0) == 8.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_io_usage_clamped(-1.0) == 0.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_stage_ema_alpha(1.0) == 0.5);
    QUANTAP_NATIVE_EXPECT(quantap_hal_stage_ema_alpha(4.0) == 1.0);
    double usage = -1, alpha = -1;
    quantap_hal_io_cycle_metrics(4e9, 1e9, 1.0, &usage, &alpha);
    QUANTAP_NATIVE_EXPECT(usage == 4.0);
    QUANTAP_NATIVE_EXPECT(alpha == 0.5);
    quantap_hal_io_cycle_metrics(20e9, 1e9, 4.0, &usage, &alpha);
    QUANTAP_NATIVE_EXPECT(usage == 8.0);
    QUANTAP_NATIVE_EXPECT(alpha == 1.0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rt_log_min_interval_ns() == 750000000ull);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rt_log_may_emit(100, 0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rt_log_may_emit(750000001ull, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rt_log_may_emit(100, 1) == 0);
}

void testStageEMABank() {
    double values[2] = {9.0, 9.0};
    const double first[2] = {1.0, 2.0};
    int primed = 0;
    quantap_stage_ema_bank(values, first, 2, 0.2, &primed);
    QUANTAP_NATIVE_EXPECT_EQ(primed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(values[0], 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(values[1], 2.0);
    const double next[2] = {3.0, 4.0};
    quantap_stage_ema_bank(values, next, 2, 4.0, &primed);
    QUANTAP_NATIVE_EXPECT_EQ(values[0], 3.0);
    QUANTAP_NATIVE_EXPECT_EQ(values[1], 4.0);
    quantap_stage_ema_bank(nullptr, next, 2, 0.2, &primed);
    quantap_stage_ema_bank(values, next, 0, 0.2, &primed);
}

void testStarveIsGap() {
    QUANTAP_NATIVE_EXPECT(quantap_dsp_loop_starve_budget_slack() == 1.5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(100, 100.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(100, 0.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(100, 100.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(151, 100.0, 1), 1);
    const double budget = quantap_live_pipeline_block_budget_ns(kPCMRate44100, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(2000000ULL, budget, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_is_gap(50000000ULL, budget, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_loop_starve_is_gap(10000000000ULL, budget, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_loop_starve_is_gap(200000000ULL, budget, 1), 1);
}

void testStarveNoteCountsLateBlocksOncePerPeriod() {
    const double budget = 100000000.0;
    uint64_t noted = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(1000, 0, 0, budget, &noted), 0);
    QUANTAP_NATIVE_EXPECT_EQ(noted, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(budget, 1, 0, budget, &noted), 0);
    QUANTAP_NATIVE_EXPECT_EQ(noted, 0ull);
    const uint64_t late = 1 + (uint64_t)(budget * 1.6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(late, 1, 0, budget, &noted), 1);
    QUANTAP_NATIVE_EXPECT_EQ(noted, late);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(late + 2000000ULL, 1, noted, budget, &noted), 0);
    QUANTAP_NATIVE_EXPECT_EQ(noted, late);
    const uint64_t again = late + (uint64_t)budget;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(again, 1, noted, budget, &noted), 1);
    QUANTAP_NATIVE_EXPECT_EQ(noted, again);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(again, again, 0, budget, &noted), 0);
    QUANTAP_NATIVE_EXPECT_EQ(noted, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_starve_note(again, 1, 0, 0.0, nullptr), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HALPressureDoorPolicyTests) {
    testConstants();
    testIsPressedStartupSkipAndUsageOverload();
    testIOLoadWarnConstants();
    testNextEMAColdStartAndBlend();
    testNextWarnStateLatch();
    testLoopNextWarnStateLatch();
    testIOBudgetSampleRate();
    testStageEMAUsageCapAndRTLogGate();
    testStageEMABank();
    testPressureConstants();
    testIsPressedStartupOverflowAndCap();
    testLoadPressedOnly();
    testLoadWarnConstantsAndLiveUsage();
    testStarveIsGap();
    testStarveNoteCountsLateBlocksOncePerPeriod();
}
