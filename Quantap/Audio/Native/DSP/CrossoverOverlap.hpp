#pragma once

struct Crossover;

// Start the crossover feeder. Stage build calls this. Process does not.
void quantap_crossover_overlap_prepare(void);

// Same split as two Crossover::split calls. The right ear runs on the feeder.
// A missing feeder, a busy claim, the same engine, or shared bytes runs both on the caller.
void quantap_crossover_split_pair(
    Crossover* left,
    Crossover* right,
    const double* inL,
    const double* inR,
    int frames,
    double* lowL,
    double* highL,
    double* lowR,
    double* highR);
