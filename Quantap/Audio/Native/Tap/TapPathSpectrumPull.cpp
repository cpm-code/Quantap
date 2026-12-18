#include "AudioDeadline.h"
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
#include "QuantapNow.h"
#include "QuantapTestHooks.h"
#include "QuantapPCMGather.hpp"
#include "MixPlaybackDoor.h"

extern "C" void quantap_dsp_run_kick_ingress(void* ring);

extern "C" int quantap_tap_path_read_spectrum(QuantapTapPath* path, float* dst, int maxFrames, double* rate) {
    if (rate) *rate = 0;
    if (path == nullptr || path->spectrumRing == nullptr || dst == nullptr || maxFrames <= 0) return 0;
    const int bpf = (int)sizeof(float) * 2;
    const int avail = (int)path->spectrumRing->availableBytes();
    const int want = (std::min(maxFrames * bpf, avail) / bpf) * bpf;
    if (want <= 0) return 0;
    const int n = (int)path->spectrumRing->read(dst, (size_t)want);
    if (n < bpf) return 0;
    const int frames = n / bpf;
    const int gridBits = path->spectrumGridBits.load(std::memory_order_relaxed);
    quantap_spectrum_grid_quantize_interleaved(dst, frames, gridBits == 16 ? 16 : 24);
    if (rate) *rate = path->spectrumRate.load(std::memory_order_relaxed);
    return frames;
}

static void spectrumRingWriteInterleaved(
    QuantapTapPath* path,
    const float* interleavedStereo,
    int frames) {
    auto* ring = path->spectrumRing.get();
    if (ring == nullptr || interleavedStereo == nullptr || frames <= 0) return;
    const size_t bpf = sizeof(float) * 2;
    if (path->spectrumLastFeedPlanar != 0) {
        ring->wipe();
        path->spectrumLastFeedPlanar = 0;
    }
    path->spectrumRingPlanar.store(0, std::memory_order_relaxed);
    const size_t chunkBytes = (size_t)frames * bpf;
    const size_t freeBytes = ring->freeSpace();
    if (freeBytes < chunkBytes) {
        const size_t need = ((chunkBytes - freeBytes) + (bpf - 1)) / bpf * bpf;
        ring->drop(need);
    }
    const size_t writable = (std::min(chunkBytes, ring->freeSpace()) / bpf) * bpf;
    if (writable > 0) {
        ring->write(interleavedStereo, writable);
    }
}

extern "C" int quantap_tap_spectrum_feed_is_due(const uint32_t* armed) {
    if (armed == nullptr) return 0;
    return __atomic_load_n(armed, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
}

static void feedTapSpectrum(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan* plan,
    int frames,
    bool alreadyWidened) {
    if (path->spectrumPCM == nullptr || path->spectrumRing == nullptr || plan == nullptr) return;
    if (quantap_tap_spectrum_feed_is_due(path->spectrumArmed) == 0) return;
    if (frames <= 0 || frames > kPathFrames) return;
    const int channels = std::max((int)plan->channels, 1);
    path->spectrumGridBits.store(plan->sourceOutBits == 16 ? 16 : 24, std::memory_order_relaxed);
    if (plan->isFloat && plan->containerBytes >= 4) {
        if (plan->planar) {
            if (abl->mBuffers[0].mData == nullptr) return;
            const auto* left = (const float*)abl->mBuffers[0].mData;
            const float* right = left;
            if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
                right = (const float*)abl->mBuffers[1].mData;
            }
            quantap::pcm::interleavePlanarStereo(left, right, frames, path->spectrumPCM.get());
            spectrumRingWriteInterleaved(path, path->spectrumPCM.get(), frames);
        } else {
            if (abl->mBuffers[0].mData == nullptr) return;
            const auto* src = (const float*)abl->mBuffers[0].mData;
            if (channels == 2) {
                spectrumRingWriteInterleaved(path, src, frames);
            } else {
                float* dst = path->spectrumPCM.get();
                for (int i = 0; i < frames; ++i) {
                    const float l = src[i * channels];
                    const float r = channels > 1 ? src[i * channels + 1] : l;
                    dst[i * 2] = l;
                    dst[i * 2 + 1] = r;
                }
                spectrumRingWriteInterleaved(path, dst, frames);
            }
        }
    } else if (!plan->isFloat) {
        if (path->gridFloatScratch == nullptr) return;
        float* dstL = path->gridFloatScratch.get();
        float* dstR = dstL + frames;
        if (!alreadyWidened) {
            if (!widenTapIntegerABLToPlanarFloatNeon(abl, *plan, frames, dstL, dstR)) return;
        }
        quantap::pcm::interleavePlanarStereo(dstL, dstR, frames, path->spectrumPCM.get());
        spectrumRingWriteInterleaved(path, path->spectrumPCM.get(), frames);
    } else {
        return;
    }
    double rate = inputRate(plan->mixRate, plan->tapRate, plan->ioStartArmed);
    if (rate < kPCMMinRate) rate = plan->tapRate;
    path->spectrumRate.store(rate, std::memory_order_relaxed);
}

extern "C++" void quantap_grid_ioproc_note(QuantapGridHunt*, const QuantapGridHuntSensors&, int);
extern "C" int quantap_grid_hunt_on_tap(QuantapGridHunt*, const QuantapSlidingGrid*, int, int, double, const uint64_t*);
static void noteOpenHuntIOProc(QuantapTapPath* path, const QuantapTapPathPlan& plan, int frames, double measuredHz, int lost, uint64_t hostNs) {
    if (path->gridHunt == nullptr || path->huntListenDone || quantap_grid_hunt_state(path->gridHunt) != quantapGridHuntStateHunting) return;
    if (quantap_grid_hunt_cadence_ready(path->gridHunt) == 0) {
        quantap_grid_ioproc_note(path->gridHunt, gatherHuntSensors(path, plan, path->gridHunt, measuredHz, lost, 0, hostNs, frames), 0);
        return;
    }
    double want = quantap_grid_hunt_candidate_hz(path->gridHunt);
    if (!(want >= kPCMMinRate)) want = huntPackHz(plan);
    if (cadenceAllows(measuredHz, want, lost) || gaplessKeepMatches(huntPackHz(plan))) huntListenOnCadenceWindow(path, plan, measuredHz, lost, hostNs, frames, 0);
}

namespace {
struct StageClock {
    uint64_t* acc = nullptr;
    uint64_t t0 = 0;
    explicit StageClock(uint64_t* a)
        : acc(a), t0(quantap_now_ns()) {}
    ~StageClock() {
        if (acc != nullptr) {
            *acc += quantap_now_ns() - t0;
        }
    }
    StageClock(const StageClock&) = delete;
    StageClock& operator=(const StageClock&) = delete;
};

/// Ok, or the stale-generation skip when a ring refused the write.
int admittedSkip(bool admitted) QUANTAP_RT { return admitted ? quantapTapWriteOk : quantapTapWriteSkipStaleGen; }

bool isRawCopyEligible(
    const QuantapTapPathPlan& plan,
    const AudioBufferList* abl,
    int outBPS,
    int outCh) QUANTAP_RT {
    return !plan.isFloat && !plan.planar && plan.containerBytes == outBPS &&
           plan.channels == outCh &&
           (plan.containerBytes != 4 || plan.bits >= 32 || plan.alignedHigh) &&
           abl->mBuffers[0].mData != nullptr;
}

bool checkPrerollOffCut(QuantapTapPath* path, int cutBefore, int* frames) QUANTAP_RT {
    const int off = path->slidingGrid != nullptr && quantap_sliding_grid_ioproc_votes_step(path->slidingGrid) != 0;
    const int prerollOpen = quantap_grid_hunt_pre_roll_open(path->gridHunt) != 0;
    const int softRide = quantap_grid_hunt_soft_riding(
        path->gridHunt, path->huntSoftFeed.load(std::memory_order_relaxed));
    int cutNamed = quantap_grid_hunt_cut_frames(path->gridHunt) > cutBefore;
    if (!cutNamed && off && path->gridHunt != nullptr) {
        const QuantapGridHuntDecision last = quantap_grid_hunt_last_decision(path->gridHunt);
        if (last.cutFrames > cutBefore) cutNamed = 1;
    }
    if (off && !cutNamed && prerollOpen && !softRide) {
        const int firstOff = quantap_sliding_grid_ioproc_first_off(path->slidingGrid);
        if (firstOff <= 0 || firstOff >= *frames) {
            return false;
        }
        *frames = firstOff;
    }
    return true;
}

void writeHop2DSP(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    TapIOHealthEmit& ioHealth) QUANTAP_RT {
    if (plan.isFloat && plan.containerBytes >= 4) {
        if (abl->mBuffers[0].mData == nullptr) {
            markIngestDiscontinuity(plan);
            ioHealth.writeSkip = quantapTapWriteSkipNoData;
            return;
        }
        const auto [left, right, leftStride, rightStride] = resolveFloatChannels(abl, plan);
        {
            StageClock stereo(&ioHealth.stereoNs);
            packFloat(path, left, leftStride, right, rightStride, frames, 4, path->packed.get());
        }
        {
            StageClock ringClock(&ioHealth.writeNs);
            ioHealth.writeSkip = admittedSkip(ringWrite((LockFreePCMRingBuffer*)plan.ingressRing, path->packed.get(),
                                                        frames * 8, std::max(plan.dspBytesPerFrame, 8), plan.dspCeiling, plan.gen));
            if (ioHealth.writeSkip == quantapTapWriteOk) quantap_dsp_run_kick_ingress(plan.ingressRing);
        }
        return;
    }
    float pl = 0, pr = 0;
    if (!plan.isFloat) {
        bool packed = false;
        {
            StageClock convert(&ioHealth.convertNs);
            packed = packIntegerIngress(abl, &plan, frames, path->packed.get(), &pl, &pr);
        }
        if (packed) {
            StageClock ringClock(&ioHealth.writeNs);
            ioHealth.writeSkip = admittedSkip(ringWrite((LockFreePCMRingBuffer*)plan.ingressRing, path->packed.get(),
                                                        frames * 8, std::max(plan.dspBytesPerFrame, 8), plan.dspCeiling, plan.gen));
            if (ioHealth.writeSkip == quantapTapWriteOk) quantap_dsp_run_kick_ingress(plan.ingressRing);
        } else {
            markIngestDiscontinuity(plan);
            ioHealth.writeSkip = quantap_tap_write_skip_reason(1, 1, 0, 0, 0, 1);
        }
    } else {
        markIngestDiscontinuity(plan);
        ioHealth.writeSkip = quantap_tap_write_skip_reason(1, 1, 0, 0, 0, 1);
    }
}

void writeHop1Split(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    TapIOHealthEmit& ioHealth) QUANTAP_RT {
    auto* ingressRing = (LockFreePCMRingBuffer*)plan.ingressRing;
    auto* egressRing = (LockFreePCMRingBuffer*)plan.egressRing;
    const int outBPS = std::max(plan.outBytesPerSample, 2);
    const int outCh = std::max(plan.outChannels, 2);
    const int bpf = std::max(plan.packedBytesPerFrame, outBPS * outCh);
    const int ingressBpf = std::max(plan.dspBytesPerFrame, bpf);
    const bool aliased = ingressRing == egressRing;
    if (isRawCopyEligible(plan, abl, outBPS, outCh)) {
        const void* src = abl->mBuffers[0].mData;
        const int nbytes = frames * outCh * outBPS;
        StageClock ringClock(&ioHealth.writeNs);
        bool ok = ringWrite(ingressRing, src, nbytes, aliased ? bpf : ingressBpf,
                            aliased ? plan.packedCeiling : plan.dspCeiling, plan.gen);
        if (!aliased) ok = ringWrite(egressRing, src, nbytes, bpf, plan.packedCeiling, plan.gen) && ok;
        ioHealth.writeSkip = admittedSkip(ok);
        return;
    }
    {
        StageClock packClock(plan.isFloat ? &ioHealth.stereoNs : &ioHealth.convertNs);
        ioHealth.writeSkip = quantapTapWriteSkipPackFail;
        if (!packTapWords(path, abl, plan, frames, outBPS, outCh)) return;
    }
    const int nbytes = frames * outCh * outBPS;
    {
        StageClock ringClock(&ioHealth.writeNs);
        bool ok = ringWrite(ingressRing, path->packed.get(), nbytes, aliased ? bpf : ingressBpf,
                            aliased ? plan.packedCeiling : plan.dspCeiling, plan.gen);
        if (!aliased) ok = ringWrite(egressRing, path->packed.get(), nbytes, bpf, plan.packedCeiling, plan.gen) && ok;
        ioHealth.writeSkip = admittedSkip(ok);
    }
}

void writeDirectEgress(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    TapIOHealthEmit& ioHealth) QUANTAP_RT {
    auto* egressRing = (LockFreePCMRingBuffer*)plan.egressRing;
    const int outBPS = std::max(plan.outBytesPerSample, 2);
    const int outCh = std::max(plan.outChannels, 2);
    if (isRawCopyEligible(plan, abl, outBPS, outCh)) {
        StageClock ringClock(&ioHealth.writeNs);
        ioHealth.writeSkip = admittedSkip(ringWrite(egressRing, abl->mBuffers[0].mData, frames * outCh * outBPS,
                                                    plan.packedBytesPerFrame, plan.packedCeiling, plan.gen));
        return;
    }
    {
        StageClock packClock(plan.isFloat ? &ioHealth.stereoNs : &ioHealth.convertNs);
        ioHealth.writeSkip = quantapTapWriteSkipPackFail;
        if (!packTapWords(path, abl, plan, frames, outBPS, outCh)) return;
    }
    {
        StageClock ringClock(&ioHealth.writeNs);
        ioHealth.writeSkip = admittedSkip(ringWrite(egressRing, path->packed.get(), frames * outCh * outBPS,
                                                    plan.packedBytesPerFrame, plan.packedCeiling, plan.gen));
    }
}

} // namespace

extern "C" void quantap_tap_path_on_buffer(QuantapTapPath* path, const AudioBufferList* abl, int spectrum) QUANTAP_RT {
    if (!path) return;
    if (!abl || abl->mNumberBuffers < 1) {
        path->ioWriteSkip.store(quantapTapWriteSkipNoData, std::memory_order_relaxed);
        return;
    }
    path->huntListenDone = 0;
    path->huntNsThisBuffer = 0;
    applySlidingReset(path);
    QuantapTapPathPlan plan = loadPlan(path);
#if QUANTAP_TEST_HOOKS
    quantap_tap_path_test_swap_plan(&plan);
#endif
    int frames = ablFrames(abl, plan);
    // Heal planar/isFloat from ABL before classify/feed (Source->Sink publishes once).
    applyTapABLLayout(abl, &plan, &frames);
    if (frames <= 0 || frames > kPathFrames) {
        path->ioWriteSkip.store(quantapTapWriteSkipFrames, std::memory_order_relaxed);
        return;
    }
    const uint64_t bufStart = quantap_now_ns();
    TapIOHealthEmit ioHealth{path, &plan, frames, bufStart, 0, true};
    const uint64_t cadenceWord = plan.cadenceWord != nullptr
                                     ? __atomic_load_n(plan.cadenceWord, __ATOMIC_ACQUIRE)
                                     : 0;
    double measuredHz = 0.0;
    int cadenceLost = 0;
    decodeCadenceWord(cadenceWord, &measuredHz, &cadenceLost);
    float vuL = 0, vuR = 0;
    ablPeaks(abl, plan, frames, &vuL, &vuR);
    noteIngress(path, vuL, vuR);
    noteZeroRun(path, vuL, vuR, frames);
    const int cutBefore = quantap_grid_hunt_cut_frames(path->gridHunt);
    const uint64_t gridStart = quantap_now_ns();
    const bool widenedToGridScratch = feedSlidingGrid(path, abl, plan, frames, measuredHz, cadenceLost, bufStart);
    noteOpenHuntIOProc(path, plan, frames, measuredHz, cadenceLost, bufStart);
    ioHealth.gridNs = quantap_now_ns() - gridStart;
    noteCadence(path, plan, frames, bufStart);
    if (path->gridHunt != nullptr) {
        quantap_grid_hunt_keep_sync_modified(path->gridHunt, path->huntModified24.load(std::memory_order_relaxed));
    }
    if (quantap_grid_hunt_on_tap(path->gridHunt, path->slidingGrid, frames, plan.bits, huntPackHz(plan), plan.cadenceWord)) {
        postSideHunt(path, 1);
    } else if (path->gridHunt != nullptr &&
               quantap_audio_hunt_egress_gated() != 0 &&
               quantap_grid_hunt_last_decision(path->gridHunt).mayPlay != 0) {
        postSideHunt(path, 1);
    }
    copyProbe(path, abl, plan);
    if (spectrum && !plan.muteMusicSpectrum) feedTapSpectrum(path, abl, &plan, frames, widenedToGridScratch);
    const int egressOpen = egressHoldAllowsWrite(path, abl, &plan, frames);
    if (!plan.ingestOn || !egressOpen) {
        ioHealth.writeSkip = quantap_tap_write_skip_reason(plan.ingestOn, egressOpen, 0, 0, 0, 0);
        return;
    }
    // While locked pre-roll is open, refuse/truncate unnamed Off IOProcs so ingest and wipe own the same tail.
    if (!checkPrerollOffCut(path, cutBefore, &frames)) {
        ioHealth.writeSkip = quantap_tap_write_skip_reason(1, 1, 1, 0, 0, 0);
        return;
    }
    double inRate = inputRate(plan.mixRate, plan.tapRate, plan.ioStartArmed);
    if (inRate < kPCMMinRate) inRate = plan.outRate;
    if (plan.musicClock) {
        const double packHz = huntPackHz(plan);
        if (!gaplessKeepMatches(packHz) && !cadenceAllows(measuredHz, packHz, cadenceLost)) {
            ioHealth.writeSkip = quantap_tap_write_skip_reason(1, 1, 0, 1, 0, 0);
            return;
        }
    }
    const int hop = plan.processHop != 0 ? plan.processHop : (plan.dspOn ? 2 : 0);
    if (plan.musicClock && (hop == 0 || hop == 1) && quantap_hal_rate_matches(inRate, plan.outRate) == 0 &&
        inRate >= kPCMMinRate && plan.outRate >= kPCMMinRate) {
        markIngestDiscontinuity(plan);
        ioHealth.writeSkip = quantap_tap_write_skip_reason(1, 1, 0, 0, 1, 0);
        return;
    }
    if ((hop == 1 || hop == 2) && plan.ingressRing != nullptr && path->packed != nullptr) {
        if (hop == 2) {
            writeHop2DSP(path, abl, plan, frames, ioHealth);
        } else {
            writeHop1Split(path, abl, plan, frames, ioHealth);
        }
        return;
    }
    if (quantap_hal_rate_matches(inRate, plan.outRate) == 0 && inRate >= kPCMMinRate && plan.outRate >= kPCMMinRate) {
        if (!plan.musicClock) {
            if (!resampleNonMusic(path, plan, abl, frames, inRate, &ioHealth.convertNs, &ioHealth.writeNs)) {
                markIngestDiscontinuity(plan);
                ioHealth.writeSkip = quantapTapWriteSkipPackFail;
            } else {
                ioHealth.writeSkip = quantapTapWriteOk;
            }
        } else {
            ioHealth.writeSkip = quantapTapWriteSkipRateMismatch;
        }
        return;
    }
    writeDirectEgress(path, abl, plan, frames, ioHealth);
}

extern "C" void quantapTapPathConsume(void* ctx, const AudioBufferList* abl) {
    auto* path = static_cast<QuantapTapPath*>(ctx);
    path->musicInFlight.fetch_add(1, std::memory_order_seq_cst);
    if (path->inputSource.load(std::memory_order_seq_cst) == 0) {
        quantap_tap_path_on_buffer(path, abl, 1);
    }
    path->musicInFlight.fetch_sub(1, std::memory_order_seq_cst);
}
