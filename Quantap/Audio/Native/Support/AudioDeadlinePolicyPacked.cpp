#include "AudioDeadlinePolicyInternal.hpp"
#include <cmath>
#include <cstdio>
#include "PCMRingMeterBridge.h"
#include <memory>
#include <new>
#include <atomic>
#include "AudioTimingAcc.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "QuantapPCMWord.hpp"
#include <CoreAudio/CoreAudioTypes.h>
#include <CoreAudio/HostTime.h>
#include <algorithm>
#include <cstdint>

extern "C" {

static int packedContentDepth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits) {
    (void)always24; // Always-24 widens only at renderer/DAC egress (sink_content_depth).
    int music = tapWidth(musicBits);
    if (dspOn) {
        int ceiling = pcmWidth(rendererMax);
        if (ceiling <= 16) return 16;
        // 32 content only from DSP; 24 when ceiling/manual says 24.
        return quantap_dsp_output_clamp(dspOutputBits, ceiling);
    }
    // Pipe content stays classified: 16 from TAP, 24 from TAP. No mid-pipe widen.
    int ceiling = rendererMax >= 24 ? 24 : 16;
    if (music >= 24) return lesserInt(24, ceiling);
    return lesserInt(music, ceiling);
}

int quantap_packed_content_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits) {
    return packedContentDepth(musicBits, dspOn, always24, rendererMax, dspOutputBits);
}

/// Always-24 / Always-32 widen at renderer, DAC, or HTTP egress only; Always-32 is gated by the lowest fanout ceiling (rendererMax ≥ 32).
int quantap_sink_content_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits,
    int always32) {
    int content = packedContentDepth(musicBits, dspOn, 0, rendererMax, dspOutputBits);
    if (dspOn) return content;
    int ceiling = pcmWidth(rendererMax);
    if (always32 && ceiling >= 32 && content < 32) return 32;
    if (always24 && content <= 16 && ceiling >= 24) return 24;
    return content;
}

int quantap_packed_depth(
    int musicBits,
    int dspOn,
    int always24,
    int rendererMax,
    int dspOutputBits) {
    int content = packedContentDepth(musicBits, dspOn, always24, rendererMax, dspOutputBits);
    if (dspOn) {
        int ceiling = pcmWidth(rendererMax);
        if (ceiling <= 16) return 16;
        return 32;
    }
    int ceiling = rendererMax >= 24 ? 24 : 16;
    if (ceiling <= 16) return content;
    return 32;
}

int quantap_dsp_egress_ring_bytes_per_frame(
    int musicBits,
    int rendererMaxBits,
    int dspOutputBits) {
    const int container =
        quantap_packed_depth(musicBits, 1, 0, rendererMaxBits, dspOutputBits);
    if (container >= 32) {
        return 8;
    }
    if (container <= 16) {
        return 4;
    }
    return 6;
}

int quantap_dsp_egress_deadline_aligned_high(int ringBytesPerFrame, int emitBits) {
    return ringBytesPerFrame >= 8 && emitBits < 32 ? 1 : 0;
}

int quantap_sourcesink_dsp_renderer_ceiling_bits(int endpointBits, int multiplier) {
    const int w = pcmWidth(endpointBits);
    if (multiplier > 1 && w < 24) {
        return 24;
    }
    return w;
}

double quantap_sourcesink_dsp_publish_rate_hz(double parkHz) {
    return parkHz >= quantap_pcm_min_rate() ? parkHz : quantap_pcm_min_rate();
}

int quantap_sourcesink_park_play_ring_bytes_per_frame(int musicBits, int endpointBits) {
    const int rendererMax = quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1);
    const int dspOut = quantap_dsp_output_following(rendererMax);
    const int packed = quantap_packed_depth(musicBits, 0, 0, rendererMax, dspOut);
    if (packed >= 32) {
        return 8;
    }
    if (packed <= 16) {
        return 4;
    }
    return 6;
}

int quantap_sourcesink_park_ring_container_bytes(int musicBits, int endpointBits) {
    const int rendererMax = quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1);
    const int dspOut = quantap_dsp_output_following(rendererMax);
    const int packed = quantap_packed_depth(musicBits, 0, 0, rendererMax, dspOut);
    if (packed >= 32) {
        return 4;
    }
    if (packed <= 16) {
        return 2;
    }
    return 3;
}

int quantap_sourcesink_listen_egress_multiplier(int dspPackedEgress, int settingsMultiplier) {
    if (dspPackedEgress != 0) {
        return settingsMultiplier > 1 ? settingsMultiplier : 1;
    }
    return 1;
}

int quantap_dac_endpoint_container_bytes(int endpointBits) {
    const int w = pcmWidth(endpointBits);
    if (w >= 32) {
        return 4;
    }
    if (w <= 16) {
        return 2;
    }
    return 3;
}

int quantap_packed_hop_code(
    int nativeBits,
    int dspOn,
    int lock24,
    int rendererMax,
    int dspOutputBits) {
    int content = packedContentDepth(nativeBits, dspOn, lock24, rendererMax, dspOutputBits);
    int container = quantap_packed_depth(nativeBits, dspOn, lock24, rendererMax, dspOutputBits);
    if (container >= 32) {
        if (dspOn) {
            if (content >= 32) return 2;
            if (content <= 16) return 0;
            return 1;
        }
        if (content >= 32) return 2;
        if (content <= 16) return 4;
        return 5;
    }
    if (dspOn) {
        if (content >= 32) return 2;
        if (content <= 16) return 0;
        return 1;
    }
    if (content >= 24) return 1;
    if (lock24) return 3;
    return 0;
}

void quantap_stream_format_sanitize(
    double sampleRate, int bitDepth, int channels, int isFloat,
    QuantapStreamFormatFields* out) {
    if (!out) return;
    out->sampleRate = quantap_sanitized_rate(sampleRate, kPCMMinRate);
    out->isFloat = isFloat ? 1 : 0;
    out->bitDepth = out->isFloat ? 32 : pcmWidth(bitDepth);
    if (channels >= 1 && channels <= 8) {
        out->channels = channels < 2 ? 2 : channels;
    } else {
        out->channels = 2;
    }
}

int quantap_stream_bytes_per_frame(int channels, int bitDepth) {
    int ch = channels > 1 ? channels : 1;
    int width = bitDepth / 8;
    if (width < 1) width = 1;
    const int64_t prod = static_cast<int64_t>(ch) * static_cast<int64_t>(width);
    return static_cast<int>(std::min<int64_t>(prod, quantap::pcm::kInt32Max));
}

int quantap_stream_frames_per_second(double sampleRate) {
    const double r = quantap_sanitized_rate(sampleRate, kPCMMinRate);
    return (int)(r + (r >= 0 ? 0.5 : -0.5));
}

void quantap_stream_dlna_mime(
    int bitDepth, int framesPerSecond, int channels, char* buf, int cap) {
    if (!buf || cap <= 0) return;
    std::snprintf(buf, static_cast<size_t>(cap), "audio/L%d;rate=%d;channels=%d",
                  bitDepth, framesPerSecond, channels);
}

} // extern "C"

struct QuantapPCMRingMeter {
    std::atomic<float> ingestSliceL{0};
    std::atomic<float> ingestSliceR{0};
    std::atomic<float> ingestLatchL{0};
    std::atomic<float> ingestLatchR{0};
    std::atomic<float> outputSliceL{0};
    std::atomic<float> outputSliceR{0};
    std::atomic<float> outputLatchL{0};
    std::atomic<float> outputLatchR{0};
};

namespace {

void noteSliceAndLatch(std::atomic<float>& slice, std::atomic<float>& latch, float v) {
    slice.store(v, std::memory_order_relaxed);
    float cur = latch.load(std::memory_order_relaxed);
    while (v > cur && !latch.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
    }
}

void takePair(
    std::atomic<float>& latchL,
    std::atomic<float>& latchR,
    std::atomic<float>& sliceL,
    std::atomic<float>& sliceR,
    float* outL,
    float* outR) {
    const float l = latchL.load(std::memory_order_relaxed);
    const float r = latchR.load(std::memory_order_relaxed);
    latchL.store(sliceL.load(std::memory_order_relaxed), std::memory_order_relaxed);
    latchR.store(sliceR.load(std::memory_order_relaxed), std::memory_order_relaxed);
    *outL = l;
    *outR = r;
}

} // namespace

extern "C" {

QuantapPCMRingMeter* quantap_pcm_ring_meter_create(void) {
    return std::unique_ptr<QuantapPCMRingMeter>(new (std::nothrow) QuantapPCMRingMeter{}).release();
}

void quantap_pcm_ring_meter_destroy(QuantapPCMRingMeter* meter) {
    auto owned = std::unique_ptr<QuantapPCMRingMeter>(meter);
}

void quantap_pcm_ring_meter_reset(QuantapPCMRingMeter* meter) {
    if (meter == nullptr) {
        return;
    }
    meter->ingestSliceL.store(0, std::memory_order_relaxed);
    meter->ingestSliceR.store(0, std::memory_order_relaxed);
    meter->ingestLatchL.store(0, std::memory_order_relaxed);
    meter->ingestLatchR.store(0, std::memory_order_relaxed);
    meter->outputSliceL.store(0, std::memory_order_relaxed);
    meter->outputSliceR.store(0, std::memory_order_relaxed);
    meter->outputLatchL.store(0, std::memory_order_relaxed);
    meter->outputLatchR.store(0, std::memory_order_relaxed);
}

void quantap_pcm_ring_meter_note_ingest(QuantapPCMRingMeter* meter, float l, float r) {
    if (meter == nullptr) {
        return;
    }
    noteSliceAndLatch(meter->ingestSliceL, meter->ingestLatchL, l);
    noteSliceAndLatch(meter->ingestSliceR, meter->ingestLatchR, r);
}

void quantap_pcm_ring_meter_note_output(QuantapPCMRingMeter* meter, float l, float r) {
    if (meter == nullptr) {
        return;
    }
    noteSliceAndLatch(meter->outputSliceL, meter->outputLatchL, l);
    noteSliceAndLatch(meter->outputSliceR, meter->outputLatchR, r);
}

void quantap_pcm_ring_meter_take_ingest(
    QuantapPCMRingMeter* meter, float* outL, float* outR) {
    if (meter == nullptr || outL == nullptr || outR == nullptr) {
        return;
    }
    takePair(meter->ingestLatchL, meter->ingestLatchR, meter->ingestSliceL, meter->ingestSliceR, outL, outR);
}

void quantap_pcm_ring_meter_take_display(
    QuantapPCMRingMeter* meter, float* outL, float* outR) {
    if (meter == nullptr || outL == nullptr || outR == nullptr) {
        return;
    }
    takePair(meter->outputLatchL, meter->outputLatchR, meter->outputSliceL, meter->outputSliceR, outL, outR);
}

void quantap_pcm_ring_meter_peek_ingest_slices(
    QuantapPCMRingMeter* meter, float* outL, float* outR) {
    if (meter == nullptr || outL == nullptr || outR == nullptr) {
        return;
    }
    *outL = meter->ingestSliceL.load(std::memory_order_relaxed);
    *outR = meter->ingestSliceR.load(std::memory_order_relaxed);
}

} // extern "C"

// E2E latency: sparse (pos, captureNs) stamp rides each ring via offerOrigin to DAC output.
namespace {

constexpr int64_t kE2EMaxNs = 2000000000LL;
constexpr double kE2EMaxMs = 2000.0;
constexpr double kE2EStaleS = 4.0;

struct E2EAcc {
    uint32_t seen = 0;
    int armed = 0;
    uint64_t winStart = 0;
    uint32_t count = 0;
    int64_t last = 0;
    int64_t lo = 0;
    int64_t hi = 0;
    int64_t sess = 0;

    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> seq{0};
    std::atomic<uint32_t> pEpoch{0};
    std::atomic<uint64_t> pAt{0};
    std::atomic<int64_t> pLast{0};
    std::atomic<int64_t> pLo{0};
    std::atomic<int64_t> pHi{0};
    std::atomic<int64_t> pSess{0};
};

struct E2ESnap {
    uint32_t epoch = 0;
    uint64_t at = 0;
    int64_t last = 0;
    int64_t lo = 0;
    int64_t hi = 0;
    int64_t sess = 0;
};

alignas(kQuantapCacheLineBytes) E2EAcc gE2E;
alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> gE2EEpoch{1};

void publishE2E(E2EAcc& a, uint64_t nowNs) QUANTAP_RT {
    const uint32_t s = a.seq.load(std::memory_order_relaxed);
    a.seq.store(s + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    a.pEpoch.store(a.seen, std::memory_order_relaxed);
    a.pAt.store(nowNs, std::memory_order_relaxed);
    a.pLast.store(a.last, std::memory_order_relaxed);
    a.pLo.store(a.lo, std::memory_order_relaxed);
    a.pHi.store(a.hi, std::memory_order_relaxed);
    a.pSess.store(a.sess, std::memory_order_relaxed);
    a.seq.store(s + 2u, std::memory_order_release);
}

int readE2E(const E2EAcc& a, E2ESnap* out) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        const uint32_t s1 = a.seq.load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) continue;
        E2ESnap snap;
        snap.epoch = a.pEpoch.load(std::memory_order_relaxed);
        snap.at = a.pAt.load(std::memory_order_relaxed);
        snap.last = a.pLast.load(std::memory_order_relaxed);
        snap.lo = a.pLo.load(std::memory_order_relaxed);
        snap.hi = a.pHi.load(std::memory_order_relaxed);
        snap.sess = a.pSess.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (a.seq.load(std::memory_order_relaxed) == s1) {
            *out = snap;
            return 1;
        }
    }
    return 0;
}

double fixedMs(const QuantapTimingTable* t, int stage) {
    const QuantapTimingRow& r = t->rows[stage];
    return r.present != 0 ? r.latMs : 0.0;
}

} // namespace

uint64_t quantap_timing_stamp_ns(const AudioTimeStamp* ts) QUANTAP_RT {
    if (ts == nullptr || (ts->mFlags & kAudioTimeStampHostTimeValid) == 0 || ts->mHostTime == 0) return 0;
    return AudioConvertHostTimeToNanos(ts->mHostTime);
}

void quantap_timing_e2e_offer(LockFreePCMRingBuffer* ring, uint64_t writtenBefore, uint64_t originNs) QUANTAP_RT {
    if (ring == nullptr || originNs == 0) return;
    if (ring->totalWritten() <= writtenBefore) return;
    ring->offerOrigin(writtenBefore, originNs);
}

int64_t quantap_timing_e2e_take(LockFreePCMRingBuffer* ring, size_t got, int bpf, uint64_t* originNs) QUANTAP_RT {
    if (ring == nullptr || got == 0 || bpf <= 0 || originNs == nullptr) return -1;
    const uint64_t from = ring->lastReadAt();
    uint64_t pos = 0;
    uint64_t ns = 0;
    if (!ring->takeOrigin(from, from + got, &pos, &ns)) return -1;
    *originNs = ns;
    return static_cast<int64_t>((pos - from) / static_cast<uint64_t>(bpf));
}

void quantap_timing_e2e_forward(
    LockFreePCMRingBuffer* ring,
    uint64_t writtenBefore,
    int written,
    int64_t inFrame,
    double ratio,
    int bpf,
    uint64_t originNs) QUANTAP_RT {
    if (ring == nullptr || written <= 0 || inFrame < 0 || bpf <= 0 || !(ratio > 0.0) || originNs == 0) return;
    const int64_t outFrame = std::llround((double)inFrame * ratio);
    const uint64_t pos = writtenBefore + (uint64_t)outFrame * (uint64_t)bpf;
    if (pos >= writtenBefore + (uint64_t)written) return;
    ring->offerOrigin(pos, originNs);
}

int64_t quantap_timing_e2e_ns(uint64_t originNs, uint64_t outNs, int64_t frame, double dacHz) QUANTAP_RT {
    if (originNs == 0 || outNs == 0 || frame < 0 || !(dacHz > 0.0)) return -1;
    const uint64_t at = outNs + (uint64_t)std::llround((double)frame * 1e9 / dacHz);
    if (at < originNs) return -1;
    const uint64_t d = at - originNs;
    if (d > (uint64_t)kE2EMaxNs) return -1;
    return (int64_t)d;
}

void quantap_timing_e2e_dac_read(LockFreePCMRingBuffer* ring, size_t got, int bpf, double dacHz, uint64_t outNs) QUANTAP_RT {
    uint64_t origin = 0;
    const int64_t frame = quantap_timing_e2e_take(ring, got, bpf, &origin);
    if (frame < 0) return;
    const int64_t d = quantap_timing_e2e_ns(origin, outNs, frame, dacHz);
    if (d >= 0) quantap_timing_e2e_note(quantap_now_ns(), d);
}

void quantap_timing_e2e_note(uint64_t nowNs, int64_t e2eNs) QUANTAP_RT {
    if (e2eNs < 0) return;
    E2EAcc& a = gE2E;
    const uint32_t epoch = gE2EEpoch.load(std::memory_order_acquire);
    if (a.seen != epoch) {
        a.seen = epoch;
        a.armed = 0;
        a.count = 0;
        a.sess = 0;
    }
    if (a.armed == 0 || nowNs < a.winStart) {
        a.winStart = nowNs;
        a.armed = 1;
    } else if (a.count > 0 && nowNs - a.winStart >= quantap_timing_window_ns()) {
        publishE2E(a, nowNs);
        a.count = 0;
        a.winStart = nowNs;
    }
    a.last = e2eNs;
    if (a.count == 0 || e2eNs < a.lo) a.lo = e2eNs;
    if (a.count == 0 || e2eNs > a.hi) a.hi = e2eNs;
    if (e2eNs > a.sess) a.sess = e2eNs;
    a.count += 1;
}

void quantap_timing_e2e_reset(void) {
    gE2EEpoch.fetch_add(1, std::memory_order_acq_rel);
}

void quantap_timing_e2e_fill(QuantapTimingTable* out, uint64_t nowNs) {
    if (out == nullptr) return;
    out->e2ePresent = 0;
    E2ESnap snap;
    if (readE2E(gE2E, &snap) == 0) return;
    if (snap.at == 0 || snap.epoch != gE2EEpoch.load(std::memory_order_acquire)) return;
    const double age = nowNs >= snap.at ? (double)(nowNs - snap.at) / 1e9 : 0.0;
    if (age > kE2EStaleS) return;
    // outNs is AUHAL's output time stamp: when the first frame reaches the device, already one
    // safety offset past the IO wake. Only the device and stream latency follow it.
    const double device = std::max(0.0, fixedMs(out, kTStDevice) - quantap_timing_device_safety_ms(out->dacHz));
    const double fixed = fixedMs(out, kTStFIR) + fixedMs(out, kTStLimiter) + device;
    const double ms = (double)snap.last / 1e6 + fixed;
    if (!(ms >= 0.0) || ms > kE2EMaxMs || (double)snap.hi / 1e6 + fixed > kE2EMaxMs) return;
    out->e2ePresent = 1;
    out->e2eMs = ms;
    out->e2eMinMs = (double)snap.lo / 1e6 + fixed;
    out->e2eMaxMs = (double)snap.hi / 1e6 + fixed;
    out->e2eSessMaxMs = (double)snap.sess / 1e6 + fixed;
}
