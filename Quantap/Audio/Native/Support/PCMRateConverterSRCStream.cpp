#pragma clang fp contract(off)
#include "PCMRateConverterInternal.hpp"
#include <memory>
#include "AudioDeadlineShared.h"
#include <Accelerate/Accelerate.h>
#include <arm_neon.h>

extern "C" {

QuantapSRCStream* quantap_src_table_stream_create(QuantapSRCTable* table) {
    if (table == nullptr) return nullptr;
    auto streamOwned = std::make_unique<QuantapSRCStream>();
    QuantapSRCStream* stream = streamOwned.get();
    stream->table = table;
    int capacity = table->taps + kMaxInputFrames + 1;
    stream->historyL.assign((size_t)capacity, 0);
    stream->historyR.assign((size_t)capacity, 0);
    stream->kernel.assign((size_t)table->taps, 0);
    stream->held = table->halfWidth;
    stream->position = (double)table->halfWidth;
    return streamOwned.release();
}

void quantap_src_stream_destroy(QuantapSRCStream* stream) { destroyStream(stream); }

int quantap_src_stream_held(const QuantapSRCStream* stream) { return stream ? stream->held : 0; }
double quantap_src_stream_position(const QuantapSRCStream* stream) { return stream ? stream->position : 0; }
int quantap_src_stream_capacity(const QuantapSRCStream* stream) {
    return stream ? (int)stream->historyL.size() : 0;
}
int quantap_src_stream_produced(const QuantapSRCStream* stream) { return stream ? stream->producedTotal : 0; }
int quantap_src_stream_skipped(const QuantapSRCStream* stream) { return stream ? stream->skippedOutputFrames : 0; }

int quantap_src_stream_process(
    QuantapSRCStream* stream,
    const float* interleaved,
    int frames,
    double* out,
    int maxOut) {
    if (stream == nullptr || stream->table == nullptr || interleaved == nullptr || out == nullptr) return 0;
    int n = frames < kMaxInputFrames ? frames : kMaxInputFrames;
    if (n <= 0 || maxOut <= 0) return 0;
    QuantapSRCTable* table = stream->table;
    int m = table->taps;
    int h = table->halfWidth;
    int p = table->phases;
    double pd = (double)p;
    double step = table->inRate / table->outRate;
    int produced = 0;
    double* l = stream->historyL.data();
    double* r = stream->historyR.data();
    const double* t = table->table.data();
    vDSP_vspdp(interleaved, 2, l + stream->held, 1, (vDSP_Length)n);
    vDSP_vspdp(interleaved + 1, 2, r + stream->held, 1, (vDSP_Length)n);
    stream->held += n;
    int last = stream->held - 1;
    while (produced < maxOut) {
        int n0 = (int)std::floor(stream->position);
        if (n0 + h + 1 > last) break;
        double q = (stream->position - (double)n0) * pd;
        int pi = (int)std::floor(q);
        if (pi > p - 1) pi = p - 1;
        if (pi < 0) pi = 0;
        double w0, w1, w2, w3;
        quantap_src_lagrange_weights(q - (double)pi, &w0, &w1, &w2, &w3);
        const double* base = t + (size_t)pi * (size_t)m;
        const int start = n0 - h;
        const double* lp = l + start;
        const double* rp = r + start;
        double yl = 0;
        double yr = 0;
        const double* b0 = base;
        const double* b1 = base + m;
        const double* b2 = base + 2 * m;
        const double* b3 = base + 3 * m;
        float64x2_t accL = vdupq_n_f64(0.0);
        float64x2_t accR = vdupq_n_f64(0.0);
        int j = 0;
        for (; j + 2 <= m; j += 2) {
            float64x2_t kj = vmulq_n_f64(vld1q_f64(b0 + j), w0);
            kj = vfmaq_n_f64(kj, vld1q_f64(b1 + j), w1);
            kj = vfmaq_n_f64(kj, vld1q_f64(b2 + j), w2);
            kj = vfmaq_n_f64(kj, vld1q_f64(b3 + j), w3);
            accL = vfmaq_f64(accL, vld1q_f64(lp + j), kj);
            accR = vfmaq_f64(accR, vld1q_f64(rp + j), kj);
        }
        yl = vgetq_lane_f64(accL, 0) + vgetq_lane_f64(accL, 1);
        yr = vgetq_lane_f64(accR, 0) + vgetq_lane_f64(accR, 1);
        for (; j < m; ++j) {
            const double kj = b0[j] * w0 + b1[j] * w1 + b2[j] * w2 + b3[j] * w3;
            yl += lp[j] * kj;
            yr += rp[j] * kj;
        }
        out[2 * produced] = yl;
        out[2 * produced + 1] = yr;
        produced += 1;
        stream->position += step;
    }
    if (produced >= maxOut) {
        int skipped = 0;
        while ((int)std::floor(stream->position) + h + 1 <= last) {
            stream->position += step;
            skipped += 1;
        }
        stream->skippedOutputFrames += skipped;
    }
    int keepFrom = (int)std::floor(stream->position) - h;
    if (keepFrom > 0) {
        int keep = stream->held - keepFrom;
        std::memmove(l, l + keepFrom, (size_t)keep * sizeof(double));
        std::memmove(r, r + keepFrom, (size_t)keep * sizeof(double));
        stream->held = keep;
        stream->position -= (double)keepFrom;
    }
    stream->producedTotal += produced;
    return produced;
}

QuantapSRC* quantap_src_converter_create(void) {
    auto converterOwned = std::make_unique<QuantapSRC>();
    converterOwned->outBuffer.assign((size_t)kMaxOutputFrames * 2, 0);
    startDesignThread(converterOwned.get());
    return converterOwned.release();
}

static void destroyRetiredChain(QuantapSRCStream* head) {
    while (head != nullptr) {
        QuantapSRCStream* next = head->nextRetired;
        head->nextRetired = nullptr;
        destroyStream(head);
        head = next;
    }
}

void quantap_src_converter_destroy(QuantapSRC* converter) {
    if (converter == nullptr) return;
    {
        quantap::support::UnfairLockGuard guard(converter->lock);
        converter->alive = false;
        converter->generation += 1;
        converter->hasDesignPair = false;
    }
    stopDesignThread(converter);
    QuantapSRCStream* retiredToFree = nullptr;
    QuantapSRCStream* readyToFree = nullptr;
    QuantapSRCStream* streamToFree = nullptr;
    {
        quantap::support::UnfairLockGuard guard(converter->lock);
        retiredToFree = std::exchange(converter->retired, nullptr);
        readyToFree = std::exchange(converter->ready, nullptr);
        streamToFree = std::exchange(converter->stream, nullptr);
    }
    destroyRetiredChain(retiredToFree);
    destroyStream(readyToFree);
    destroyStream(streamToFree);
    auto owned = std::unique_ptr<QuantapSRC>(converter);
}

void quantap_src_converter_reset(QuantapSRC* converter) {
    if (converter == nullptr) return;
    QuantapSRCStream* retiredToFree = nullptr;
    QuantapSRCStream* readyToFree = nullptr;
    {
        quantap::support::UnfairLockGuard guard(converter->lock);
        // Control may free `ready` / retired. Live `stream` is retired on the pack
        // thread via `resetRequested` so a mid-process pointer stays valid until poll.
        retiredToFree = std::exchange(converter->retired, nullptr);
        readyToFree = std::exchange(converter->ready, nullptr);
        converter->hasDesignPair = false;
        converter->generation += 1;
        converter->resetRequested = true;
    }
    destroyRetiredChain(retiredToFree);
    destroyStream(readyToFree);
}

void quantap_src_converter_prepare(QuantapSRC* converter, double inRate, double outRate) {
    if (converter == nullptr || !quantap_src_supports(inRate, outRate)) return;
    QuantapSRCTable* table = quantap_src_kernel_table_create(inRate, outRate);
    QuantapSRCStream* built = quantap_src_table_stream_create(table);
    if (built != nullptr)
        built->ownsTable = true;
    else
        quantap_src_table_kernel_table_destroy(table);
    QuantapSRCStream* retiredToFree = nullptr;
    QuantapSRCStream* readyToFree = nullptr;
    {
        quantap::support::UnfairLockGuard guard(converter->lock);
        retiredToFree = std::exchange(converter->retired, nullptr);
        readyToFree = std::exchange(converter->ready, built);
        converter->hasDesignPair = true;
        converter->designIn = inRate;
        converter->designOut = outRate;
        converter->generation += 1;
    }
    destroyRetiredChain(retiredToFree);
    destroyStream(readyToFree);
}

void quantap_src_converter_wait(QuantapSRC* converter) {
    if (converter == nullptr) return;
    waitDesignIdle(converter);
}

int quantap_src_converter_resample(
    QuantapSRC* converter,
    const float* interleaved,
    int inFrames,
    double inRate,
    double outRate,
    int32_t* outFrames) {
    if (outFrames) *outFrames = 0;
    if (converter == nullptr || interleaved == nullptr) return quantapSRCResultUnsupported;
    if (!quantap_src_supports(inRate, outRate) || inFrames <= 0) return quantapSRCResultUnsupported;
    QuantapSRCStream* stream = checkoutStream(converter, inRate, outRate);
    if (stream == nullptr) {
        return quantapSRCResultDesigning;
    }
    int produced = quantap_src_stream_process(
        stream, interleaved, inFrames, converter->outBuffer.data(), kMaxOutputFrames);
    if (outFrames) *outFrames = (int32_t)produced;
    return quantapSRCResultFrames;
}

const double* quantap_src_converter_output(const QuantapSRC* converter) {
    return converter ? converter->outBuffer.data() : nullptr;
}

int quantap_src_converter_design_waits(const QuantapSRC* converter) {
    return converter ? converter->designWaits : 0;
}

int quantap_src_converter_latency(const QuantapSRC* converter) {
    if (converter == nullptr || converter->stream == nullptr || converter->stream->table == nullptr) return 0;
    return converter->stream->table->halfWidth;
}

int quantap_src_converter_has_current(const QuantapSRC* converter) {
    return converter != nullptr && converter->stream != nullptr;
}

} // extern "C"
