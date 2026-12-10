// Right ear of the harmonic/percussive split. One feeder, created with the stage.
// The caller runs the left ear. Each ear keeps its own FFT setup and history.
// A missing thread, a busy claim, the same engine, or buffers that share bytes
// runs the right ear on the caller. The worker copies the caller's FTZ/DAZ.
// No allocation on the process path.

#include "HPSSOverlap.hpp"
#include "QuantapOverlapFeeder.hpp"

namespace {

struct HPSSJob {
    HPSSDSP* hpss = nullptr;
    const double* input = nullptr;
    double* harmonic = nullptr;
    double* percussive = nullptr;
    double* mixOut = nullptr;
    int frames = 0;
    int split = 0;
    int ftz = 0;
};

void runJob(const HPSSJob& job) {
    if (job.hpss == nullptr || job.input == nullptr || job.frames <= 0) return;
    if (job.split != 0)
        job.hpss->split(job.input, job.frames, job.harmonic, job.percussive, nullptr);
    else
        job.hpss->fillMix(job.input, job.frames, job.mixOut);
}

quantapOverlap::Feeder<HPSSJob> feeder;

} // namespace

void quantap_hpss_overlap_prepare(void) {
    feeder.prepare(&runJob, "Quantap.HPSS");
}

int quantap_hpss_fill_mix_post(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* mixL,
    double* mixR) {
    const double* leftBufs[] = {inL, mixL};
    const double* rightBufs[] = {inR, mixR};
    const bool apart = quantapOverlap::allApart(leftBufs, rightBufs, frames);
    HPSSJob rightJob;
    rightJob.hpss = right;
    rightJob.input = inR;
    rightJob.mixOut = mixR;
    rightJob.frames = frames;
    rightJob.split = 0;
    if (left == nullptr || right == nullptr || left == right || inL == nullptr || inR == nullptr ||
        frames <= 0 || feeder.serialOn() || !apart || !feeder.post(rightJob)) {
        return 0;
    }
    return 1;
}

void quantap_hpss_fill_wait(void) {
    feeder.wait();
}

void quantap_hpss_fill_mix_pair(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* mixL,
    double* mixR) {
    if (quantap_hpss_fill_mix_post(left, right, inL, inR, frames, mixL, mixR) != 0) {
        left->fillMix(inL, frames, mixL);
        quantap_hpss_fill_wait();
        return;
    }
    if (left != nullptr && inL != nullptr && frames > 0) left->fillMix(inL, frames, mixL);
    if (right != nullptr && inR != nullptr && frames > 0) right->fillMix(inR, frames, mixR);
}

void quantap_hpss_split_pair(
    HPSSDSP* left,
    HPSSDSP* right,
    const double* inL,
    const double* inR,
    int frames,
    double* harmL,
    double* percL,
    double* harmR,
    double* percR) {
    const double* leftBufs[] = {inL, harmL, percL};
    const double* rightBufs[] = {inR, harmR, percR};
    HPSSJob rightJob;
    rightJob.hpss = right;
    rightJob.input = inR;
    rightJob.harmonic = harmR;
    rightJob.percussive = percR;
    rightJob.frames = frames;
    rightJob.split = 1;
    const bool canOverlap = left != nullptr && right != nullptr && left != right && inL != nullptr &&
                            inR != nullptr && frames > 0 && quantapOverlap::allApart(leftBufs, rightBufs, frames);
    feeder.runPair(
        canOverlap,
        rightJob,
        [&]() {
            if (left != nullptr && inL != nullptr && frames > 0)
                left->split(inL, frames, harmL, percL, nullptr);
        },
        [&]() {
            if (right != nullptr && inR != nullptr && frames > 0)
                right->split(inR, frames, harmR, percR, nullptr);
        });
}

QUANTAP_OVERLAP_TEST_HOOKS(
    quantap_hpss_overlap_set_test_serial,
    quantap_hpss_overlap_worker_live_for_test,
    quantap_hpss_overlap_posts_for_test,
    feeder)
