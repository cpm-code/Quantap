#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapSpectrumUsagePlan {
    double sampleRate;
    int fftSize;
    int hopFrames;
    int live;
} QuantapSpectrumUsagePlan;

/// Flat hopGates in/out: the host gathers engine peeks, rates, lasts, and FIR peak; overlay, plan, ready, cursor, and stride tables live here.
typedef struct QuantapSpectrumHopGatesIn {
    int dspOn;
    int toneWanted;
    int sessionMultiplier;
    int peakIndex;
    int limiterTapFrames;
    uint64_t tapPeek;
    uint64_t dspPeek;
    uint64_t bPeek;
    uint64_t holdPeek;
    uint64_t tonePeek;
    uint64_t shapedPeek;
    double tapFeedRate;
    double dspRate;
    double shapedRate;
    double compareRate;
    double toneRate;
    double holdFeedRate;
    uint64_t lastTapSeq;
    uint64_t lastDSPSeq;
    uint64_t lastShapedSeq;
    uint64_t lastDSPBSeq;
    uint64_t lastHoldSeq;
    uint64_t lastToneSeq;
} QuantapSpectrumHopGatesIn;

typedef struct QuantapSpectrumHopGatesOut {
    QuantapSpectrumUsagePlan tapPlan;
    QuantapSpectrumUsagePlan dspPlan;
    QuantapSpectrumUsagePlan comparePlan;
    QuantapSpectrumUsagePlan holdPlan;
    QuantapSpectrumUsagePlan tonePlan;
    QuantapSpectrumUsagePlan shapedPlan;
    int multiplier;
    int dspHop;
    int tapPhase;
    int tapDelayFrames;
    int alignUsesHold;
    int hasDSPCursor;
    int hasShapedCursor;
    int hasCompareCursor;
    uint64_t dspCursor;
    uint64_t shapedCursor;
    uint64_t compareCursor;
    int tapReady;
    int dspReady;
    int bReady;
    int holdReady;
    int toneReady;
    int shapedReady;
    int anyReady;
} QuantapSpectrumHopGatesOut;

double quantap_spectrum_usage_target_bin_hz(void);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Hold-ring ZOH rate: tap rate times the lrebin stride (minimum multiplier 1).
double quantap_spectrum_hold_zoh_rate(double tapRate, int multiplier);
#endif

QuantapSpectrumUsagePlan quantap_spectrum_usage_resolve(double sampleRate);

int quantap_spectrum_usage_nearest_fft(double sampleRate);

/// First strictly smaller distance wins (ties keep earlier); empty/non-finite → 2048.
int quantap_spectrum_usage_choose_nearest(
    const int* sizes, const double* distances, int count);

int quantap_spectrum_usage_hop_frames(int fftSize, double sampleRate);

QuantapSpectrumUsagePlan quantap_spectrum_usage_matching_dsp(
    QuantapSpectrumUsagePlan tap, QuantapSpectrumUsagePlan dsp);

QuantapSpectrumUsagePlan quantap_spectrum_usage_shorter(
    QuantapSpectrumUsagePlan a, QuantapSpectrumUsagePlan b);

int quantap_spectrum_lrebin_max_stride(void);

int quantap_spectrum_lrebin_feed_frames(void);

int quantap_spectrum_lrebin_stride(int multiplier);

int quantap_spectrum_lrebin_stride_rates(
    double pipeRate, double tapRate, int multiplier);

int quantap_spectrum_lrebin_source_frames(int tapFFT, int stride);

int quantap_spectrum_lrebin_tap_phase(int peakIndex, int stride);

int quantap_spectrum_lrebin_tap_delay_frames(
    int peakIndex, int stride, int queuedTapFrames);

uint64_t quantap_spectrum_lrebin_source_hold_end(
    uint64_t musicEnd, int tapDelayFrames);

uint64_t quantap_spectrum_lrebin_hold_end(
    uint64_t pipeCursor, int stride, int tapDelayFrames);

uint64_t quantap_spectrum_lrebin_output_music_end(
    uint64_t tapFrames, int tapDelayFrames);

uint64_t quantap_spectrum_lrebin_hold_end_matching_pipe_lag(
    uint64_t holdHead,
    uint64_t pipeHead,
    uint64_t pipeEnd,
    int stride,
    int tapDelayFrames);

uint64_t quantap_spectrum_lrebin_music_end_for_pipe(
    uint64_t pipeCursor, int stride, uint64_t stamped);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_hop_gates_decide(
    const QuantapSpectrumHopGatesIn* in,
    QuantapSpectrumHopGatesOut* out);
#endif

int quantap_spectrum_plot_should_paint(int panelExpanded, int windowVisible);
int quantap_spectrum_plot_link_paused(int appHidden, int allowsPaint, int anyPlotVisible);
int quantap_spectrum_plot_should_redraw_on_unpause(int wasPaused, int paused);
int quantap_spectrum_plot_defers_chrome_reveal_after_present(int metalTraces);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_spectrum_plot_same_rate(double painted, double chrome);
#endif
int quantap_spectrum_plot_background_needs_redraw(
    int paintedDSPLive,
    double paintedTapNyquist,
    double paintedOverlayNyquist,
    int paintedSourceOutBits,
    int chromeDSPLive,
    double chromeTapNyquist,
    double chromeOverlayNyquist,
    int chromeSourceOutBits);
/// `choice` 0 follows the screen up to `fftHertz`. 30, 60, and 120 are fixed rates.
float quantap_spectrum_plot_preferred_frame_hertz(int screenMaximum, double fftHertz, int choice);
int quantap_spectrum_plot_needs_layout_paint(
    double boundsWidth, double boundsHeight,
    double paintedWidth, double paintedHeight,
    double plotWidth, double plotHeight, double minPlotExtent);

/// Apply when plot extent is usable, scale is finite/ordered, and (no previous or snapshot differs).
int quantap_spectrum_bitfloor_overlay_should_apply(
    double plotWidth, double plotHeight,
    double floorDb, double ceilDb,
    double minPlotExtent,
    int hasPrevious,
    double prevPlotX, double prevPlotY, double prevPlotWidth, double prevPlotHeight,
    double prevFloorDb, double prevCeilDb, int prevGridBits, double prevRecordingFloorDb,
    double nextPlotX, double nextPlotY, double nextPlotWidth, double nextPlotHeight,
    double nextFloorDb, double nextCeilDb, int nextGridBits, double nextRecordingFloorDb);

/// `plotFloorKind`: auto or dbfs110 (others → −110); non-dBFS returns `meteringFloorDb`.
double quantap_spectrum_plot_floor_resolved(
    int plotFloorKind,
    int meteringIsDBFS,
    double meteringFloorDb,
    int gridBits);

/// Exact −20·log₁₀(2^bits) with Source Out clamp (≤16 → 16, else 24).
double quantap_spectrum_bit_floor_exact_level_db(int bits);

/// 20·log₁₀(2). The per-bit slope of the legend, not a clamped mark.
double quantap_spectrum_bit_floor_db_per_bit(void);

/// Unclamped −20·log₁₀(2^bits) via log10(pow(2, n)). `bits` below 1 uses 1.
double quantap_spectrum_bit_floor_legend_level_db(int bits);

/// Pitch name for a positive Hz, or an em dash when the tone is not a MIDI note.
void quantap_spectrum_note_label(double hz, char* _Nonnull out, int cap);
/// Compact Hz readout ("1k", "1.5k", "200", "20.0"), or an em dash.
void quantap_spectrum_hz_label(double hz, char* _Nonnull out, int cap);
/// Meter dB text. Non-finite or ≤ −120 becomes −∞. `digits` is the fraction width.
void quantap_spectrum_db_label(double db, int digits, char* _Nonnull out, int cap);
/// Axis dB text. Bit marks stay two decimals; integers drop the fraction. Non-finite is an em dash.
void quantap_spectrum_plot_axis_db_label(double db, char* _Nonnull out, int cap);

/// 1 when `db` is non-finite or within `nearFloorMarginDb` of silence or the grid exclude.
int quantap_spectrum_recording_floor_is_slam(
    double db, double gridExcludeDb, double silenceFloorDb, double nearFloorMarginDb);

/// Filter floor-slam bins, ascending percentile. 1 + `*outLevelDb` when content remains.
int quantap_spectrum_recording_floor_level_db(
    const float* _Nullable bins,
    int count,
    double gridExcludeDb,
    double silenceFloorDb,
    double nearFloorMarginDb,
    double percentile,
    double* _Nullable outLevelDb);

/// Nearest integer bit depth on the −20·log₁₀(2) grid, or 0 when non-finite / out of range.
int quantap_spectrum_recording_floor_aligned_bit_depth(double levelDb, int* _Nullable outBits);

/// IOProc-aligned rolling window (`54 × 4096 / sampleRate`; 44.1 kHz floor).
double quantap_spectrum_recording_floor_window_seconds(double sampleRate);

/// Grid slam exclude level for Res. (16/24 bit marks; idle → −∞).
double quantap_spectrum_recording_floor_exclude_grid_db(int gridBits);

/// Snapped paint level or −∞ when residual is not meaningful.
double quantap_spectrum_recording_floor_display_level_db(double levelDb, int gridBits);

/// 1 when an aligned depth should show as a residual under this grid.
int quantap_spectrum_recording_floor_is_meaningful(double levelDb, int gridBits);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Unclamped −20·log₁₀(2^bits). `bits` below 1 uses 1. Not the 16/24 Source Out clamp.
double quantap_spectrum_recording_floor_exact_level_db(int bits);
#endif

/// `exact` rounded to 0.01 dB.
double quantap_spectrum_recording_floor_rounded_level_db(int bits);

/// 1 when the aligned residual sits in [floor, ceiling).
int quantap_spectrum_recording_floor_shows(double levelDb, double floor, double ceiling);

int quantap_spectrum_fft_fanout_plan(int readyHops);

int quantap_spectrum_display_should_collapse_to_mix(
    double hzPerPixel, double mixBinHz, double mixNyquist, double fMax);

int quantap_spectrum_display_should_share_mix_passband(
    double hzPerPixel, double mixBinHz, double mixNyquist, double fMin, double fMax);

/// Linear dB between bins; out-of-range/empty/below PCM floor → −∞ (`sampleRate` allows +∞).
double quantap_spectrum_interpolate_db(
    double hz,
    const float* _Nullable bins,
    int count,
    double sampleRate,
    int fftSize);

/// 0: keep source, 1: retarget rate/FFT only, 2: wrote `refFFT/2+1` bins into `out`/`outSec` (−∞ past Nyquist).
int quantap_spectrum_hz_align(
    const float* _Nullable src,
    int srcCount,
    const float* _Nullable srcSec,
    int srcSecCount,
    double srcRate,
    int srcFFT,
    int refCount,
    double refRate,
    int refFFT,
    float* _Nullable out,
    int outCap,
    float* _Nullable outSec,
    int outSecCap,
    int* _Nullable outCount,
    int* _Nullable outSecCount);

/// Paste Mix bins onto `lane` below Mix Nyquist (returns 1 if written); secondary copied only if both exist.
int quantap_spectrum_passband_mix_shared(
    float* _Nullable lane,
    int laneCount,
    float* _Nullable laneSec,
    int laneSecCount,
    double laneRate,
    int laneFFT,
    const float* _Nullable mix,
    int mixCount,
    const float* _Nullable mixSec,
    int mixSecCount,
    double mixRate,
    int mixFFT);

/// Flat magnitude → tilted dB using a scratch FFT kernel (no persistent trio).
int quantap_spectrum_paint_flat_magnitude_db(
    const double* _Nullable magnitude,
    int binCount,
    double sampleRate,
    int fftSize,
    double slopeDbPerOctave,
    double floorDb,
    float* _Nullable outDb,
    int outCap);

QUANTAP_C_BRIDGE_END
