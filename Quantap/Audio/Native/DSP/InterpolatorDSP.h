#pragma once

#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Exclusive-use polyphase interpolator; distinct instances may run concurrently (L/R), but never call process on one instance from two threads.
///
/// Stereo / quad / dual FIR fanout (`quantap_fir_*` in InterpolatorDSPFIR.cpp) runs L/R on private preemptible feeder threads, never the global queue.
/// Process publishes a per-lane mailbox and does not take a process-wide mutex.
typedef struct QuantapInterpolator QuantapInterpolator;

QuantapInterpolator* _Nullable quantap_interpolator_create(
    intptr_t filterLength,
    intptr_t inputBlockSize,
    intptr_t multiplier);
void quantap_interpolator_destroy(QuantapInterpolator* _Nullable dsp);
#if defined(__cplusplus) || !defined(__OBJC__)
/// `InterpolatorDSP *` for DSPBlock create / hybrid paths (same bits as OpaquePointer).
void* _Nullable quantap_interpolator_raw(QuantapInterpolator* _Nullable dsp);
#endif

int quantap_interpolator_load_kernel(
    QuantapInterpolator* _Nullable dsp,
    const double* _Nullable taps,
    intptr_t count);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Design (or cache-hit) the live kernel and load it. The taps stay in C++.
int quantap_interpolator_load_designed(
    QuantapInterpolator* _Nullable dsp,
    int length,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath);
/// Copy the primary kernel spectrum. 0 when geometry differs or either pointer is null.
int quantap_interpolator_adopt_primary(
    QuantapInterpolator* _Nullable dst,
    QuantapInterpolator* _Nullable src);
#endif
int quantap_interpolator_load_second_kernel(
    QuantapInterpolator* _Nullable dsp,
    const double* _Nullable taps,
    intptr_t count);
void quantap_interpolator_process(
    QuantapInterpolator* _Nullable dsp,
    const double* _Nullable inAudio,
    double* _Nullable outAudio);
void quantap_interpolator_process_dual(
    QuantapInterpolator* _Nullable dsp,
    const double* _Nullable inAudio,
    double* _Nullable outA,
    double* _Nullable outB);
void quantap_interpolator_reset(QuantapInterpolator* _Nullable dsp);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Arm the process-wide FIR workers (create / design). No-op once live.
/// Process (`quantap_fir_*`) never calls this.
void quantap_fir_ensure(void);
#endif

QUANTAP_C_BRIDGE_END
