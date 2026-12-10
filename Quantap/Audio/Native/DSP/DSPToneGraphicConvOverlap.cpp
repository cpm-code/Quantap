#include "DSPToneEQ.h"
#include "QuantapOverlapFeeder.hpp"

// Right channel of the time-domain graphic convolution. One feeder, created
// from stage build. The caller runs the left channel on its own history and
// scratch. Same convolution, same sums. A missing thread, a busy claim, or
// buffers that share bytes runs the right channel on the caller. The worker
// copies the caller's FTZ/DAZ so denormals match that serial run. No
// allocation on the process path.

namespace {

struct ConvJob {
    const double* ir = nullptr;
    double* hist = nullptr;
    double* work = nullptr;
    double* samples = nullptr;
    int taps = 0;
    int frames = 0;
    int ftz = 0;
};

void runJob(const ConvJob& job) {
    quantap_dsp_tone_eq_process_graphic(job.ir, job.taps, job.hist, job.work, job.samples, job.frames);
}

quantapOverlap::Feeder<ConvJob> feeder;

} // namespace

void quantap_dsp_tone_eq_graphic_prepare(void) {
    feeder.prepare(&runJob, "Quantap.GConv");
}

void quantap_dsp_tone_eq_process_graphic_overlap(
    const double* irL,
    const double* irR,
    int taps,
    double* histL,
    double* histR,
    double* workL,
    double* workR,
    double* left,
    double* right,
    int frames) {
    if (irL == nullptr || irR == nullptr || left == nullptr || right == nullptr) return;
    if (taps <= 0 || frames <= 0) return;
    const int histN = taps - 1;
    const int workN = histN + frames;
    ConvJob rightJob;
    rightJob.ir = irR;
    rightJob.hist = histR;
    rightJob.work = workR;
    rightJob.samples = right;
    rightJob.taps = taps;
    rightJob.frames = frames;
    const quantapOverlap::Range leftBufs[] = {{left, frames}, {histL, histN}, {workL, workN}};
    const quantapOverlap::Range rightBufs[] = {{right, frames}, {histR, histN}, {workR, workN}};
    const bool canOverlap = taps != 1 && histL != nullptr && histR != nullptr && workL != nullptr &&
                            workR != nullptr && quantapOverlap::allApart(leftBufs, rightBufs);
    feeder.runPair(
        canOverlap,
        rightJob,
        [&]() { quantap_dsp_tone_eq_process_graphic(irL, taps, histL, workL, left, frames); },
        [&]() { quantap_dsp_tone_eq_process_graphic(irR, taps, histR, workR, right, frames); });
}

QUANTAP_OVERLAP_TEST_HOOKS(
    quantap_dsp_tone_eq_graphic_set_test_serial,
    quantap_dsp_tone_eq_graphic_worker_live_for_test,
    quantap_dsp_tone_eq_graphic_overlap_posts_for_test,
    feeder)
