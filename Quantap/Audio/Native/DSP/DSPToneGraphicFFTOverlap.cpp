// One feeder for the graphic EQ's right channel. Created from the convolver,
// never from the process call. The caller runs the left channel.
#include "DSPToneGraphicFFTInternal.hpp"
#include "QuantapOverlapFeeder.hpp"

namespace {

struct GraphicJob {
    QuantapDSPToneGraphicFFT* self = nullptr;
    double* samples = nullptr;
    int count = 0;
    int kind = 0;
    int ftz = 0;
};

void runGraphicJob(const GraphicJob& job) {
    if (job.self == nullptr || job.samples == nullptr || job.count <= 0) return;
    if (job.kind == 0)
        job.self->chunk(1, job.samples, job.count);
    else
        job.self->runMono(job.samples, job.count);
}

quantapOverlap::Feeder<GraphicJob> feeder;

} // namespace

void ensureFan() {
    feeder.prepare(&runGraphicJob, "Quantap.Tone");
}

bool graphicSerial() {
    return feeder.serialOn();
}

bool rangesOverlap(const double* a, const double* b, int n) {
    if (a == nullptr || b == nullptr || n <= 0) return false;
    return !quantapOverlap::rangesApart(a, n, b, n);
}

bool graphicPost(QuantapDSPToneGraphicFFT* self, int kind, double* samples, int count) {
    if (self == nullptr || samples == nullptr || count <= 0) return false;
    if (kind == 0 && self->channel[1].setup == nullptr) return false;
    GraphicJob job;
    job.self = self;
    job.samples = samples;
    job.count = count;
    job.kind = kind;
    return feeder.post(job);
}

void graphicWait() {
    feeder.wait();
}

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_dsp_tone_graphic_fft_set_test_serial(int on) {
    feeder.setSerial(on);
}

extern "C" int quantap_dsp_tone_graphic_fft_worker_live_for_test(void) {
    return feeder.workerLive();
}
#endif
