#include "HPSSInverseOverlap.hpp"
#include "QuantapOverlapFeeder.hpp"

// Percussive inverse FFT. One feeder, created when an ear is built. The caller
// inverts the harmonic spectrum on the ear's own setup. Same transform, same
// sums. A missing thread, a busy claim, the same setup, or shared bytes runs
// both inverses on the caller's setup. The worker copies the caller's FTZ/DAZ.
// No allocation on the process path.

namespace {

struct InvJob {
    FFTSetupD setup = nullptr;
    vDSP_Length log2n = 0;
    double* re = nullptr;
    double* im = nullptr;
    int ftz = 0;
};

void runInverse(const InvJob& job) {
    if (job.setup == nullptr || job.re == nullptr || job.im == nullptr) return;
    DSPDoubleSplitComplex spec{job.re, job.im};
    vDSP_fft_zripD(job.setup, &spec, 1, job.log2n, kFFTDirection_Inverse);
}

quantapOverlap::Feeder<InvJob, false> feeder;

bool specApart(const double* harmRe, const double* harmIm, const double* percRe, const double* percIm, int n) {
    return quantapOverlap::rangesApart(harmRe, n, percRe, n) &&
           quantapOverlap::rangesApart(harmRe, n, percIm, n) &&
           quantapOverlap::rangesApart(harmIm, n, percRe, n) &&
           quantapOverlap::rangesApart(harmIm, n, percIm, n);
}

} // namespace

void quantap_hpss_inverse_prepare(void) {
    feeder.prepare(&runInverse, "Quantap.HInv");
}

void quantap_hpss_inverse_pair(
    FFTSetupD primary,
    FFTSetupD extra,
    vDSP_Length log2n,
    double* harmRe,
    double* harmIm,
    double* percRe,
    double* percIm,
    int n) {
    if (primary == nullptr || harmRe == nullptr || harmIm == nullptr || percRe == nullptr || percIm == nullptr ||
        n <= 0) {
        return;
    }
    const bool canOverlap =
        extra != nullptr && extra != primary && specApart(harmRe, harmIm, percRe, percIm, n);
    InvJob perc;
    perc.setup = extra;
    perc.log2n = log2n;
    perc.re = percRe;
    perc.im = percIm;
    feeder.runPair(
        canOverlap,
        perc,
        [&]() {
            InvJob harm;
            harm.setup = primary;
            harm.log2n = log2n;
            harm.re = harmRe;
            harm.im = harmIm;
            runInverse(harm);
        },
        [&]() {
            InvJob fallback;
            fallback.setup = primary;
            fallback.log2n = log2n;
            fallback.re = percRe;
            fallback.im = percIm;
            runInverse(fallback);
        });
}

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_hpss_inverse_set_test_serial(int on) {
    feeder.setSerial(on);
}

extern "C" int quantap_hpss_inverse_worker_live_for_test(void) {
    return feeder.workerLive();
}

extern "C" int quantap_hpss_inverse_posts_for_test(void) {
    return feeder.postCount();
}
#endif
