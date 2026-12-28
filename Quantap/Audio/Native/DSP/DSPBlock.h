#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapToneBlob {
    const double* _Nullable sos;
    int nSections;
    const double* _Nullable ir;
    int nTaps;
    double trimGain;
    int bypass;
    const char* _Nullable kind;
    /// Optional right-channel IR (`nTaps` doubles); NULL shares `ir` across both channels.
    const double* _Nullable irR;
} QuantapToneBlob;

/// Lock-free on the audio thread while owned by a DSP run; otherwise applies on the caller thread.
typedef struct QuantapToneEQ QuantapToneEQ;

QuantapToneEQ* _Nullable quantap_tone_eq_create(double sampleRate, int useFFT);
void quantap_tone_eq_destroy(QuantapToneEQ* _Nullable eq);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_tone_eq_load(QuantapToneEQ* _Nullable eq, const QuantapToneBlob* _Nullable blob);
void quantap_tone_eq_set_pending(QuantapToneEQ* _Nullable eq, const QuantapToneBlob* _Nullable blob);
#endif
/// Nonzero `cold` loads immediately; 0 stages a pending crossfade.
void quantap_tone_eq_push(QuantapToneEQ* _Nullable eq, const QuantapToneBlob* _Nullable blob, int cold);
void quantap_tone_eq_move_rate(QuantapToneEQ* _Nullable eq, double sampleRate, const QuantapToneBlob* _Nullable blob);
void quantap_tone_eq_reset(QuantapToneEQ* _Nullable eq);
void quantap_tone_eq_process(QuantapToneEQ* _Nullable eq, double* _Nonnull left, double* _Nonnull right, int frames);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_tone_eq_group_delay_tap_frames(const QuantapToneEQ* _Nullable eq);
#endif

typedef struct QuantapToneStatus {
    int hasPending;
    int crossfading;
    int warm;
    int crossfadeCount;
    int graphicFFT;
    double sampleRate;
    char kind[64];
} QuantapToneStatus;

void quantap_tone_eq_status(const QuantapToneEQ* _Nullable eq, QuantapToneStatus* _Nonnull out);

/// `grid`: 0 float, 1 int16, 2 int24.
void quantap_dsp_widen(
    const float* _Nonnull src,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames,
    int grid,
    float* _Nonnull scratch,
    int16_t* _Nonnull i16,
    int32_t* _Nonnull i32);

double quantap_dsp_mix_ab(
    double* _Nonnull wetL,
    double* _Nonnull wetR,
    const double* _Nonnull dryL,
    const double* _Nonnull dryR,
    int frames,
    double phase,
    double target,
    int rampFrames);

double quantap_tone_crossfade_seconds(void);
double quantap_tone_crossfade_ab_seconds(void);
double quantap_tone_crossfade_history_seconds(void);
int quantap_tone_crossfade_min_history_frames(void);
int quantap_tone_crossfade_frames(double sampleRate);
int quantap_tone_crossfade_history_frames(double sampleRate);
int quantap_tone_crossfade_ab_frames(double sampleRate);
double quantap_tone_crossfade_weight(double t);

/// `mode`: 0 caller `upL`/`upR`, 1 hybrid, 2 bandwidth, 3 halfband cascade; `passbandCode`: 0=1.00, 1=0.99, 2=0.95, 3=0.90; `prototype`: 0 Hann, 1 Kaiser, 2 Remez.
typedef struct QuantapRenderBuild {
    int mode;
    int phaseTransient;
    int filterLength;
    int passbandCode;
    int allowImaging;
    int prototype;
    int spectralMix;
    int hpssSplit;
} QuantapRenderBuild;

typedef struct QuantapHybridInfo {
    int alignmentDelay;
    int mixDelay;
} QuantapHybridInfo;

#if defined(__cplusplus) || !defined(__OBJC__)
/// DC-normalized Hann-sinc lowpass; `taps` must hold `max(tapCount, 3) | 1` doubles.
void quantap_crossover_design(
    double* _Nonnull taps,
    int tapCount,
    double sampleRate,
    double frequency);
#endif

/// Odd-length 2× halfband prototype; `taps` must hold `max(length, 3) | 1` doubles.
void quantap_halfband_design(double* _Nonnull taps, int length, int prototype);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Normalized cutoff (`1/L` = input Nyquist); `allowImaging` shifts brickwall to `1.05/L` and others to `(pb + 1) / (2L)`.
double quantap_design_interpolator_cutoff(int multiplier, int passbandCode, int allowImaging);
#endif

typedef struct QuantapHybrid QuantapHybrid;
typedef struct QuantapBandwidth QuantapBandwidth;
typedef struct QuantapCascade QuantapCascade;
typedef struct QuantapDSPBlock QuantapDSPBlock;
typedef struct QuantapDSPRun QuantapDSPRun;

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#include "DSPBlockX.h"

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapCrossover QuantapCrossover;
typedef struct QuantapIntegerDelay QuantapIntegerDelay;
typedef struct QuantapTransientDetector QuantapTransientDetector;

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapCrossover* _Nonnull quantap_crossover_create(const double* _Nonnull taps, int tapCount, int blockFrames);
#endif

typedef struct QuantapCrossoverOpen {
    QuantapCrossover* _Nullable crossover; // cppcheck-suppress uninitMemberVarNoCtor
    int tapCount;                          // cppcheck-suppress uninitMemberVarNoCtor
    int delay;                             // cppcheck-suppress uninitMemberVarNoCtor
} QuantapCrossoverOpen;

void quantap_crossover_open(
    double* _Nullable taps,
    int tapCount,
    double sampleRate,
    double frequency,
    int blockFrames,
    QuantapCrossoverOpen* _Nullable out);
void quantap_crossover_destroy(QuantapCrossover* _Nullable xo);
void quantap_crossover_split(
    QuantapCrossover* _Nullable xo,
    const double* _Nonnull input,
    int frames,
    double* _Nonnull low,
    double* _Nonnull high);

QuantapIntegerDelay* _Nonnull quantap_integer_delay_create(int length);
void quantap_integer_delay_destroy(QuantapIntegerDelay* _Nullable delay);
void quantap_integer_delay_reset(QuantapIntegerDelay* _Nullable delay);
void quantap_integer_delay_process(
    QuantapIntegerDelay* _Nullable delay,
    const double* _Nonnull input,
    double* _Nonnull output,
    int frames);

QuantapTransientDetector* _Nonnull quantap_transient_detector_create(void);
void quantap_transient_detector_destroy(QuantapTransientDetector* _Nullable det);
void quantap_transient_detector_process(
    QuantapTransientDetector* _Nullable det,
    const double* _Nonnull left,
    const double* _Nonnull right,
    int frames,
    double sampleRate,
    double* _Nonnull mixOut);

void quantap_hybrid_mix_hold(
    const double* _Nonnull linear,
    const double* _Nonnull alignedMin,
    const double* _Nonnull mixIn,
    int inputFrames,
    int multiplier,
    double* _Nonnull out);
void quantap_hybrid_hold_tap(
    const double* _Nonnull tap,
    int tapFrames,
    int multiplier,
    double* _Nonnull out);
double quantap_hybrid_lerp_tap(
    const double* _Nonnull tap,
    int tapFrames,
    int multiplier,
    double prevTap,
    double* _Nonnull out);
void quantap_hybrid_mix_per_sample(
    const double* _Nonnull linear,
    const double* _Nonnull alignedMin,
    const double* _Nonnull mix,
    int frames,
    double* _Nonnull out);
double quantap_hybrid_delta_peak(
    const double* _Nonnull a,
    const double* _Nonnull b,
    int frames,
    double* _Nullable out);

void quantap_hybrid_destroy(QuantapHybrid* _Nullable hybrid);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hybrid_reset(QuantapHybrid* _Nullable hybrid);
#endif
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hybrid_set_crossover(QuantapHybrid* _Nullable hybrid, const double* _Nullable taps, int tapCount, double sampleRate);
#endif
float quantap_hybrid_render(
    QuantapHybrid* _Nullable hybrid,
    const double* _Nonnull inL,
    const double* _Nonnull inR,
    double* _Nonnull outL,
    double* _Nonnull outR,
    int soloDelta,
    const double* _Nullable mixTapOverride);

void quantap_bandwidth_destroy(QuantapBandwidth* _Nullable mix);
void quantap_bandwidth_reset(QuantapBandwidth* _Nullable mix);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_bandwidth_set_rate(QuantapBandwidth* _Nullable mix, double sampleRate);
#endif
float quantap_bandwidth_render(
    QuantapBandwidth* _Nullable mix,
    const double* _Nonnull inL,
    const double* _Nonnull inR,
    double* _Nonnull outL,
    double* _Nonnull outR,
    int soloDelta,
    const double* _Nullable mixTapOverride);

uint32_t quantap_dsp_lane_dither_seed(void);
void quantap_dsp_lane_dither_init(QuantapDSPLaneDither* _Nonnull dither, uint32_t seed);
int quantap_dsp_lane_want(int abHold, int compareReady);
int quantap_dsp_lane_compare_ready(int hasCompare, int hearCompare, uint64_t compareFrames, int compareNeed);
int quantap_dsp_lane_fade_frames(double pipeRate, int outFrames);
int quantap_dsp_lane_stride(int bits);
double quantap_dsp_lane_incoming_weight(int frame, int fadeFrames);
int32_t quantap_dsp_lane_read_word(const uint8_t* _Nonnull words, int frame, int channel, int bits);
int32_t quantap_dsp_lane_blend_word(
    int32_t outgoing,
    int32_t incoming,
    double weight,
    int bits,
    QuantapDSPLaneDither* _Nonnull dither,
    int channel);
void quantap_dsp_lane_blend(
    const uint8_t* _Nullable outgoing,
    const uint8_t* _Nullable incoming,
    int frames,
    int fadeFrames,
    int bits,
    QuantapDSPLaneDither* _Nonnull dither,
    uint8_t* _Nullable out);
void quantap_dsp_lane_clear(int* _Nonnull lane, int* _Nonnull primed);
int quantap_dsp_lane_apply(
    int* _Nonnull lane,
    int* _Nonnull primed,
    QuantapDSPLaneDither* _Nonnull dither,
    int want,
    uint8_t* _Nullable live,
    const uint8_t* _Nullable compare,
    const uint8_t* _Nullable hold,
    int frames,
    int fadeFrames,
    int bits,
    int* _Nullable action);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_run_take_peaks(QuantapDSPRun* _Nullable run, float* _Nonnull peakL, float* _Nonnull peakR);
/// Heard-output peaks in meter-tick windows. `take_peaks` drains one window per call.
void quantap_dsp_run_enqueue_meter_windows(
    QuantapDSPRun* _Nullable run,
    const double* _Nullable left,
    const double* _Nullable right,
    int frames,
    double sampleRate);
void quantap_dsp_run_enqueue_meter_windows_interleaved(
    QuantapDSPRun* _Nullable run,
    const float* _Nullable interleaved,
    int frames,
    double sampleRate);
#endif

typedef struct QuantapDSPRunPipelineDiag {
    uint64_t blocks;
    uint64_t egressBytes;
    uint64_t egressGated;
    uint64_t egressMiss;
    uint64_t ingressStarve;
    uint64_t resetDiscard;
    uint64_t ingestOff;
    uint64_t resetRequests;  // quantap_dsp_run_request_reset calls
    uint64_t ingestOffWipes; // ingest-off wipes that discarded queued input
    uint64_t tapFrames;
    int32_t ingestOn;
    int32_t packedBpf;
    int32_t egressLeadFrames; // DSP ingress hold; 0 when a FIR fill is kept
} QuantapDSPRunPipelineDiag;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_run_pipeline_diag(
    const QuantapDSPRun* _Nullable run, QuantapDSPRunPipelineDiag* _Nullable out);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
