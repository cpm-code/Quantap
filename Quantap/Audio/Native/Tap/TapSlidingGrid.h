#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// One off-unit-dyadic sample paints Off for the rest of the IOProc; depth window commits at cadence close.
enum {
    quantapSlidingStateBuilding = 0,
    quantapSlidingStateOn = 1,
    quantapSlidingStateOff = 2
};

enum {
    quantapGridSampleUnknown = 0,
    quantapGridSampleGood = 1,
    quantapGridSampleBad = 2
};

typedef struct QuantapSlidingGrid QuantapSlidingGrid;

int quantap_grid_sample_rate_kind_float(float sample);
void quantap_grid_sample_rate_kinds_float(
    const float* _Nonnull samples,
    int count,
    int* _Nonnull kindsOut);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_sample_rate_kind_integer(float sample);
#endif

QuantapSlidingGrid* _Nullable quantap_sliding_grid_create(void);
void quantap_sliding_grid_destroy(QuantapSlidingGrid* _Nullable grid);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_sliding_grid_reset(QuantapSlidingGrid* _Nullable grid);
void quantap_sliding_grid_reset_rate(QuantapSlidingGrid* _Nullable grid);
void quantap_sliding_grid_reset_depth(QuantapSlidingGrid* _Nullable grid);
/// Zero clean-window count only (e.g. cadence lost so old clean windows cannot outlive a gap).
void quantap_sliding_grid_reset_confirm(QuantapSlidingGrid* _Nullable grid);

int quantap_sliding_grid_confirm_windows(const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_confirm_bits(const QuantapSlidingGrid* _Nullable grid);
/// 1 if the last committed window was dense clean, dense modified, or Off (0 if sparse/short/pad-only).
int quantap_sliding_grid_last_window_informative(const QuantapSlidingGrid* _Nullable grid);
#endif

void quantap_sliding_grid_set_live_rate(
    QuantapSlidingGrid* _Nullable grid,
    double liveHz);
int quantap_sliding_grid_window_frames(void);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sliding_grid_live_window_frames(const QuantapSlidingGrid* _Nullable grid);

int quantap_sliding_grid_state(const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_good_run(const QuantapSlidingGrid* _Nullable grid);

int quantap_sliding_grid_is_on(const QuantapSlidingGrid* _Nullable grid);
#endif
int quantap_sliding_grid_is_off(const QuantapSlidingGrid* _Nullable grid);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sliding_grid_is_building(const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_off_burst(const QuantapSlidingGrid* _Nullable grid);
#endif
int quantap_sliding_grid_off_burst_hard(const QuantapSlidingGrid* _Nullable grid);
float quantap_sliding_grid_off_burst_first_err(const QuantapSlidingGrid* _Nullable grid);
#if defined(__cplusplus) || !defined(__OBJC__)
float quantap_sliding_grid_off_burst_worst_err(const QuantapSlidingGrid* _Nullable grid);

void quantap_sliding_grid_begin_ioproc(
    QuantapSlidingGrid* _Nullable grid);
/// Call once per armed IOProc after `begin_ioproc` (even on cadence mismatch); `feed_float` must not duplicate it.
void quantap_sliding_grid_presented_ioproc(
    QuantapSlidingGrid* _Nullable grid);
void quantap_sliding_grid_set_ioproc_budget(
    QuantapSlidingGrid* _Nullable grid,
    int budget);
void quantap_sliding_grid_set_budget_ioproc_used(
    QuantapSlidingGrid* _Nullable grid,
    int used);
void quantap_sliding_grid_note_lock(
    QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_off_ioproc_run(
    const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_ioproc_budget(
    const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_budget_ioproc_used(
    const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_ioproc_votes_step(
    const QuantapSlidingGrid* _Nullable grid);
#endif
int quantap_sliding_grid_ioproc_first_off(
    const QuantapSlidingGrid* _Nullable grid);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Monotonic off-IOProc odometer (never reset by rate/depth resets).
uint32_t quantap_sliding_grid_off_ioproc_total(const QuantapSlidingGrid* _Nullable grid);

int quantap_sliding_grid_ioproc_saw_off_unit_dyadic(
    const QuantapSlidingGrid* _Nullable grid);
#endif

int quantap_sliding_grid_depth_pad_zeros(const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_depth_pad_considered(const QuantapSlidingGrid* _Nullable grid);
int quantap_sliding_grid_depth_material_strays(const QuantapSlidingGrid* _Nullable grid);

void quantap_sliding_grid_feed_float(
    QuantapSlidingGrid* _Nullable grid,
    const float* _Nullable left,
    int leftStride,
    const float* _Nullable right,
    int rightStride,
    int frames,
    int cadenceGood);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_sliding_grid_feed_float_scalar(
    QuantapSlidingGrid* _Nullable grid,
    const float* _Nullable left,
    int leftStride,
    const float* _Nullable right,
    int rightStride,
    int frames,
    int cadenceGood);
#endif

void quantap_sliding_grid_feed_integer(
    QuantapSlidingGrid* _Nullable grid,
    const float* _Nullable left,
    int leftStride,
    const float* _Nullable right,
    int rightStride,
    int frames,
    int cadenceGood);

#if defined(__cplusplus) || !defined(__OBJC__)
const char* _Nonnull quantap_sliding_grid_probe_token(const QuantapSlidingGrid* _Nullable grid);

int quantap_sliding_grid_depth_grid_bits(
    int padZeros,
    int padConsidered,
    int materialStrays,
    int depthConsidered,
    int windowFrames);
#endif

void quantap_sliding_grid_commit_depth_window(QuantapSlidingGrid* _Nullable grid);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sliding_grid_depth_bits_folded(const QuantapSlidingGrid* _Nullable grid);
#endif

typedef struct QuantapSlidingGridHuntSnapshot {
    int slidingOn;
    int slidingOff;
    int slidingBuilding;
    int slidingGoodRun;
    int depthPadZeros;
    int depthConsidered;
    int depthMaterialStrays;
    int depthFoldedBits;
    int offBurst;
    int ioprocBudget;
    int ioprocBadCount;
    int ioprocOffSame16;
    int ioprocOffMaterial;
    int ioprocFirstOff;
    int offBurstHard;
    float offBurstFirstErr;
    float offBurstWorstErr;
    int confirmWindows;
    int confirmBits;
    int lastWindowInformative;
    uint64_t ioprocSeq;
} QuantapSlidingGridHuntSnapshot;

void quantap_sliding_grid_snapshot_hunt(
    const QuantapSlidingGrid* _Nullable grid,
    QuantapSlidingGridHuntSnapshot* _Nonnull out);

typedef struct QuantapIOProcBlockVerdict {
    uint32_t dyOff;
    uint32_t dyGood;
    uint32_t depthConsidered;
    uint32_t padZeros;
    uint32_t materialStrays;
} QuantapIOProcBlockVerdict;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_sliding_grid_feed_ioproc_block(
    QuantapSlidingGrid* _Nullable grid,
    const float* _Nonnull samples,
    int count,
    int cadenceGood,
    QuantapIOProcBlockVerdict* _Nullable verdictOut);

void quantap_sliding_grid_feed_ioproc_block_scalar(
    QuantapSlidingGrid* _Nullable grid,
    const float* _Nonnull samples,
    int count,
    int cadenceGood,
    QuantapIOProcBlockVerdict* _Nullable verdictOut);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}

struct IOProcBlockVerdict {
    uint32_t dyOff = 0;
    uint32_t dyGood = 0;
    uint32_t depthConsidered = 0;
    uint32_t padZeros = 0;
    uint32_t materialStrays = 0;
};

#endif
