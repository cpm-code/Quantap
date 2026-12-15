#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"
#include "MixPlaybackDoor.h"
#include "SourceToSinkHTTPFeed.hpp"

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
#include <arm_neon.h>

#include "TapPath.h"
#include "TapGridConvert.hpp"
#include "TapPathInternal.hpp"
#include "HALPressureDoor.h"

extern "C" uint64_t quantap_tap_path_cadence_encode(double hz, int lost) {
    double use = 0;
    // +inf passes `hz > 0` and would land as a multi-gigahertz measurement.
    if (!std::isfinite(hz)) {
        lost = 1;
    } else if (hz > 0) {
        use = hz;
    }
    double milli = std::min(use * 1000.0, (double)kCadenceMilliMask);
    uint64_t bits = (uint64_t)std::llround(milli) & kCadenceMilliMask;
    if (lost) bits |= kCadenceLostBit;
    return bits;
}

uint64_t cadenceWord(double hz, int lost) {
    return quantap_tap_path_cadence_encode(hz, lost);
}

double inputRate(double mix, double tap, int armed) {
    if (armed && mix >= kPCMMinRate) return mix;
    if (mix >= kPCMMinRate && tap >= kPCMMinRate && quantap_hal_rate_matches(mix, tap) == 0) return tap;
    if (mix >= kPCMMinRate) return mix;
    if (tap >= kPCMMinRate) return tap;
    return 0;
}

/// Hunt / cadence pack identity = Mix-side integer pipe (pre-DSP). Mix×L outRate is not packHz.
double huntPackHz(const QuantapTapPathPlan& plan) {
    const int hop = plan.processHop != 0 ? plan.processHop : (plan.dspOn ? 2 : 0);
    if (hop == 1 || hop == 2) {
        // Prefer mixRate: with dspRate=outRate (Mix×L) packAtCandidate never matches the Mix candidate, so Start is silent.
        if (plan.mixRate >= kPCMMinRate) return plan.mixRate;
        if (plan.dspRate >= kPCMMinRate) return plan.dspRate;
        return 0;
    }
    return plan.outRate;
}

bool cadenceAllows(double measured, double packHz, int lost) {
    if (packHz < kPCMMinRate) return false;
    if (lost) return false;
    // Unread (≤ 0) allows pack. In-band under 44.1 packs; 8–32 kHz does not.
    if (!std::isfinite(measured) || measured <= 0.0) return true;
    return std::fabs(measured - packHz) <= packHz * kPCMCadenceTolerance;
}

bool ringWrite(LockFreePCMRingBuffer* ring, const void* bytes, int length, int bpf, int ceiling, uint32_t gen) {
    if (ring == nullptr || length <= 0) return true;
    bool refused = false;
    (void)ring->writeDropOldestGen(bytes, (size_t)length, bpf, ceiling, gen, true, nullptr, &refused);
    // A stale-generation write is not audio for this plan: do not mirror it either.
    if (!refused) quantap_source_to_sink_http_feed_from_ring(ring, bytes, length, bpf, ceiling);
    return !refused;
}

bool healthEmpty(const QuantapTapPath* path) {
    return path->healthRead.load(std::memory_order_acquire) == path->healthWrite.load(std::memory_order_acquire);
}

static void drainSide(QuantapTapPath* path) {
    for (;;) {
        for (;;) {
            int r = path->healthRead.load(std::memory_order_relaxed);
            int w = path->healthWrite.load(std::memory_order_acquire);
            if (r == w) break;
            QuantapTapPath::HealthSample sample = path->healthSlots[r];
            path->healthRead.store((r + 1) % QuantapTapPath::kHealthSlots, std::memory_order_release);
            QuantapTapIOHealthFn fn = path->ioHealthFn.load(std::memory_order_acquire);
            if (fn != nullptr && sample.frames > 0) {
                fn(path->ioHealthCtx.load(std::memory_order_relaxed), sample.frames, sample.rate, sample.totalNs, sample.gridNs, sample.huntNs, sample.ingestOn);
            }
        }
        int bits = path->sidePending.exchange(0, std::memory_order_acq_rel);
#if QUANTAP_TEST_HOOKS
        if (bits & 1) path->testSideParkWakes.fetch_add(1, std::memory_order_relaxed);
        if (bits & 2) path->testSideApplyWakes.fetch_add(1, std::memory_order_relaxed);
#endif
        QuantapGridHuntWakeFn wake = path->huntWake.load(std::memory_order_acquire);
        if (wake != nullptr) {
            void* ctx = path->huntWakeCtx.load(std::memory_order_relaxed);
            if (bits & 1) wake(ctx, 0);
            if (bits & 2) wake(ctx, 1);
        }
        uint64_t seq = path->sideSeq.load(std::memory_order_acquire);
        if (healthEmpty(path) && path->sidePending.load(std::memory_order_acquire) == 0) {
            path->sideSeen.store(seq, std::memory_order_release);
            if (path->sideSeq.load(std::memory_order_acquire) == seq && healthEmpty(path) && path->sidePending.load(std::memory_order_acquire) == 0) {
                return;
            }
        }
    }
}

static void* sideMain(void* arg) {
    auto* path = static_cast<QuantapTapPath*>(arg);
    pthread_setname_np("Quantap.TAPSide");
    for (;;) {
        path->sideWake.wait();
        drainSide(path);
        if (!path->sideRunning.load(std::memory_order_acquire)) {
            drainSide(path);
            break;
        }
    }
    return nullptr;
}

void startSide(QuantapTapPath* path) {
    if (!path->sideWake.open()) return;
    path->sideRunning.store(1, std::memory_order_release);
    path->sideThreadLive.store(1, std::memory_order_seq_cst);
    if (pthread_create(&path->sideThread, nullptr, sideMain, path) != 0) {
        path->sideThreadLive.store(0, std::memory_order_seq_cst);
        path->sideRunning.store(0, std::memory_order_release);
        path->sideWake.close();
        return;
    }
    if (path->gridHunt != nullptr && path->gridHuntLeaseHeld.exchange(1, std::memory_order_acq_rel) == 0) {
        quantap_grid_hunt_lease(path->gridHunt, 1);
    }
}

void stopSide(QuantapTapPath* path) {
    path->huntWake.store(nullptr, std::memory_order_release);
    path->ioHealthFn.store(nullptr, std::memory_order_release);
    if (path->sideThreadLive.load(std::memory_order_acquire) == 0) return;
    path->sideRunning.store(0, std::memory_order_release);
    path->sideWake.signal();
    pthread_join(path->sideThread, nullptr);
    path->sideThreadLive.store(0, std::memory_order_seq_cst);
    // Keep sideWake open while pack threads may still signal it; quantap_tap_path_destroy closes it after readers drain.
    if (path->gridHunt != nullptr &&
        path->packThreadsLive.load(std::memory_order_seq_cst) == 0 &&
        path->gridHuntLeaseHeld.exchange(0, std::memory_order_acq_rel) == 1) {
        quantap_grid_hunt_lease(path->gridHunt, 0);
    }
}

void postSideHunt(QuantapTapPath* path, int kind) {
    if (path == nullptr || path->sideRunning.load(std::memory_order_acquire) == 0) return;
    path->sidePending.fetch_or(kind == 0 ? 1 : 2, std::memory_order_release);
    path->sideSeq.fetch_add(1, std::memory_order_release);
    path->sideWake.signal();
}

static void fillTapDisplay(QuantapTapPath* path, const TapIOHealthStages& stages) QUANTAP_RT {
    QuantapTimingAcc& acc = path->timingPack;
    QuantapTimingTapDisplay& d = path->ioTiming;
    if (acc.calls == 1) {
        d.convertSumNs = stages.convertNs;
        d.stereoSumNs = stages.stereoNs;
    } else {
        d.convertSumNs += stages.convertNs;
        d.stereoSumNs += stages.stereoNs;
    }
    const double inv = acc.calls > 0 ? 1.0 / (double)acc.calls : 0;
    const double period = (double)acc.periodNs;
    const double usage = period > 0 && acc.calls > 0 ? (double)acc.threadSumNs * inv / period : 0;
    const double peak = period > 0 ? (double)acc.threadSessMaxNs / period : 0;
    d.usage.store(quantap_hal_io_usage_clamped(usage), std::memory_order_relaxed);
    d.peak.store(quantap_hal_io_usage_clamped(peak), std::memory_order_relaxed);
    d.totalUs.store((double)acc.threadSumNs * inv / 1000.0, std::memory_order_relaxed);
    d.gridUs.store((double)acc.sumNs[kTStGrid] * inv / 1000.0, std::memory_order_relaxed);
    d.huntUs.store((double)acc.sumNs[kTStHunt] * inv / 1000.0, std::memory_order_relaxed);
    d.convertUs.store((double)d.convertSumNs * inv / 1000.0, std::memory_order_relaxed);
    d.stereoUs.store((double)d.stereoSumNs * inv / 1000.0, std::memory_order_relaxed);
    d.writeUs.store((double)acc.sumNs[kTStTapRing] * inv / 1000.0, std::memory_order_relaxed);
    d.packUs.store((double)(d.convertSumNs + d.stereoSumNs + acc.sumNs[kTStTapRing]) * inv / 1000.0,
                   std::memory_order_relaxed);
}

// Stereo pack time is folded into kTStConvert; ioTiming still splits stereoPackUs.
static void noteIOHealth(
    QuantapTapPath* path,
    int frames,
    double rate,
    const TapIOHealthStages& stages,
    int ingestOn,
    uint64_t nowNs) QUANTAP_RT {
    const double safeRate = rate >= 1.0 ? rate : kPCMRate48000;
    const uint64_t periodNs = quantap_timing_period_ns(frames, safeRate);
    int64_t waitNs = 0;
    if (path->packHandoff != nullptr && path->packHandoffSlot >= 0 && path->packHandoffSlot < kTapSlots) {
        const uint64_t stamp = path->packHandoff->slots[path->packHandoffSlot].stampNs;
        if (stamp != 0 && nowNs >= stamp) waitNs = (int64_t)(nowNs - stamp);
    }
    uint64_t stageNs[kTStCount] = {};
    stageNs[kTStGrid] = stages.gridNs;
    stageNs[kTStHunt] = stages.huntNs;
    stageNs[kTStConvert] = stages.convertNs + stages.stereoNs;
    stageNs[kTStTapRing] = stages.writeNs;
    quantap_timing_note(
        &path->timingPack, nowNs, periodNs, frames, stageNs, waitNs, 1, stages.totalNs);
    fillTapDisplay(path, stages);
    path->ioCallbacks.fetch_add(1, std::memory_order_relaxed);
    path->ioIngestOn.store(ingestOn != 0 ? 1 : 0, std::memory_order_relaxed);
    path->ioBufferFrames.store(frames, std::memory_order_relaxed);
}

// End-to-end: stamp this buffer's first frame on each ring it wrote with its TAP capture time.
static void offerE2E(const QuantapTapPath* path, const QuantapTapPathPlan& plan, uint64_t ingressW0, uint64_t egressW0) QUANTAP_RT {
    if (path->packHandoff == nullptr || path->packHandoffSlot < 0 || path->packHandoffSlot >= kTapSlots) return;
    const uint64_t origin = path->packHandoff->slots[path->packHandoffSlot].captureNs;
    quantap_timing_e2e_offer(static_cast<LockFreePCMRingBuffer*>(plan.ingressRing), ingressW0, origin);
    if (plan.egressRing != plan.ingressRing) quantap_timing_e2e_offer(static_cast<LockFreePCMRingBuffer*>(plan.egressRing), egressW0, origin);
}

TapIOHealthEmit::~TapIOHealthEmit() {
    if (path != nullptr && plan != nullptr) offerE2E(path, *plan, ingressW0, egressW0);
    if (!active || path == nullptr || plan == nullptr || frames <= 0) return;
    double rate = inputRate(plan->mixRate, plan->tapRate, plan->ioStartArmed);
    if (rate < kPCMMinRate) rate = plan->outRate;
    if (rate < kPCMMinRate) rate = kPCMRate48000;
    TapIOHealthStages stages;
    stages.totalNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - bufStart;
    stages.gridNs = gridNs;
    stages.huntNs = path->huntNsThisBuffer;
    stages.convertNs = convertNs;
    stages.stereoNs = stereoNs;
    stages.writeNs = writeNs;
    postSideHealth(path, frames, rate, stages, plan->ingestOn, bufStart);
    const int hop = plan->processHop != 0 ? plan->processHop : (plan->dspOn ? 2 : 0);
    path->ioWriteSkip.store(writeSkip, std::memory_order_relaxed);
    path->ioProcessHop.store(hop, std::memory_order_relaxed);
    path->ioIsFloat.store(plan->isFloat, std::memory_order_relaxed);
    path->ioContainerBytes.store(plan->containerBytes, std::memory_order_relaxed);
}

void postSideHealth(
    QuantapTapPath* path,
    int frames,
    double rate,
    const TapIOHealthStages& stages,
    int ingestOn,
    uint64_t nowNs) {
    if (path == nullptr || frames <= 0) return;
    noteIOHealth(path, frames, rate, stages, ingestOn, nowNs != 0 ? nowNs : quantap_now_ns());
    if (path->sideRunning.load(std::memory_order_acquire) == 0 ||
        path->ioHealthFn.load(std::memory_order_acquire) == nullptr) return;
    int w = path->healthWrite.load(std::memory_order_relaxed);
    int next = (w + 1) % QuantapTapPath::kHealthSlots;
    if (next == path->healthRead.load(std::memory_order_acquire)) {
        path->sideWake.signal();
        return;
    }
    QuantapTapPath::HealthSample sample;
    sample.frames = frames;
    sample.rate = rate;
    sample.totalNs = stages.totalNs;
    sample.gridNs = stages.gridNs;
    sample.huntNs = stages.huntNs;
    sample.convertNs = stages.convertNs;
    sample.stereoNs = stages.stereoNs;
    sample.writeNs = stages.writeNs;
    sample.ingestOn = ingestOn;
    path->healthSlots[w] = sample;
    path->healthWrite.store(next, std::memory_order_release);
    path->sideSeq.fetch_add(1, std::memory_order_release);
    path->sideWake.signal();
}

void markIngestDiscontinuity(const QuantapTapPathPlan& plan) {
    auto* ingress = static_cast<LockFreePCMRingBuffer*>(plan.ingressRing);
    auto* egress = static_cast<LockFreePCMRingBuffer*>(plan.egressRing);
    if (ingress != nullptr) ingress->markDiscontinuity();
    if (egress != nullptr && egress != ingress) egress->markDiscontinuity();
}

QuantapTapPathPlan loadPlan(QuantapTapPath* path) QUANTAP_RT {
    // Bounded; a lost race keeps the previous whole plan, never a torn one.
    (void)path->plan.tryRead(path->lastPlan);
    return path->lastPlan;
}

extern "C" void quantap_tap_path_cadence_decode(uint64_t word, double* hz, int* lost) {
    if (hz != nullptr) *hz = (double)(word & kCadenceMilliMask) / 1000.0;
    if (lost != nullptr) *lost = (word & kCadenceLostBit) != 0 ? 1 : 0;
}

/// Depth of the source word: 16, 24, 32, or 0 for float / unsupported.

extern "C" int quantap_tap_health_slots(void) {
    return QuantapTapPath::kHealthSlots;
}

extern "C" int quantap_tap_write_skip_reason(
    int ingestOn,
    int egressOpen,
    int prerollOffDrop,
    int cadenceMiss,
    int rateMismatch,
    int packFail) {
    if (ingestOn == 0) return quantapTapWriteSkipIngestOff;
    if (egressOpen == 0) return quantapTapWriteSkipHold;
    if (prerollOffDrop != 0) return quantapTapWriteSkipPrerollOff;
    if (cadenceMiss != 0) return quantapTapWriteSkipCadence;
    if (rateMismatch != 0) return quantapTapWriteSkipRateMismatch;
    if (packFail != 0) return quantapTapWriteSkipPackFail;
    return quantapTapWriteOk;
}

extern "C" int32_t quantap_tap_path_copy_io_health(
    const QuantapTapPath* path,
    QuantapTapPathIOHealth* out) {
    if (out == nullptr) {
        return 0;
    }
    *out = {};
    if (path == nullptr) {
        return 0;
    }
    const QuantapTimingTapDisplay& d = path->ioTiming;
    out->usage = d.usage.load(std::memory_order_relaxed);
    out->peak = d.peak.load(std::memory_order_relaxed);
    out->bufferFrames = path->ioBufferFrames.load(std::memory_order_relaxed);
    out->callbacks = path->ioCallbacks.load(std::memory_order_relaxed);
    out->ingestOn = path->ioIngestOn.load(std::memory_order_relaxed);
    out->totalUs = d.totalUs.load(std::memory_order_relaxed);
    out->gridUs = d.gridUs.load(std::memory_order_relaxed);
    out->huntUs = d.huntUs.load(std::memory_order_relaxed);
    out->packUs = d.packUs.load(std::memory_order_relaxed);
    out->convertUs = d.convertUs.load(std::memory_order_relaxed);
    out->stereoPackUs = d.stereoUs.load(std::memory_order_relaxed);
    out->writeUs = d.writeUs.load(std::memory_order_relaxed);
    out->writeSkip = path->ioWriteSkip.load(std::memory_order_relaxed);
    out->processHop = path->ioProcessHop.load(std::memory_order_relaxed);
    out->isFloat = path->ioIsFloat.load(std::memory_order_relaxed);
    out->containerBytes = path->ioContainerBytes.load(std::memory_order_relaxed);
    out->zeroRunFrames = path->ingressZeroRunFrames.load(std::memory_order_relaxed);
    return 1;
}

extern "C" void quantap_tap_path_bind_timing_io(QuantapTapPath* path) {
    if (path == nullptr) return;
    path->timingIO.reset();
    quantap_timing_bind(kTThTapIO, &path->timingIO);
}

extern "C" void quantap_tap_path_unbind_timing_io(QuantapTapPath* path) {
    if (path == nullptr) return;
    quantap_timing_unbind(kTThTapIO, &path->timingIO);
}
