#pragma once

#include "HPSSDSP.hpp"

// Start the harmonic/percussive feeder. Stage build calls this. Process does not.
void quantap_hpss_overlap_prepare(void);

// 1 when the right fill is running on the feeder. The caller then runs the left
// fill and quantap_hpss_fill_wait. 0 means the caller runs both ears.
// A missing feeder, a busy claim, the same engine, or shared bytes returns 0.
int quantap_hpss_fill_mix_post(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* mixL,
    double* mixR);

void quantap_hpss_fill_wait(void);

// Same fill as two fillMix calls. The right ear runs on the feeder.
// A missing feeder, a busy claim, the same engine, or shared bytes runs both on the caller.
void quantap_hpss_fill_mix_pair(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* mixL,
    double* mixR);

// Same split as two split calls. The right ear runs on the feeder.
void quantap_hpss_split_pair(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* harmL,
    double* percL,
    double* harmR,
    double* percR);
