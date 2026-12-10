// Right ear of the crossover split. One feeder, created with the stage.
// The caller runs the left ear. Each ear keeps its own taps, history, and pad.
// A missing thread, a busy claim, the same engine, or buffers that share bytes
// runs the right ear on the caller. The worker copies the caller's FTZ/DAZ.
// No allocation on the process path.

#include "CrossoverOverlap.hpp"
#include "DSPBlockInternal.hpp"
#include "QuantapOverlapFeeder.hpp"

namespace {

struct XOJob {
    Crossover* xo = nullptr;
    const double* input = nullptr;
    double* low = nullptr;
    double* high = nullptr;
    int frames = 0;
    int ftz = 0;
};

void runJob(const XOJob& job) {
    if (job.xo != nullptr && job.input != nullptr && job.frames > 0)
        job.xo->split(job.input, job.frames, job.low, job.high);
}

quantapOverlap::Feeder<XOJob> feeder;

} // namespace

void quantap_crossover_overlap_prepare(void) {
    feeder.prepare(&runJob, "Quantap.Xo");
}

void quantap_crossover_split_pair(
    Crossover* left,
    Crossover* right,
    const double* inL,
    const double* inR,
    int frames,
    double* lowL,
    double* highL,
    double* lowR,
    double* highR) {
    XOJob rightJob;
    rightJob.xo = right;
    rightJob.input = inR;
    rightJob.low = lowR;
    rightJob.high = highR;
    rightJob.frames = frames;
    const double* leftBufs[] = {inL, lowL, highL};
    const double* rightBufs[] = {inR, lowR, highR};
    const bool canOverlap = left != nullptr && right != nullptr && left != right && inL != nullptr &&
                            inR != nullptr && frames > 0 && quantapOverlap::allApart(leftBufs, rightBufs, frames);
    feeder.runPair(
        canOverlap,
        rightJob,
        [&]() {
            if (left != nullptr && inL != nullptr && frames > 0) left->split(inL, frames, lowL, highL);
        },
        [&]() {
            if (right != nullptr && inR != nullptr && frames > 0) right->split(inR, frames, lowR, highR);
        });
}

QUANTAP_OVERLAP_TEST_HOOKS(
    quantap_crossover_overlap_set_test_serial,
    quantap_crossover_overlap_worker_live_for_test,
    quantap_crossover_overlap_posts_for_test,
    feeder)
