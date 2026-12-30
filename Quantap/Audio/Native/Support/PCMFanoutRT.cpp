#include "QuantapTestHooks.h"
#include <memory>
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "GridHuntListen.h"
#include "LockFreePCMRingBuffer.hpp"
#include "QuantapHeap.hpp"
#include "QuantapRTLog.h"
#include "RTHandoff.hpp"
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>
#include "QuantapWake.hpp"
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include "PCMFanoutRT.h"
#include "PCMRingSinkRepack.hpp"
#include "QuantapPCMSplice.hpp"
#include "QuantapPCMWord.hpp"
#include <cstdint>

extern "C" {

struct QuantapFanout {
    LockFreePCMRingBuffer* source = nullptr;
    LockFreePCMRingBuffer* http = nullptr;
    std::atomic<int> bpf{4};
    std::atomic<int> chunkFrames{quantap_fanout_max_chunk_frames()};
    std::atomic<int> leadFrames{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> running{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> stop{0};
    /// Dekker pair with `wipeIdle` (seq_cst) so begin never misses an in-flight copy.
    alignas(kQuantapCacheLineBytes) std::atomic<int> wipeBarrier{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> wipeIdle{1};
    alignas(kQuantapCacheLineBytes) std::atomic<int> awaitingIdle{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> dataAsleep{0};
    QuantapWake wipeWake;
    QuantapWake dataWake;
    std::atomic<double> emptySeconds{quantap_fanout_empty_poll_floor_seconds()};
    pthread_t thread{};
    bool threadLive = false;
    QuantapHeapPtr<uint8_t> scratch;
    int scratchBytes = 0;
};

static void quantapFanoutSignalData(QuantapFanout* fan) {
    if (fan == nullptr) return;
    if (fan->dataAsleep.load(std::memory_order_seq_cst) != 0 &&
        fan->dataAsleep.exchange(0, std::memory_order_seq_cst) != 0) {
        fan->dataWake.signal();
    }
}

static void quantapFanoutMarkIdle(QuantapFanout* fan) {
    if (fan == nullptr) return;
    fan->wipeIdle.store(1, std::memory_order_seq_cst);
    if (fan->awaitingIdle.load(std::memory_order_seq_cst) != 0) {
        fan->wipeWake.signal();
    }
}

static int quantapFanoutWipeBarrierRaised(QuantapFanout* fan) {
    return fan != nullptr && fan->wipeBarrier.load(std::memory_order_seq_cst) != 0;
}

static void quantapFanoutPause(QuantapFanout* fan, int usec) {
    const long long ns = static_cast<long long>(std::max(usec, 1)) * 1000LL;
    if (fan->dataWake) {
        (void)fan->dataWake.waitFor(ns);
    } else {
        usleep(static_cast<useconds_t>(std::max(usec, 1)));
    }
}

static int quantapFanoutEmptyUsec(QuantapFanout* fan) {
    const double empty = fan->emptySeconds.load(std::memory_order_relaxed);
    const double seconds = empty > 0 ? empty : quantap_fanout_empty_poll_floor_seconds();
    return quantap_fanout_empty_poll_usec(seconds);
}

static void quantapFanoutForward(LockFreePCMRingBuffer* sink, const uint8_t* bytes, size_t n, int bpf) {
    if (sink == nullptr || n == 0) return;
    (void)sink->writeDropOldest(bytes, n, bpf, sink->producerCeiling());
}

static int quantapFanoutMove(QuantapFanout* fan, int want, int bpf) {
    LockFreePCMRingBuffer::ReadSpans spans;
    const int n = (int)fan->source->claimRead((size_t)want, spans);
    if (n <= 0) return 0;
    if (!quantapFanoutWipeBarrierRaised(fan)) {
        if (fan->source->takeDiscontinuity()) {
            if (fan->http != nullptr) fan->http->markDiscontinuity();
        }
        if (spans.firstBytes % (size_t)bpf == 0) {
            quantapFanoutForward(fan->http, spans.first, spans.firstBytes, bpf);
            quantapFanoutForward(fan->http, spans.second, spans.secondBytes, bpf);
        } else if ((size_t)fan->scratchBytes >= spans.total) {
            std::memcpy(fan->scratch.get(), spans.first, spans.firstBytes);
            std::memcpy(fan->scratch.get() + spans.firstBytes, spans.second, spans.secondBytes);
            quantapFanoutForward(fan->http, fan->scratch.get(), spans.total, bpf);
        }
    }
    fan->source->finishRead(spans);
    return n;
}

static void* quantapFanoutMain(void* arg) {
    auto* fan = static_cast<QuantapFanout*>(arg);
    pthread_setname_np("Quantap.Fanout");
    quantap_prefer_path_worker();
    while (fan->stop.load(std::memory_order_acquire) == 0) {
        if (quantapFanoutWipeBarrierRaised(fan)) {
            quantapFanoutMarkIdle(fan);
            fan->dataAsleep.store(1, std::memory_order_seq_cst);
            if (fan->stop.load(std::memory_order_seq_cst) == 0 && quantapFanoutWipeBarrierRaised(fan)) {
                quantapFanoutPause(fan, quantap_fanout_wipe_barrier_sleep_usec());
            }
            fan->dataAsleep.store(0, std::memory_order_release);
            continue;
        }
        if (fan->running.load(std::memory_order_acquire) == 0) {
            quantapFanoutMarkIdle(fan);
            fan->dataAsleep.store(1, std::memory_order_seq_cst);
            if (fan->stop.load(std::memory_order_seq_cst) == 0 &&
                fan->running.load(std::memory_order_seq_cst) == 0) {
                if (fan->dataWake) {
                    fan->dataWake.wait();
                } else {
                    quantapFanoutPause(fan, quantap_fanout_idle_sleep_usec());
                }
            }
            fan->dataAsleep.store(0, std::memory_order_release);
            continue;
        }
        // Drop pack/DSP egress while hunt is gated so HTTP never ships SRC PCM while DAC is silent.
        if (quantap_audio_hunt_egress_gated()) {
            if (fan->source != nullptr) fan->source->drop(fan->source->availableBytes());
            quantapFanoutMarkIdle(fan);
            fan->dataAsleep.store(1, std::memory_order_seq_cst);
            if (fan->stop.load(std::memory_order_seq_cst) == 0 &&
                fan->running.load(std::memory_order_seq_cst) != 0 &&
                !quantapFanoutWipeBarrierRaised(fan)) {
                quantapFanoutPause(fan, quantap_fanout_idle_sleep_usec());
            }
            fan->dataAsleep.store(0, std::memory_order_release);
            continue;
        }
        int bpf = std::max(fan->bpf.load(std::memory_order_acquire), 1);
        int chunk = std::max(fan->chunkFrames.load(std::memory_order_acquire), 1);
        int leadFrames = std::max(fan->leadFrames.load(std::memory_order_acquire), 0);
        int leadBytes = leadFrames * bpf;
        if (fan->source != nullptr) {
            fan->source->setConsumerFloor(quantap_ring_consumer_floor_frames(leadFrames, chunk) * bpf);
        }
        int avail = fan->source != nullptr ? (int)fan->source->availableBytes() : 0;
        int readable = avail - leadBytes;
        if (readable <= 0) {
            quantapFanoutMarkIdle(fan);
            fan->dataAsleep.store(1, std::memory_order_seq_cst);
            std::atomic_thread_fence(std::memory_order_seq_cst);
            const int availNow = fan->source != nullptr ? (int)fan->source->availableBytes() : 0;
            if (fan->stop.load(std::memory_order_seq_cst) == 0 &&
                fan->running.load(std::memory_order_seq_cst) != 0 &&
                !quantapFanoutWipeBarrierRaised(fan) &&
                availNow - leadBytes <= 0) {
                quantapFanoutPause(fan, quantapFanoutEmptyUsec(fan));
            }
            fan->dataAsleep.store(0, std::memory_order_release);
            continue;
        }
        int want = std::min(fan->scratchBytes, std::min(bpf * chunk, readable));
        want = (want / bpf) * bpf;
        fan->wipeIdle.store(0, std::memory_order_seq_cst);
        int n = 0;
        if (want > 0 && fan->running.load(std::memory_order_seq_cst) != 0 &&
            !quantapFanoutWipeBarrierRaised(fan)) {
            n = quantapFanoutMove(fan, want, bpf);
        }
        quantapFanoutMarkIdle(fan);
        if (n > 0) continue;
        fan->dataAsleep.store(1, std::memory_order_seq_cst);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const int availNow = fan->source != nullptr ? (int)fan->source->availableBytes() : 0;
        if (fan->stop.load(std::memory_order_seq_cst) == 0 &&
            fan->running.load(std::memory_order_seq_cst) != 0 &&
            !quantapFanoutWipeBarrierRaised(fan) &&
            availNow - leadBytes <= 0) {
            quantapFanoutPause(fan, quantapFanoutEmptyUsec(fan));
        }
        fan->dataAsleep.store(0, std::memory_order_release);
    }
    quantapFanoutMarkIdle(fan);
    return nullptr;
}

static void quantapFanoutAwaitIdle(QuantapFanout* fan) {
    fan->awaitingIdle.fetch_add(1, std::memory_order_seq_cst);
    quantapFanoutSignalData(fan);
    while (fan->wipeIdle.load(std::memory_order_seq_cst) == 0) {
        if (fan->wipeWake) {
            (void)fan->wipeWake.waitFor(static_cast<int64_t>(quantap_fanout_idle_sleep_usec()) * 1000LL);
        } else {
            usleep(quantap_fanout_wipe_barrier_sleep_usec());
        }
    }
    fan->awaitingIdle.fetch_sub(1, std::memory_order_seq_cst);
}

QuantapFanout* quantap_fanout_create(void* source, void* http) {
    auto fanOwned = std::unique_ptr<QuantapFanout>(new (std::nothrow) QuantapFanout());
    if (fanOwned == nullptr) return nullptr;
    QuantapFanout* fan = fanOwned.get();
    fan->source = (LockFreePCMRingBuffer*)source;
    fan->http = (LockFreePCMRingBuffer*)http;
    fan->scratchBytes = quantap_fanout_max_chunk_frames() * quantap_fanout_scratch_chunk_multiplier();
    fan->scratch = quantapHeapCalloc<uint8_t>((size_t)fan->scratchBytes);
    if (fan->scratch == nullptr) {
        fan->scratchBytes = 0;
        return nullptr;
    }
    prefaultBytes(fan->scratch.get(), static_cast<size_t>(fan->scratchBytes));
    fan->wipeWake.open();
    fan->dataWake.open();
    if (pthread_create(&fan->thread, nullptr, quantapFanoutMain, fan) == 0) {
        fan->threadLive = true;
    }
    return fanOwned.release();
}

void quantap_fanout_set_lead_frames(QuantapFanout* fan, int frames) QUANTAP_RT {
    if (fan == nullptr) return;
    fan->leadFrames.store(std::max(frames, 0), std::memory_order_release);
}

void quantap_fanout_set_format(
    QuantapFanout* fan,
    int bytesPerFrame,
    int chunkFrames,
    double emptySeconds) QUANTAP_RT {
    if (fan == nullptr) return;
    fan->bpf.store(std::max(bytesPerFrame, 1), std::memory_order_release);
    fan->chunkFrames.store(std::max(chunkFrames, 1), std::memory_order_release);
    fan->emptySeconds.store(
        emptySeconds > 0 ? emptySeconds : quantap_fanout_empty_poll_floor_seconds(), std::memory_order_relaxed);
}

void quantap_fanout_start(QuantapFanout* fan) {
    if (fan == nullptr) return;
    if (fan->source != nullptr && fan->dataWake) {
        fan->source->setConsumerWake(&fan->dataWake, &fan->dataAsleep);
    }
    fan->running.store(1, std::memory_order_seq_cst);
    quantapFanoutSignalData(fan);
}

void quantap_fanout_stop(QuantapFanout* fan) {
    if (fan == nullptr) return;
    fan->running.store(0, std::memory_order_seq_cst);
    quantapFanoutAwaitIdle(fan);
    if (fan->source != nullptr) fan->source->setConsumerWake(nullptr);
}

int quantap_fanout_is_running(const QuantapFanout* fan) QUANTAP_RT {
    return fan != nullptr && fan->running.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

void quantap_fanout_begin_wipe_barrier(QuantapFanout* fan) {
    if (fan == nullptr) return;
    fan->wipeBarrier.store(1, std::memory_order_seq_cst);
    quantapFanoutAwaitIdle(fan);
}

void quantap_fanout_end_wipe_barrier(QuantapFanout* fan) {
    if (fan == nullptr) return;
    fan->wipeBarrier.store(0, std::memory_order_seq_cst);
    quantapFanoutSignalData(fan);
}

void quantap_fanout_destroy(QuantapFanout* fan) {
    if (fan == nullptr) return;
    fan->running.store(0, std::memory_order_seq_cst);
    fan->stop.store(1, std::memory_order_seq_cst);
    quantapFanoutSignalData(fan);
    if (fan->threadLive) pthread_join(fan->thread, nullptr);
    if (fan->source != nullptr) fan->source->setConsumerWake(nullptr);
    fan->dataWake.close();
    fan->wipeWake.close();
    auto owned = std::unique_ptr<QuantapFanout>(fan);
}

#if QUANTAP_TEST_HOOKS
static void* feederRealtimeMain(void* arg) {
    auto* code = static_cast<int*>(arg);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    *code = quantap_prefer_feeder();
    return nullptr;
}
#endif // QUANTAP_TEST_HOOKS

#if QUANTAP_TEST_HOOKS
int quantap_wake_exercise(void) {
    int feeder = -1;
    pthread_t feederThread{};
    if (pthread_create(&feederThread, nullptr, feederRealtimeMain, &feeder) != 0) return 7;
    pthread_join(feederThread, nullptr);
    if (feeder != 0) return 100 + feeder;
    QuantapWake wake;
    wake.signal();
    wake.wait();
    if (wake.waitFor(-1)) return 1;
    if (!wake.open()) return 2;
    if (!wake.open()) return 3;
    if (wake.waitFor(1000000LL)) return 4;
    wake.signal();
    if (!wake.waitFor(20000000LL)) return 5;
    wake.signal();
    wake.wait();
    wake.close();
    wake.close();
    wake.signal();
    if (wake.waitFor(0)) return 6;
    return 0;
}
#endif // QUANTAP_TEST_HOOKS

} // extern "C"

extern "C" {

/// Probe up to 32 evenly spaced frames for meter peaks. Skipped entirely
/// when neither peak is wanted.
static void quantapProbePeaks(
    const uint8_t* base, int n, int bpf, int channels, int bits, int isFloat, float* peakL, float* peakR) QUANTAP_RT {
    if (peakL == nullptr && peakR == nullptr) return;
    const int frames = bpf > 0 ? n / bpf : 0;
    if (frames <= 0) return;
    const int bytesPerSample = std::max(bits > 0 ? (bits + 7) / 8 : bpf, 1);
    const int word = std::min(bytesPerSample, 4);
    const int probes = std::min(32, frames);
    float l = 0, r = 0;
    for (int probe = 0; probe < probes; probe++) {
        const int at = std::min(frames - 1, (probe * frames) / probes) * bpf;
        const float left = at + bytesPerSample <= n ? quantap::pcm::loadUnit(base + at, word, isFloat) : 0.f;
        const int atR = at + bytesPerSample;
        const float right = channels > 1 ? (atR + bytesPerSample <= n ? quantap::pcm::loadUnit(base + atR, word, isFloat) : 0.f)
                                         : left;
        l = std::max(l, std::fabs(left));
        r = std::max(r, std::fabs(right));
    }
    if (peakL) *peakL = l;
    if (peakR) *peakR = r;
}

} // extern "C"

void quantapRingDeclickRead(
    LockFreePCMRingBuffer* pcm, uint8_t* dest, int n, int bpf, int channels, int isFloat, bool spliced) QUANTAP_RT {
    const int ch = std::max(channels, 1);
    if (bpf <= 0 || bpf % ch != 0) return;
    const quantap::pcm::SpliceFormat f{ch, bpf / ch, isFloat && bpf / ch >= 4 ? 1 : 0};
    if (f.bytes < 2 || f.bytes > 4) return;
    const int frames = n / bpf;
    if (frames <= 0) return;
    double* last = pcm->consumerLastFrame();
    if (spliced && !quantap::pcm::spliceFadeRemoved()) {
        LockFreePCMRingBuffer::Format fmt;
        (void)pcm->tryLoadFormat(fmt);
        quantap::pcm::spliceDeclickHead(dest, frames, f, last, quantap::pcm::spliceRampFrames(fmt.sampleRate));
    }
    quantap::pcm::spliceCaptureLast(dest, frames, f, last);
}

extern "C" {

int quantap_pcm_ring_read(
    void* ring,
    void* dest,
    int maxLength,
    int bytesPerFrame,
    int channels,
    int bits,
    int isFloat,
    float* peakL,
    float* peakR) QUANTAP_RT {
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    auto* pcm = (LockFreePCMRingBuffer*)ring;
    if (pcm == nullptr || dest == nullptr || maxLength <= 0 || bytesPerFrame <= 0) return 0;
    int avail = (int)pcm->availableBytes();
    int want = (std::min(maxLength, avail) / bytesPerFrame) * bytesPerFrame;
    if (want <= 0) return 0;
    const bool spliced = pcm->takeDiscontinuity();
    int n = (int)pcm->read(dest, (size_t)want);
    if (n <= 0) {
        if (spliced) pcm->markDiscontinuity();
        return 0;
    }
    quantapRingDeclickRead(pcm, (uint8_t*)dest, n, bytesPerFrame, channels, isFloat, spliced);
    quantapProbePeaks((const uint8_t*)dest, n, bytesPerFrame, channels, bits, isFloat, peakL, peakR);
    return n;
}

int quantap_pcm_ring_write(
    void* ring,
    const void* bytes,
    int length,
    int bytesPerFrame,
    int channels,
    int bits,
    int isFloat,
    int* dropped,
    float* peakL,
    float* peakR) QUANTAP_RT {
    if (dropped) *dropped = 0;
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    auto* pcm = (LockFreePCMRingBuffer*)ring;
    if (pcm == nullptr || bytes == nullptr || length <= 0 || bytesPerFrame <= 0) return 0;
    bool didDrop = false;
    int n = (int)pcm->writeDropOldest(bytes, (size_t)length, bytesPerFrame, pcm->producerCeiling(), &didDrop);
    if (dropped) *dropped = didDrop ? 1 : 0;
    if (n <= 0) return 0;
    quantapProbePeaks((const uint8_t*)bytes, n, bytesPerFrame, channels, bits, isFloat, peakL, peakR);
    return n;
}

} // extern "C"

/// HTTP sink read: left-justifies input and narrows with exact rounding (no dither).
extern "C" {

int quantap_pcm_ring_read_sink(
    void* ring,
    void* dest,
    int maxLength,
    int ringBytesPerFrame,
    int outBytesPerFrame,
    int channels,
    int outBits,
    int isFloat,
    float* peakL,
    float* peakR) {
    if (ringBytesPerFrame <= 0 || outBytesPerFrame <= 0) return 0;
    const int ch = std::max(channels, 1);
    const int ringBps = std::min(ringBytesPerFrame / ch, 4);
    const int outBps = outBytesPerFrame / ch;
    const quantap::pcm::WordGrid grid = quantap::pcm::sinkGrid(outBps, outBits);
    if (isFloat && ringBytesPerFrame == outBytesPerFrame) {
        return quantap_pcm_ring_read(
            ring, dest, maxLength, outBytesPerFrame, channels, outBits, isFloat, peakL, peakR);
    }
    if (ringBytesPerFrame == outBytesPerFrame && ringBps >= 2 && outBps == ringBps && grid.bytes == outBps &&
        grid.shift == 0 && grid.bits == 8 * outBps) {
        return quantap_pcm_ring_read(
            ring, dest, maxLength, outBytesPerFrame, channels, grid.bits, isFloat, peakL, peakR);
    }
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    auto* pcm = (LockFreePCMRingBuffer*)ring;
    if (pcm == nullptr || dest == nullptr || maxLength <= 0) return 0;
    if (ringBps < 2 || outBps < 2) return 0;
    const int maxFrames = maxLength / outBytesPerFrame;
    if (maxFrames <= 0) return 0;
    const int availFrames = (int)(pcm->availableBytes() / (size_t)ringBytesPerFrame);
    const int frames = std::min(maxFrames, availFrames);
    if (frames <= 0) return 0;
    // TLS owned by LockFreePCMRingBuffer (pre-sized on the HTTP pump thread).
    const size_t need = (size_t)frames * (size_t)ringBytesPerFrame;
    uint8_t* scratch = quantap_pcm_ring_sink_scratch_ensure(need);
    if (scratch == nullptr) return 0;
    const bool spliced = pcm->takeDiscontinuity();
    const int got = (int)pcm->read(scratch, need);
    const int gotFrames = got / ringBytesPerFrame;
    if (gotFrames <= 0) {
        if (spliced) pcm->markDiscontinuity();
        return 0;
    }
    quantapRingDeclickRead(pcm, scratch, gotFrames * ringBytesPerFrame, ringBytesPerFrame, ch, isFloat, spliced);
    const bool wantPeaks = peakL != nullptr || peakR != nullptr;
    const bool tightRing = ringBytesPerFrame == ringBps * ch;
    const bool published = pcm->hasPublishedFormat();
    const double ringRate = published ? pcm->sinkConsumerSampleRate(spliced) : 0.0;
    const bool liveNarrowing =
        published && grid.bits < 32 &&
        (isFloat != 0 ||
         (8 * ringBps > grid.bits &&
          (!tightRing || quantap::pcm::hasPrecisionBelowBits(
                             scratch, static_cast<size_t>(gotFrames) * static_cast<size_t>(ch), ringBps, grid.bits))));
    if (!liveNarrowing) {
        pcm->sinkPsycho16().resetPsycho16();
    }
    quantap::HPTPDF* sinkDither = liveNarrowing ? &pcm->sinkDither() : nullptr;
    quantap::Psycho16Shaper* sinkPsycho = (liveNarrowing && ch <= 2) ? &pcm->sinkPsycho16() : nullptr;
    auto* out = (uint8_t*)dest;
    int32_t l = 0, r = 0;
    if (!pcm_ring_sink::repackTight(
            scratch, out, gotFrames, ringBytesPerFrame, outBytesPerFrame, ch, ringBps, outBps, grid, isFloat, wantPeaks, l, r, sinkDither, sinkPsycho, ringRate)) {
        for (int f = 0; f < gotFrames; f++) {
            const uint8_t* inFrame = scratch + (size_t)f * (size_t)ringBytesPerFrame;
            uint8_t* outFrame = out + (size_t)f * (size_t)outBytesPerFrame;
            for (int c = 0; c < ch; c++) {
                const uint8_t* samplePtr = inFrame + c * (ringBytesPerFrame / ch);
                int32_t lj = 0;
                if (isFloat != 0 && ringBps >= 4) {
                    const double v = std::clamp<double>(quantap::pcm::loadUnit(samplePtr, ringBps, 1), -1.0, 1.0);
                    lj = quantap::pcm::quantizeGrid(v * quantap::pcm::kInt32FullScale, 32);
                } else {
                    lj = quantap::pcm::loadLJ(samplePtr, ringBps);
                }
                pcm_ring_sink::storeSampleFromLJ(
                    outFrame + c * outBps, lj, grid, sinkDither, sinkPsycho, ringRate, c);
                if (!wantPeaks) continue;
                const int32_t mag = lj == quantap::pcm::kInt32Min ? quantap::pcm::kInt32Max : std::abs(lj);
                if (c == 0) {
                    l = std::max(l, mag);
                } else if (c == 1) {
                    r = std::max(r, mag);
                }
            }
        }
    }
    const float lf = (float)((double)l * quantap::pcm::kLJUnit);
    const float rf = (float)((double)r * quantap::pcm::kLJUnit);
    if (peakL) *peakL = lf;
    if (peakR) *peakR = ch > 1 ? rf : lf;
    return gotFrames * outBytesPerFrame;
}

} // extern "C"

namespace {
thread_local std::vector<uint8_t> gSinkScratch;
} // namespace

extern "C" {

int quantap_pcm_ring_sink_scratch_arm_bytes(void) {
    return 4096 * 32;
}

void quantap_pcm_ring_sink_scratch_reserve(int bytes) {
    if (bytes <= 0) return;
    const size_t want = static_cast<size_t>(bytes);
    if (gSinkScratch.capacity() < want) gSinkScratch.reserve(want);
    if (gSinkScratch.size() < want) gSinkScratch.resize(want);
}

int quantap_pcm_ring_sink_scratch_capacity(void) {
    return static_cast<int>(gSinkScratch.capacity());
}

uint8_t* quantap_pcm_ring_sink_scratch_ensure(size_t need) {
    if (need > gSinkScratch.capacity()) return nullptr;
    if (gSinkScratch.size() < need) gSinkScratch.resize(need);
    return gSinkScratch.data();
}

} // extern "C"

extern "C" void quantap_pcm_splice_fade_remove_set(int remove) {
    quantap::pcm::setSpliceFadeRemoved(remove);
}

extern "C" int quantap_pcm_splice_fade_remove_get(void) {
    return quantap::pcm::spliceFadeRemoved() ? 1 : 0;
}

extern "C" void quantap_pcm_output_fade_in_ms_set(int ms) {
    quantap::pcm::setOutputFadeInMs(ms);
}

extern "C" int quantap_pcm_output_fade_in_ms_get(void) {
    return quantap::pcm::outputFadeInMs();
}

extern "C" void quantap_pcm_output_fade_out_ms_set(int ms) {
    quantap::pcm::setOutputFadeOutMs(ms);
}

extern "C" int quantap_pcm_output_fade_out_ms_get(void) {
    return quantap::pcm::outputFadeOutMs();
}

extern "C" int quantap_pcm_output_fade_frames_for_ms(int ms, double sampleRate) {
    return quantap::pcm::outputFadeFramesForMs(ms, sampleRate);
}
