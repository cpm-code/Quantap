#pragma once

#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapHPSS QuantapHPSS;

QuantapHPSS* _Nullable quantap_hpss_create(intptr_t blockFrames);

/// Create plus the sizes the caller needs.
typedef struct QuantapHPSSOpen {
    QuantapHPSS* _Nullable hpss; // cppcheck-suppress uninitMemberVarNoCtor
    int fftN;                    // cppcheck-suppress uninitMemberVarNoCtor
    int hop;                     // cppcheck-suppress uninitMemberVarNoCtor
    int bins;                    // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHPSSOpen;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hpss_open(intptr_t blockFrames, QuantapHPSSOpen* _Nullable out);
#endif
void quantap_hpss_destroy(QuantapHPSS* _Nullable hpss);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hpss_reset(QuantapHPSS* _Nullable hpss);
#endif

int quantap_hpss_fft_n(const QuantapHPSS* _Nullable hpss);
int quantap_hpss_hop(const QuantapHPSS* _Nullable hpss);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_hpss_bins(const QuantapHPSS* _Nullable hpss);

void quantap_hpss_split(
    QuantapHPSS* _Nullable hpss,
    const double* _Nullable input,
    intptr_t frames,
    double* _Nullable harmonic,
    double* _Nullable percussive,
    double* _Nullable mixOut);

/// Harmonic / percussive medians of the most recent hop, `bins` doubles each.
void quantap_hpss_copy_last_medians(
    const QuantapHPSS* _Nullable hpss,
    double* _Nullable harmonic,
    double* _Nullable percussive);
#endif

/// Test hooks on the sorted sliding window behind both medians.
void quantap_hpss_sorted_insert(double* _Nullable sorted, intptr_t* _Nullable count, double value);
void quantap_hpss_sorted_remove(double* _Nullable sorted, intptr_t* _Nullable count, double value);
double quantap_hpss_sorted_median(const double* _Nullable sorted, intptr_t count);
int quantap_hpss_history_hops(void);
int quantap_hpss_median_bins(void);

#if QUANTAP_TEST_HOOKS
#if defined(__cplusplus) || !defined(__OBJC__)
/// Test hook: the next HPSS objects are built with a null primary FFT setup.
void quantap_hpss_fail_primary_setup_for_test(int fail);
#endif
#endif

QUANTAP_C_BRIDGE_END
