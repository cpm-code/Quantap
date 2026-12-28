#pragma once

#ifndef QUANTAP_TEST_HOOKS
#if defined(DEBUG) && DEBUG
#define QUANTAP_TEST_HOOKS 1
#else
#define QUANTAP_TEST_HOOKS 0
#endif
#endif

#if QUANTAP_TEST_HOOKS

#include <stdint.h>
#include "SpectrumFFTRing.h"
#include "TapPathHandoff.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

int quantap_wake_exercise(void);

enum { quantapTapHandoffBeltEnsureMaxCalls = 16 };

int quantap_tap_handoff_belt_ensure_pending(
    QuantapTapHandoff* _Nullable handoff,
    const AudioBufferList* _Nullable abl,
    int maxCalls);

/// Numerical Recipes LCG (1664525 / 1013904223), matching DAC/DSP dither.
uint32_t quantap_dither_lcg_mul(void);
uint32_t quantap_dither_lcg_inc(void);

double quantap_dither_lcg_uniform(uint32_t* _Nonnull state);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_write_word_bytes(int32_t word, uint8_t* _Nonnull p, int containerBytes);
#endif

void quantap_float_delay_probe(
    const float* _Nullable in,
    float* _Nullable out,
    int blocks,
    int blockFrames,
    int delayFrames);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_planar_double_delay_probe(
    const double* _Nullable inL,
    const double* _Nullable inR,
    double* _Nullable outL,
    double* _Nullable outR,
    int blocks,
    int blockFrames,
    int delayFrames);

void quantap_dsp_live_open_test_set_fails(int on);

void quantap_dsp_run_test_bind_ingress_kick(void* _Nullable run, void* _Nullable ring);
void quantap_dsp_run_test_set_asleep(void* _Nullable run, int asleep);
int quantap_dsp_run_test_asleep(const void* _Nullable run);
int quantap_dsp_run_test_wait_kick(void* _Nullable run, long long ns);
#endif

void quantap_word_delay_probe(
    const int32_t* _Nullable in,
    int32_t* _Nullable out,
    int blocks,
    int blockFrames,
    int delayFrames);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_tap_path_test_set_music_in_flight(QuantapTapPath* _Nullable path, int32_t value);
#endif

void quantap_tap_path_test_read_side_wakes(
    QuantapTapPath* _Nullable path,
    int32_t* _Nullable park,
    int32_t* _Nullable apply);

QUANTAP_C_BRIDGE_END

#endif // QUANTAP_TEST_HOOKS
