#pragma once

/// One channel of `quantap_dsp_tone_eq_process_sos`. Own scratch, so two
/// calls may run at once on disjoint state and samples.
void sosChannel(
    const double* coeffs,
    int nSections,
    double* state,
    double* x,
    int frames);
