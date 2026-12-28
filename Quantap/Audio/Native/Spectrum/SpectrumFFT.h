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

/// In-place float32 → int16/24 (`bits` 16 or 24, else 24) → float32; display/meter only.
void quantap_spectrum_grid_quantize_interleaved(
    float* _Nullable interleaved,
    int frames,
    int bits);

void quantap_spectrum_fft_kernel_forward(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const float* _Nullable interleaved,
    QuantapSpectrumFFTChannel channel,
    double* _Nullable mag);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_fft_kernel_prepare_paint(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    int binCount,
    double sampleRate,
    int fftSize,
    double fractionOfOctave,
    double slopeDbPerOctave);

void quantap_spectrum_fft_kernel_paint_db(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double floorDb,
    float* _Nullable db);
#endif

/// Paint dB and, for `gridBits` 16/24, reverse FFT processing gain (`10·log₁₀(N/(2·ENBW))`) below Source Out LSB (−96.33/−144.49 dBFS) and cap there; needs sized kernel.
void quantap_spectrum_fft_kernel_paint_grid_db(
    QuantapSpectrumFFTKernel* _Nullable kernel,
    const double* _Nullable mag,
    int n,
    double floorDb,
    int gridBits,
    float* _Nullable db);

/// Zero-order hold repeat (`multiplier` ≤ 0 treated as 1), capped at `maxFrames`.
int quantap_spectrum_hold_expand(
    const float* _Nullable tapInterleaved,
    int tapFrames,
    int multiplier,
    float* _Nullable dest,
    int maxFrames);

/// Hop FIFO and mag-dB ping-pong owned by the spectrum queue (not TAP VU timer or HAL workloop).
typedef struct QuantapSpectrumHopState QuantapSpectrumHopState;

typedef struct QuantapSpectrumTrio {
    QuantapSpectrumFFTKernel* _Nullable fft;      // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumMeterKernel* _Nullable meters; // cppcheck-suppress uninitMemberVarNoCtor
    QuantapSpectrumHopState* _Nullable hop;       // cppcheck-suppress uninitMemberVarNoCtor
} QuantapSpectrumTrio;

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

typedef struct QuantapSpectrumHopLane {
    const float* _Nullable db;        // cppcheck-suppress uninitMemberVarNoCtor
    int dbCount;                      // cppcheck-suppress uninitMemberVarNoCtor
    const float* _Nullable secondary; // cppcheck-suppress uninitMemberVarNoCtor
    int secondaryCount;               // cppcheck-suppress uninitMemberVarNoCtor
} QuantapSpectrumHopLane;

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#include "SpectrumFFTRing.h"

#ifdef __cplusplus
}
#endif
