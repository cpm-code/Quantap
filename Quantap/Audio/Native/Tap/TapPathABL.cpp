#include "AudioDeadline.h"
#include <memory>
#include "TapPathInternal.hpp"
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

int ablFrames(const AudioBufferList* abl, const QuantapTapPathPlan& plan) {
    if (abl == nullptr || abl->mNumberBuffers < 1) return 0;
    int bytes = (int)abl->mBuffers[0].mDataByteSize;
    int container = std::max(plan.containerBytes, 1);
    int channels = std::max(plan.channels, 1);
    if (plan.planar) return bytes / container;
    int bpf = std::max(container * channels, 1);
    return bytes / bpf;
}

int tapABLPlanar(const AudioBufferList* abl, int planPlanar) {
    if (abl == nullptr || abl->mNumberBuffers < 1) return planPlanar;
    if (abl->mNumberBuffers >= 2 && abl->mBuffers[1].mData != nullptr && abl->mBuffers[0].mNumberChannels <= 1) {
        return 1;
    }
    if (abl->mNumberBuffers == 1 && abl->mBuffers[0].mNumberChannels >= 2) {
        return 0;
    }
    return planPlanar;
}

int tapABLIsFloat(
    const AudioBufferList* abl,
    int planar,
    int channels,
    int frames,
    int containerBytes,
    int planIsFloat) {
    if (planIsFloat != 0) return 1;
    if (containerBytes > 0 && containerBytes < 4) return planIsFloat;
    if (abl == nullptr || abl->mNumberBuffers < 1 || frames <= 0 || abl->mBuffers[0].mData == nullptr) return planIsFloat;
    // Mixdown can deliver float32 under a stale int plan; int bits cast as float
    // typically produce subnormals (<1e-12) or non-finite/>4 values.
    const float* p = (const float*)abl->mBuffers[0].mData;
    const size_t availFloats = static_cast<size_t>(abl->mBuffers[0].mDataByteSize) / sizeof(float);
    const size_t stride = static_cast<size_t>(planar != 0 ? 1 : std::max(channels, 1));
    const size_t limit = std::min(static_cast<size_t>(frames), availFloats / stride);
    if (limit == 0) return planIsFloat;
    const size_t step = std::max<size_t>(1, limit / 64);
    int material = 0;
    for (size_t i = 0; i < limit; i += step) {
        const float x = p[i * stride];
        const float ax = std::fabs(x);
        if (!std::isfinite(x) || ax > 4.f) return planIsFloat;
        if (ax > 0.f && ax < 1e-12f) return planIsFloat;
        if (ax >= 1e-6f) material = 1;
    }
    return material != 0 ? 1 : planIsFloat;
}

void applyTapABLLayout(const AudioBufferList* abl, QuantapTapPathPlan* plan, int* framesInOut) {
    if (plan == nullptr) return;
    const int planar = tapABLPlanar(abl, plan->planar);
    int frames = framesInOut != nullptr ? *framesInOut : 0;
    if (planar != plan->planar) {
        plan->planar = planar;
        frames = ablFrames(abl, *plan);
        if (framesInOut != nullptr) *framesInOut = frames;
    }
    const int isFloat = tapABLIsFloat(
        abl,
        plan->planar,
        plan->channels,
        frames > 0 ? frames : ablFrames(abl, *plan),
        plan->containerBytes,
        plan->isFloat);
    if (isFloat != 0 && plan->isFloat == 0) {
        plan->isFloat = 1;
        if (plan->containerBytes < 4) plan->containerBytes = 4;
        if (plan->bits < 32) plan->bits = 32;
        frames = ablFrames(abl, *plan);
        if (framesInOut != nullptr) *framesInOut = frames;
    }
}

void copyProbe(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan& plan) {
    if (abl == nullptr) return;
    if (!plan.probeEager) {
        for (int i = 0; i < 2; i++) {
            if (path->probe[i].state.load(std::memory_order_acquire) == 2) return;
        }
    }
    ProbeSlot* slot = nullptr;
    for (int i = 0; i < 2; i++) {
        int expected = 0;
        if (path->probe[i].state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
            slot = &path->probe[i];
            break;
        }
    }
    if (slot == nullptr) return;
    slot->classifyBase = nullptr;
    UInt32 n = abl->mNumberBuffers;
    if (n > 8) n = 8;
    // Copy into the probe slot (aliasing the handoff slot races meter drain).
    int used = 0;
    bool overflow = false;
    for (UInt32 b = 0; b < n; b++) {
        const AudioBuffer& src = abl->mBuffers[b];
        int size = (int)src.mDataByteSize;
        const int alignedUsed = (used + 15) & ~15;
        if (size < 0 || slot->storage == nullptr || alignedUsed > kTapSlotBytes - size) {
            overflow = true;
            break;
        }
        used = alignedUsed;
        if (src.mData != nullptr && size > 0) std::memcpy(slot->storage.get() + used, src.mData, (size_t)size);
        slot->buffers[b].mNumberChannels = src.mNumberChannels;
        slot->buffers[b].mDataByteSize = src.mDataByteSize;
        slot->buffers[b].mData = size > 0 ? slot->storage.get() + used : nullptr;
        used += size > 0 ? size : 0;
    }
    if (overflow) {
        slot->state.store(0, std::memory_order_release);
        return;
    }
    slot->numberBuffers = n;
    slot->isFloat = plan.isFloat;
    slot->planar = plan.planar;
    slot->bits = plan.bits;
    slot->channels = plan.channels;
    slot->containerBytes = plan.containerBytes;
    slot->alignedHigh = plan.alignedHigh;
    slot->frames = ablFrames(abl, plan);
    slot->state.store(2, std::memory_order_release);
}

QuantapTapPath* quantap_tap_path_create(void) {
    auto pathOwned = std::unique_ptr<QuantapTapPath>(new (std::nothrow) QuantapTapPath());
    if (pathOwned == nullptr) return nullptr;
    QuantapTapPath* path = pathOwned.get();
    path->scratch = quantapHeapCalloc<float>((size_t)kPathFrames);
    path->i16L = quantapHeapCalloc<int16_t>((size_t)kPathFrames);
    path->i16R = quantapHeapCalloc<int16_t>((size_t)kPathFrames);
    path->i32L = quantapHeapCalloc<int32_t>((size_t)kPathFrames);
    path->i32R = quantapHeapCalloc<int32_t>((size_t)kPathFrames);
    path->packed = quantapHeapCalloc<uint8_t>((size_t)kPathFrames * 8);
    path->src = quantap_src_converter_create();
    path->srcInterleaved = quantapHeapCalloc<float>((size_t)kPathFrames * 2);
    path->srcPacked = quantapHeapCalloc<uint8_t>((size_t)quantap_src_max_output_frames() * 8);
    path->spectrumPCM = quantapHeapCalloc<float>((size_t)kPathFrames * 2);
    path->gridFloatScratch = quantapHeapCalloc<float>((size_t)kPathFrames * 2);
    path->spectrumRing.reset(new (std::nothrow) LockFreePCMRingBuffer((size_t)kPathFrames * 4 * sizeof(float) * 2));
    path->probeScaled = quantapHeapCalloc<float>((size_t)kProbeScratch);
    path->probeRounded = quantapHeapCalloc<float>((size_t)kProbeScratch);
    path->probeResidual = quantapHeapCalloc<float>((size_t)kProbeScratch);
    path->probeFixed = quantapHeapCalloc<int32_t>((size_t)kProbeScratch);
    for (int i = 0; i < 2; i++) {
        path->probe[i].storage = quantapHeapCalloc<uint8_t>((size_t)kTapSlotBytes);
    }
    path->slidingGrid = quantap_sliding_grid_create();
    const bool allocOk = path->scratch != nullptr && path->i16L != nullptr && path->i16R != nullptr &&
                         path->i32L != nullptr && path->i32R != nullptr && path->packed != nullptr &&
                         path->src != nullptr && path->srcInterleaved != nullptr && path->srcPacked != nullptr &&
                         path->spectrumPCM != nullptr && path->gridFloatScratch != nullptr &&
                         path->spectrumRing != nullptr && path->probeScaled != nullptr &&
                         path->probeRounded != nullptr && path->probeResidual != nullptr &&
                         path->probeFixed != nullptr && path->probe[0].storage != nullptr &&
                         path->probe[1].storage != nullptr && path->slidingGrid != nullptr;
    if (!allocOk) {
        quantap_tap_path_destroy(pathOwned.release());
        return nullptr;
    }
    prefaultBytes(path->scratch.get(), (size_t)kPathFrames * sizeof(float));
    prefaultBytes(path->gridFloatScratch.get(), (size_t)kPathFrames * 2 * sizeof(float));
    prefaultBytes(path->i16L.get(), (size_t)kPathFrames * sizeof(int16_t));
    prefaultBytes(path->i16R.get(), (size_t)kPathFrames * sizeof(int16_t));
    prefaultBytes(path->i32L.get(), (size_t)kPathFrames * sizeof(int32_t));
    prefaultBytes(path->i32R.get(), (size_t)kPathFrames * sizeof(int32_t));
    prefaultBytes(path->packed.get(), (size_t)kPathFrames * 8);
    prefaultBytes(path->srcInterleaved.get(), (size_t)kPathFrames * 2 * sizeof(float));
    prefaultBytes(path->srcPacked.get(), (size_t)quantap_src_max_output_frames() * 8);
    prefaultBytes(path->spectrumPCM.get(), (size_t)kPathFrames * 2 * sizeof(float));
    prefaultBytes(path->probeScaled.get(), (size_t)kProbeScratch * sizeof(float));
    prefaultBytes(path->probeRounded.get(), (size_t)kProbeScratch * sizeof(float));
    prefaultBytes(path->probeResidual.get(), (size_t)kProbeScratch * sizeof(float));
    prefaultBytes(path->probeFixed.get(), (size_t)kProbeScratch * sizeof(int32_t));
    for (int i = 0; i < 2; i++) {
        prefaultBytes(path->probe[i].storage.get(), (size_t)kTapSlotBytes);
    }
#if QUANTAP_TEST_HOOKS
    path->testSideParkWakes.store(0, std::memory_order_relaxed);
    path->testSideApplyWakes.store(0, std::memory_order_relaxed);
#endif
    startSide(path);
    return pathOwned.release();
}

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_tap_path_test_read_side_wakes(QuantapTapPath* path, int32_t* park, int32_t* apply) {
    int32_t p = 0;
    int32_t a = 0;
    if (path != nullptr) {
        p = (int32_t)path->testSideParkWakes.load(std::memory_order_acquire);
        a = (int32_t)path->testSideApplyWakes.load(std::memory_order_acquire);
    }
    if (park != nullptr) *park = p;
    if (apply != nullptr) *apply = a;
}
#endif

extern "C" void quantap_tap_path_wait_side(QuantapTapPath* path) {
    if (path == nullptr || path->sideThreadLive.load(std::memory_order_acquire) == 0) return;
    // Test-only helper: bounded yield until the side thread has drained its queue.
    for (int i = 0; i < 1000000; ++i) {
        uint64_t target = path->sideSeq.load(std::memory_order_acquire);
        if (path->sideSeen.load(std::memory_order_acquire) >= target && path->sidePending.load(std::memory_order_acquire) == 0) {
            return;
        }
        sched_yield();
    }
}

extern "C" void quantap_tap_path_retain(QuantapTapPath* path) {
    if (path == nullptr) return;
    path->readers.fetch_add(1, std::memory_order_acq_rel);
}

extern "C" void quantap_tap_path_release(QuantapTapPath* path) {
    if (path == nullptr) return;
    if (path->readers.fetch_sub(1, std::memory_order_seq_cst) - 1 == 0 &&
        path->readerWaiters.load(std::memory_order_seq_cst) > 0) {
        std::lock_guard<std::mutex> lock(path->readerMutex);
        path->readerCv.notify_all();
    }
}

static void waitPathReaders(QuantapTapPath* path) {
    if (path == nullptr) return;
    path->readerWaiters.fetch_add(1, std::memory_order_seq_cst);
    {
        std::unique_lock<std::mutex> lock(path->readerMutex);
        path->readerCv.wait(lock, [&] { return path->readers.load(std::memory_order_seq_cst) == 0; });
    }
    path->readerWaiters.fetch_sub(1, std::memory_order_release);
}

extern "C" void quantap_tap_path_destroy(QuantapTapPath* path) {
    if (!path) return;
    quantap_timing_unbind(kTThTapIO, &path->timingIO);
    quantap_timing_unbind(kTThTapPack, &path->timingPack);
    path->timingIO.reset();
    path->timingPack.reset();
    stopSide(path);
    waitPathReaders(path);
    path->sideWake.close();
    quantap_src_converter_destroy(path->src);
    quantap_sliding_grid_destroy(path->slidingGrid);
    auto owned = std::unique_ptr<QuantapTapPath>(path);
}

void postSlidingReset(QuantapTapPath* path, uint32_t bits) {
    if (path == nullptr) return;
    path->slidingReset.fetch_or(bits, std::memory_order_release);
}

void applySlidingReset(QuantapTapPath* path) {
    if (path == nullptr) return;
    const uint32_t cmd = path->slidingReset.exchange(0, std::memory_order_acq_rel);
    if (cmd == 0 || path->slidingGrid == nullptr) return;
    if ((cmd & (uint32_t)quantapSlidingResetRate) != 0 && (cmd & (uint32_t)quantapSlidingResetDepth) != 0) {
        quantap_sliding_grid_reset(path->slidingGrid);
    } else if ((cmd & (uint32_t)quantapSlidingResetRate) != 0) {
        quantap_sliding_grid_reset_rate(path->slidingGrid);
    } else if ((cmd & (uint32_t)quantapSlidingResetDepth) != 0) {
        quantap_sliding_grid_reset_depth(path->slidingGrid);
    }
    path->slideProbeValid = 0;
}

extern "C" void quantap_tap_path_reset_sliding_grid(QuantapTapPath* path) {
    postSlidingReset(path, (uint32_t)quantapSlidingResetRate | (uint32_t)quantapSlidingResetDepth);
}

extern "C" void quantap_tap_path_reset_sliding_rate(QuantapTapPath* path) {
    postSlidingReset(path, (uint32_t)quantapSlidingResetRate);
}

extern "C" void quantap_tap_path_reset_sliding_depth(QuantapTapPath* path) {
    postSlidingReset(path, (uint32_t)quantapSlidingResetDepth);
}

uint32_t quantap_tap_path_sliding_reset_pending(const QuantapTapPath* path) {
    if (path == nullptr) return 0;
    return path->slidingReset.load(std::memory_order_acquire);
}

extern "C" QuantapSlidingGrid* tapPathSlidingGrid(const QuantapTapPath* path) {
    return path == nullptr ? nullptr : path->slidingGrid;
}

/// Whole TAP callbacks in the hunt pre-roll at `hz`.
int ioprocBudgetForRate(double hz) {
    if (!(hz >= kPCMMinRate)) return 0;
    const int samples = quantap_hunt_preroll_samples(hz);
    const int q = (int)quantapTapIOProcFrames;
    if (q <= 0 || samples <= 0) return 0;
    return samples / q;
}

/// This IOProc's vote is no, and cadence is settled. Do not commit 16/24.
int huntIOProcOffIfSettled(
    QuantapTapPath* path,
    const QuantapTapPathPlan& plan,
    double measuredHz,
    int lost,
    uint64_t hostNs,
    int frames,
    int cadenceGood) {
    if (path == nullptr) return 0;
    QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
    if (hunt == nullptr) return 0;
    if (quantap_grid_hunt_state(hunt) != quantapGridHuntStateHunting) {
        return 0;
    }
    const int trip = quantap_grid_hunt_ioproc_vote_open(
        hunt,
        cadenceGood);
    if (!trip) return 0;
    if (path->slidingGrid == nullptr || quantap_sliding_grid_ioproc_votes_step(path->slidingGrid) == 0) {
        return 0;
    }
    huntListenOnCadenceWindow(path, plan, measuredHz, lost, hostNs, frames, 0);
    return 1;
}

/// Clean IOProc while the pre-roll clock is open. One listen per buffer.
void notePreRollRecovery(
    QuantapTapPath* path,
    const QuantapTapPathPlan& plan,
    double measuredHz,
    int lost,
    uint64_t hostNs,
    int frames,
    int cadenceGood) {
    if (path == nullptr) return;
    QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
    if (hunt == nullptr) return;
    if (path->huntListenDone) return;
    if (quantap_grid_hunt_pre_roll_open(hunt) == 0) return;
    if (path->slidingGrid != nullptr && quantap_sliding_grid_ioproc_votes_step(path->slidingGrid) != 0) {
        return;
    }
    if (!cadenceGood) {
        // Match feedSlidingGrid: a cadence miss closes settle / overlapped credit.
        (void)quantap_grid_hunt_ioproc_vote_open(hunt, 0);
        return;
    }
    if (quantap_grid_hunt_cadence_ready(hunt) == 0) {
        quantap_grid_hunt_credit_clean_ioproc(hunt, frames);
        return;
    }
    huntListenOnCadenceWindow(path, plan, measuredHz, lost, hostNs, frames, 0);
    if (quantap_grid_hunt_apply_pending(hunt) == 0) {
        path->huntListenDone = 0;
    }
}
