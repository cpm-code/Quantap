#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Direct-form I via `vDSP_deq22D` (float64): coeffs `nSections*5` (b0,b1,b2,a1,a2), state `nSections*4` (x[-2],x[-1],y[-2],y[-1]).
void quantap_dsp_tone_eq_process_sos(
    const double* _Nonnull coeffs,
    int nSections,
    double* _Nonnull stateL,
    double* _Nonnull stateR,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Playback runs right channel on feeder from `quantap_dsp_tone_eq_sos_prepare`; falls back to caller if missing/busy/aliased.
void quantap_dsp_tone_eq_process_sos_overlap(
    const double* _Nonnull coeffs,
    int nSections,
    double* _Nonnull stateL,
    double* _Nonnull stateR,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

/// Start parametric EQ feeder (called by stage build, not process).
void quantap_dsp_tone_eq_sos_prepare(void);
#endif

/// Circular FIR reference for goldens (`histL`/`histR` length `taps`, `write` next slot).
void quantap_dsp_tone_eq_process_graphic_scalar(
    const double* _Nonnull ir,
    int taps,
    double* _Nonnull histL,
    double* _Nonnull histR,
    int* _Nonnull write,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

/// `vDSP_convD` GraphicEQ: `hist` holds `taps-1` samples, `work` is `taps-1+frames` (+`frames` if `taps > quantap_tone_graphic_tap_count`); `hist`/`work` may be NULL when `taps == 1`.
void quantap_dsp_tone_eq_process_graphic(
    const double* _Nonnull ir,
    int taps,
    double* _Nullable hist,
    double* _Nullable work,
    double* _Nonnull x,
    int frames);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Playback runs right channel on feeder from `quantap_dsp_tone_eq_graphic_prepare`; falls back to caller if missing/busy/aliased.
void quantap_dsp_tone_eq_process_graphic_overlap(
    const double* _Nonnull irL,
    const double* _Nonnull irR,
    int taps,
    double* _Nullable histL,
    double* _Nullable histR,
    double* _Nullable workL,
    double* _Nullable workR,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

/// Start time-domain graphic feeder (called by stage build, not process).
void quantap_dsp_tone_eq_graphic_prepare(void);
#endif

/// Stereo FFT overlap-add GraphicEQ (float64) with per-channel scratch and `taps-1` carried tail.
typedef struct QuantapDSPToneGraphicFFT QuantapDSPToneGraphicFFT;

/// `taps >= 1`, `blockFrames >= 1`; returns NULL on bad args or allocation failure.
QuantapDSPToneGraphicFFT* _Nullable quantap_dsp_tone_graphic_fft_create(
    const double* _Nonnull ir,
    int taps,
    int blockFrames);

void quantap_dsp_tone_graphic_fft_destroy(QuantapDSPToneGraphicFFT* _Nullable graphic);

/// Reload kernel with same tap count (tails untouched); returns 0 if `taps` differs.
int quantap_dsp_tone_graphic_fft_load(
    QuantapDSPToneGraphicFFT* _Nullable graphic,
    const double* _Nonnull ir,
    int taps);

void quantap_dsp_tone_graphic_fft_reset(QuantapDSPToneGraphicFFT* _Nullable graphic);

void quantap_dsp_tone_graphic_fft_process(
    QuantapDSPToneGraphicFFT* _Nullable graphic,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Both channels on caller (no feeder, no wait).
void quantap_dsp_tone_graphic_fft_process_on_caller(
    QuantapDSPToneGraphicFFT* _Nullable graphic,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

/// Uses left-channel tail only.
void quantap_dsp_tone_graphic_fft_process_mono(
    QuantapDSPToneGraphicFFT* _Nullable graphic,
    double* _Nonnull samples,
    int frames);

/// Runs two independent convolvers in parallel (falls back to caller if worker missing).
void quantap_dsp_tone_graphic_fft_process_pair(
    QuantapDSPToneGraphicFFT* _Nullable leftEngine,
    QuantapDSPToneGraphicFFT* _Nullable rightEngine,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);
#endif

int quantap_dsp_tone_graphic_fft_taps(const QuantapDSPToneGraphicFFT* _Nullable graphic);
int quantap_dsp_tone_graphic_fft_block_frames(const QuantapDSPToneGraphicFFT* _Nullable graphic);
int quantap_dsp_tone_graphic_fft_size(const QuantapDSPToneGraphicFFT* _Nullable graphic);

/// a0-normalized biquad.
typedef struct QuantapToneSOSCoeff {
    double b0;
    double b1;
    double b2;
    double a1;
    double a2;
} QuantapToneSOSCoeff;

/// kind: 0 peak, 1 low shelf, 2 high shelf, 3 low cut, 4 high cut, 5 notch, 6 band-pass, 7 band-stop.
/// topology: 0 cookbook, 1 analog-matched. Returns 1 if band shapes, 0 otherwise.
int quantap_tone_sos_make(
    int kind,
    int topology,
    int enabled,
    double frequency,
    double gainDb,
    double q,
    double sampleRate,
    QuantapToneSOSCoeff* _Nonnull out);

int quantap_tone_sos_make_first_order(
    int kind,
    int enabled,
    double frequency,
    double sampleRate,
    QuantapToneSOSCoeff* _Nullable out);

double quantap_tone_sos_coeff_magnitude(
    const QuantapToneSOSCoeff* _Nonnull sos,
    double frequency,
    double sampleRate);

double quantap_tone_fir_magnitude_db(
    const double* _Nullable ir,
    int taps,
    double frequency,
    double sampleRate,
    double trimGain);

typedef struct QuantapToneDesignClass {
    int32_t bypass;
    char kind[32];
} QuantapToneDesignClass;

/// Flat trim writes kind "bypass" with bypass 0.
void quantap_tone_design_classify(
    int32_t shaping,
    int32_t usesConvolution,
    int32_t usesGraphic,
    int32_t irCount,
    int32_t sectionCount,
    double trimGain,
    QuantapToneDesignClass* _Nullable out);

double quantap_tone_design_magnitude_db(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double frequency,
    double sampleRate,
    double trimGain,
    const double* _Nullable ir,
    int nTaps,
    const double* _Nullable graphicHz,
    const double* _Nullable graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* _Nullable sections,
    int nSections);

double quantap_tone_q_from_bandwidth_octaves(double bandwidthOctaves);

double quantap_dsp_tone_q_min(void);
double quantap_dsp_tone_q_max(void);
double quantap_dsp_tone_band_min_hz(void);
double quantap_dsp_tone_band_gain_min_db(void);
double quantap_dsp_tone_band_gain_max_db(void);
/// Audible band for trim/bypass level match (distinct from 10 Hz band-edit floor).
double quantap_tone_audible_min_hz(void);
/// `min(20 kHz, Nyquist)`; non-positive/non-finite rate returns audible floor.
double quantap_tone_audible_max_hz(double sampleRate);

/// Option-drag Q (`dy` pixels down, clamped 0.05..40 matching Swift NaN behavior).
double quantap_dsp_tone_q_from_option_drag(double base, double dy);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Log-spaced |H| trace (`count+1` points, `count` clamped >= 2); returns points written.
int quantap_tone_magnitude_trace(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* _Nullable ir,
    int nTaps,
    const double* _Nullable graphicHz,
    const double* _Nullable graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* _Nullable sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* _Nullable outHz,
    double* _Nullable outDb,
    int outCap);

/// Loudest point on trace (ties/non-finite keep earlier; empty write stores minHz, 0 dB).
void quantap_tone_magnitude_peak(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* _Nullable ir,
    int nTaps,
    const double* _Nullable graphicHz,
    const double* _Nullable graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* _Nullable sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* _Nullable outHz,
    double* _Nullable outDb);
#endif

double quantap_tone_analog_lowpass(double omega, double omega0, double q);
double quantap_tone_analog_highpass(double omega, double omega0, double q);
double quantap_tone_analog_peak(double omega, double omega0, double q, double gainLinear);
double quantap_tone_analog_low_shelf(double omega, double omega0, double q, double gainLinear);
double quantap_tone_analog_high_shelf(double omega, double omega0, double q, double gainLinear);

double quantap_tone_from_db(double db);

/// GraphicEQ polyline (binary search when sorted ascending, linear scan otherwise).
int quantap_tone_segment_end(const double* _Nullable hz, int nodes, double queryHz);
double quantap_tone_interp_db(
    const double* _Nullable hz,
    const double* _Nullable db,
    int nodes,
    double queryHz);

/// GraphicEQ taps: positive `sampleRate` = min-phase (2048..32768); negative `sampleRate` = linear-phase (8192..131072). Bad/zero rates return 2048.
int quantap_tone_graphic_tap_count_for_rate(double sampleRate);
int quantap_tone_graphic_tap_count(void);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_tone_graphic_max_tap_count(void);
#endif
/// Synthesizes EQ FIR into `ir` (must hold `quantap_tone_graphic_tap_count_for_rate(rate)` doubles):
/// - `nodes > 0`, `sampleRate > 0`: min-phase GraphicEQ from `(hz, db)`.
/// - `nodes > 0`, `sampleRate < 0`: linear-phase Type I odd-length GraphicEQ (Kaiser beta=8.0).
/// - `nodes < 0`, `db == NULL`: linear-phase Type I PEQ from `-nodes` packed SOS sections in `hz`; `ir` must hold `tap_count(-fabs(sampleRate))` doubles.
/// Returns 1 on success. On FFT or non-finite failure, zeros `ir` and returns 0.
int quantap_tone_graphic_make(
    const double* _Nullable hz,
    const double* _Nullable db,
    int nodes,
    double sampleRate,
    double* _Nullable ir);

QUANTAP_C_BRIDGE_END
