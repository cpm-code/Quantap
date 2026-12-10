#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// 64-bit analyser hop (`vDSP_fft_zipD`), the same Accelerate float64 family as the interpolator; never a float FFT, and compiled `-O3` even in Debug.
typedef struct QuantapSpectrumFFTKernel QuantapSpectrumFFTKernel;
typedef struct QuantapSpectrumMeterKernel QuantapSpectrumMeterKernel;

/// Difference channel is (L−R)/2.
typedef int32_t QuantapSpectrumFFTChannel;
enum {
    quantapSpectrumFFTChannelLeft = 0,
    quantapSpectrumFFTChannelRight = 1,
    quantapSpectrumFFTChannelSum = 2,
    quantapSpectrumFFTChannelDifference = 3
};

typedef int32_t QuantapSpectrumFFTWindow;
enum {
    quantapSpectrumFFTWindowHann = 0,
    quantapSpectrumFFTWindowBlackman = 1,
    quantapSpectrumFFTWindowRectangular = 2
};

typedef struct {
    double rmsMeanSq;
    double truePeakAbs;
    double crestPeakRMS;
    int32_t clipCount;
    int32_t truePeakClipCount;
    double lufsMomentaryMs;
    double lufsShortMs;
    /// 0 = use momentary; 1 = `lufsGatedMs`; -1 = −∞.
    int32_t lufsGate;
    double lufsGatedMs;
} QuantapSpectrumMeterAccum;

QuantapSpectrumFFTKernel* quantap_spectrum_fft_create(void);
void quantap_spectrum_fft_kernel_destroy(QuantapSpectrumFFTKernel* _Nullable kernel);

/// Power-of-two `fftN` ≥ 2. No-op on a bad size (kernel stays at last good).
void quantap_spectrum_fft_kernel_set_size(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    int fftN,
    QuantapSpectrumFFTWindow window);

/// Deinterleave L/R once for `forward_loaded` (avoids re-converting for underlay).
void quantap_spectrum_fft_kernel_load(QuantapSpectrumFFTKernel* _Nullable kernel, const float* _Nullable interleaved);

/// Quantize float32 to int16/24 (`bits` 16 or 24, else 24) and promote to float64; display only.
void quantap_spectrum_fft_kernel_load_grid(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    int bits);

/// In-place float32 → int16/24 (`bits` 16 or 24, else 24) → float32; display/meter only.
void quantap_spectrum_grid_quantize_interleaved(
    float* _Nullable interleaved,
    int frames,
    int bits);

/// Single-sided FFT (`fftN/2+1`); requires `load` on this hop.
void quantap_spectrum_fft_kernel_forward_loaded(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    QuantapSpectrumFFTChannel channel,
    double* _Nullable mag);

void quantap_spectrum_fft_kernel_forward(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    QuantapSpectrumFFTChannel channel,
    double* _Nullable mag);

void quantap_spectrum_fft_kernel_prepare_paint(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    int binCount,
    double sampleRate,
    int fftSize,
    double fractionOfOctave,
    double slopeDbPerOctave);

void quantap_spectrum_fft_kernel_smooth_into(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double* _Nullable out);

void quantap_spectrum_fft_kernel_paint_db(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double floorDb,
    float* _Nullable db);

/// Paint dB and, for `gridBits` 16/24, reverse FFT processing gain (`10·log₁₀(N/(2·ENBW))`) below Source Out LSB (−96.33/−144.49 dBFS) and cap there; needs sized kernel.
void quantap_spectrum_fft_kernel_paint_grid_db(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double floorDb,
    int gridBits,
    float* _Nullable db);

/// `infinite` is Inf running mean. Else EMA with `alpha` clamped 0…1.
void quantap_spectrum_fft_blend_average(
    double* _Nullable mag,
    double* _Nullable slot,
    int n,
    int* _Nullable has,
    int* _Nullable count,
    int infinite,
    double alpha);

void quantap_spectrum_fft_raw_db(
    const double* _Nullable mag,
    int n,
    double floorDb,
    float* _Nullable db);

QuantapSpectrumMeterKernel* quantap_spectrum_meter_create(void);
void quantap_spectrum_meter_kernel_destroy(QuantapSpectrumMeterKernel* _Nullable kernel);
void quantap_spectrum_meter_kernel_reset(QuantapSpectrumMeterKernel* _Nullable kernel);
void quantap_spectrum_meter_kernel_set_rate(QuantapSpectrumMeterKernel* _Nullable kernel, double sampleRate);
/// `gridBits` 16/24 clips at Source Out rail (`(scale−1)/scale`, −1.0); else 1.0.
void quantap_spectrum_meter_kernel_push(
    QuantapSpectrumMeterKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    int frames,
    double sampleRate,
    double rmsTauSeconds,
    int gridBits);
void quantap_spectrum_meter_kernel_copy(const QuantapSpectrumMeterKernel* _Nullable kernel, QuantapSpectrumMeterAccum* _Nullable out);

/// Zero-order hold repeat (`multiplier` ≤ 0 treated as 1), capped at `maxFrames`.
int quantap_spectrum_hold_expand(
    const float* _Nullable tapInterleaved,
    int tapFrames,
    int multiplier,
    float* _Nullable dest,
    int maxFrames);

/// Candidate minus reference in dB; above reference Nyquist, reference defaults to `floorDb`.
void quantap_spectrum_delta_db(
    const float* _Nullable reference,
    int referenceCount,
    double referenceRate,
    int referenceFFT,
    const float* _Nullable candidate,
    int candidateCount,
    double candidateRate,
    int candidateFFT,
    double floorDb,
    double clipDb,
    float* _Nullable out);

/// Hop FIFO and mag-dB ping-pong owned by the spectrum queue (not TAP VU timer or HAL workloop).
typedef struct QuantapSpectrumHopState QuantapSpectrumHopState;

QuantapSpectrumHopState* quantap_spectrum_hop_create(void);
void quantap_spectrum_hop_state_destroy(QuantapSpectrumHopState* _Nullable hop);

typedef struct QuantapSpectrumTrio {
    QuantapSpectrumFFTKernel* _Nullable fft;      // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumMeterKernel* _Nullable meters; // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumHopState* _Nullable hop;       // cppcheck-suppress uninitMemberVarNoCtor
} QuantapSpectrumTrio;

void quantap_spectrum_trio_create(QuantapSpectrumTrio* _Nullable out);
void quantap_spectrum_trio_destroy(QuantapSpectrumTrio* _Nullable trio);

/// Run optional meters then short-FIFO FFT/paint; returns 1 if FFT ran (`rateChanged` clears FIFO).
typedef struct QuantapSpectrumPushRequest {
    QuantapSpectrumFFTKernel* _Nullable fft;      // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumMeterKernel* _Nullable meters; // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumHopState* _Nullable hop;       // cppcheck-suppress uninitMemberVarNoCtor
    const float* _Nullable interleaved;           // cppcheck-suppress uninitMemberVarNoCtor
    int frames;                                   // cppcheck-suppress uninitMemberVarNoCtor
    double sampleRate;                            // cppcheck-suppress uninitMemberVarNoCtor
    double now;                                   // cppcheck-suppress uninitMemberVarNoCtor
    int rateChanged;                              // cppcheck-suppress uninitMemberVarNoCtor
    int runMeters;                                // cppcheck-suppress uninitMemberVarNoCtor
    int runFFT;                                   // cppcheck-suppress uninitMemberVarNoCtor
    int hold;                                     // cppcheck-suppress uninitMemberVarNoCtor
    int meterFrames;                              // cppcheck-suppress uninitMemberVarNoCtor
    int gridBits;                                 // cppcheck-suppress uninitMemberVarNoCtor
    double rmsTauSeconds;                         // cppcheck-suppress uninitMemberVarNoCtor
    int fftN;                                     // cppcheck-suppress uninitMemberVarNoCtor
    int channel;                                  // cppcheck-suppress uninitMemberVarNoCtor
    int otherChannel;                             // cppcheck-suppress uninitMemberVarNoCtor
    int underlayOther;                            // cppcheck-suppress uninitMemberVarNoCtor
    int average;                                  // cppcheck-suppress uninitMemberVarNoCtor
    int averageInfinite;                          // cppcheck-suppress uninitMemberVarNoCtor
    double averageAlpha;                          // cppcheck-suppress uninitMemberVarNoCtor
    double smooth;                                // cppcheck-suppress uninitMemberVarNoCtor
    double slopeDbPerOctave;                      // cppcheck-suppress uninitMemberVarNoCtor
    double floorDb;                               // cppcheck-suppress uninitMemberVarNoCtor
    int secondary;                                // cppcheck-suppress uninitMemberVarNoCtor
    double peakHoldSeconds;                       // cppcheck-suppress uninitMemberVarNoCtor
} QuantapSpectrumPushRequest;

int quantap_spectrum_push(const QuantapSpectrumPushRequest* _Nullable request);

/// Paint Mix-rate passband lane (`passbandReq->fftN/2+1`) from pipe-rate `mag` (`pipeHop`), avoiding decimation droop, aliasing, and cross-Nyquist bleed.
int quantap_spectrum_paint_passband_from_pipe(
    const QuantapSpectrumPushRequest* _Nullable passbandReq,
    QuantapSpectrumHopState* _Nullable pipeHop);

/// Resize ring (`fftN` frames) and bins (`fftN/2+1`), floor-fill paint buffers, and clear FIFO/averages.
void quantap_spectrum_hop_state_rebuild(QuantapSpectrumHopState* _Nullable hop, int fftN, float floorDb);
void quantap_spectrum_hop_state_clear_fifo(QuantapSpectrumHopState* _Nullable hop);
int quantap_spectrum_hop_state_pending_frames(const QuantapSpectrumHopState* _Nullable hop);

/// Append `frames`, keeping newest `capacity`; capacity change replaces ring.
void quantap_spectrum_hop_state_append_fifo(
    QuantapSpectrumHopState* _Nullable hop,
    const float* _Nullable src,
    int frames,
    int capacity);

void quantap_spectrum_hop_state_linearize_fifo(QuantapSpectrumHopState* _Nullable hop, int capacity);
const float* _Nullable quantap_spectrum_hop_state_linear_samples(const QuantapSpectrumHopState* _Nullable hop);

void quantap_spectrum_hop_state_clear_averages(QuantapSpectrumHopState* _Nullable hop);
/// Floor-fill the secondary hold and zero its until-times. Does not touch the spare.
void quantap_spectrum_hop_state_reset_secondary(QuantapSpectrumHopState* _Nullable hop, float floorDb);
void quantap_spectrum_hop_state_reset_paint(QuantapSpectrumHopState* _Nullable hop, float floorDb);

int quantap_spectrum_hop_state_bin_count(const QuantapSpectrumHopState* _Nullable hop);
/// `other` ≠ 0 is the underlay plane.
double* _Nullable quantap_spectrum_hop_state_mag(QuantapSpectrumHopState* _Nullable hop, int other);
void quantap_spectrum_hop_state_blend_average(
    QuantapSpectrumHopState* _Nullable hop,
    int other,
    int infinite,
    double alpha);

/// Slot 0=primary, 1=underlay, 2=peak-hold; swaps live/spare and reallocates if size != `count`.
float* _Nullable quantap_spectrum_hop_state_rotate_paint(
    QuantapSpectrumHopState* _Nullable hop,
    int slot,
    int count,
    float fill);
const float* _Nullable quantap_spectrum_hop_state_paint_spare(const QuantapSpectrumHopState* _Nullable hop, int slot);
int quantap_spectrum_hop_state_paint_live_count(const QuantapSpectrumHopState* _Nullable hop, int slot);

double* _Nullable quantap_spectrum_hop_state_power_work(QuantapSpectrumHopState* _Nullable hop, int count);
double* _Nullable quantap_spectrum_hop_state_hold_until(QuantapSpectrumHopState* _Nullable hop);
void quantap_spectrum_hop_state_clear_secondary(QuantapSpectrumHopState* _Nullable hop);
void quantap_spectrum_hop_state_ensure_secondary(QuantapSpectrumHopState* _Nullable hop, int count, float fill);

const float* _Nullable quantap_spectrum_hop_state_mag_db(const QuantapSpectrumHopState* _Nullable hop, int other);
int quantap_spectrum_hop_state_secondary_count(const QuantapSpectrumHopState* _Nullable hop);
const float* _Nullable quantap_spectrum_hop_state_secondary(const QuantapSpectrumHopState* _Nullable hop);

typedef struct QuantapSpectrumHopLane {
    const float* _Nullable db;        // cppcheck-suppress uninitMemberVarNoCtor
    int dbCount;                      // cppcheck-suppress uninitMemberVarNoCtor
    const float* _Nullable secondary; // cppcheck-suppress uninitMemberVarNoCtor
    int secondaryCount;               // cppcheck-suppress uninitMemberVarNoCtor
} QuantapSpectrumHopLane;

void quantap_spectrum_hop_state_lane(
    const QuantapSpectrumHopState* _Nullable hop,
    int slot,
    int wantSecondary,
    QuantapSpectrumHopLane* _Nullable out);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#include "SpectrumFFTRing.h"

#ifdef __cplusplus
}
#endif
