#pragma once

#include <Accelerate/Accelerate.h>

// Start the percussive-inverse feeder. Construction calls this. Process does not.
void quantap_hpss_inverse_prepare(void);

// Inverse FFT of the harmonic and percussive spectra. The percussive ear runs
// on `extra` while the caller inverts the harmonic ear on `primary`. A missing
// feeder, a busy claim, the same setup, or shared bytes inverts both on `primary`.
void quantap_hpss_inverse_pair(
    FFTSetupD primary,
    FFTSetupD extra,
    vDSP_Length log2n,
    double* harmRe,
    double* harmIm,
    double* percRe,
    double* percIm,
    int n);
