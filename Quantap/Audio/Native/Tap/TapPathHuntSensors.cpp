#include <cmath>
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

QuantapGridHuntSensors gatherHuntSensors(
    QuantapTapPath* path,
    const QuantapTapPathPlan& plan,
    QuantapGridHunt* hunt,
    double measuredHz,
    int lost,
    uint64_t seq,
    uint64_t nowNs,
    int ioprocFrames) {
    QuantapGridHuntSensors sensors{};
    sensors.measuredHz = measuredHz;
    sensors.lost = lost ? 1 : 0;
    sensors.silent = path->huntSilent.load(std::memory_order_relaxed) ? 1 : 0;
    float peak = path->huntTapPeak.load(std::memory_order_relaxed);
    if (!std::isfinite(peak) || peak < 0.f) peak = 0.f;
    sensors.tapPeak = peak;
    if (sensors.silent == 0) {
        const uint32_t fourCallbacks = static_cast<uint32_t>(std::max(ioprocFrames, 1)) * 4u;
        sensors.silent = (path->ingressZeroRunFrames.load(std::memory_order_relaxed) >= fourCallbacks &&
                          !quantap_grid_hunt_tap_has_energy(sensors.tapPeak))
                             ? 1
                             : 0;
    }
    sensors.modified24 = path->huntModified24.load(std::memory_order_relaxed) ? 1 : 0;
    sensors.messyRate = path->huntMessyRate.load(std::memory_order_relaxed);
    sensors.meanBest = path->huntMeanBest.load(std::memory_order_relaxed);
    const int polledMusicIO = path->huntMusicIO.load(std::memory_order_relaxed) ? 1 : 0;
    const int tapHasLiveAudio =
        (!sensors.silent && quantap_grid_hunt_tap_has_energy(sensors.tapPeak)) ? 1 : 0;
    sensors.musicIO = (polledMusicIO || tapHasLiveAudio) ? 1 : 0;
    sensors.prove = path->huntProve.load(std::memory_order_relaxed) ? 1 : 0;
    sensors.softFeed = path->huntSoftFeed.load(std::memory_order_relaxed) ? 1 : 0;
    if (lost || !sensors.musicIO) {
        // Confirms count only while Music is running output.
        quantap_sliding_grid_reset_confirm(path->slidingGrid);
    }
    QuantapSlidingGridHuntSnapshot slide{};
    quantap_sliding_grid_snapshot_hunt(path->slidingGrid, &slide);
    sensors.hardResidual = slide.offBurstHard > 0 ? 1 : 0;
    sensors.confirm16 = slide.confirmBits == 16 ? slide.confirmWindows : 0;
    sensors.confirm24 = slide.confirmBits == 24 ? slide.confirmWindows : 0;
    sensors.windowSparse = slide.lastWindowInformative ? 0 : 1;
    sensors.slidingOn = slide.slidingOn;
    sensors.slidingOff = slide.slidingOff;
    sensors.slidingBuilding = slide.slidingBuilding;
    sensors.slidingGoodRun = slide.slidingGoodRun;
    sensors.ioprocBudget = slide.ioprocBudget;
    sensors.ioprocBadCount = slide.ioprocBadCount;
    sensors.ioprocOffSame16 = slide.ioprocOffSame16;
    sensors.ioprocOffMaterial = slide.ioprocOffMaterial;
    sensors.ioprocFrames = ioprocFrames > 0 ? ioprocFrames : 0;
    sensors.ioprocFirstOff = quantap_sliding_grid_ioproc_first_off(path->slidingGrid);
    sensors.ioprocSeq = slide.ioprocSeq;
    sensors.depthPadZeros = slide.depthPadZeros;
    sensors.depthConsidered = slide.depthConsidered;
    sensors.depthMaterialStrays = slide.depthMaterialStrays;
    sensors.depthFoldedBits = slide.depthFoldedBits;
    double packHz = huntPackHz(plan);
    double candidate = quantap_grid_hunt_candidate_hz(hunt);
    double want = candidate >= kPCMMinRate ? candidate : packHz;
    sensors.absorb = quantap_grid_hunt_may_absorb(measuredHz, lost, want, packHz);
    sensors.packHz = packHz;
    sensors.tapHz = path->huntTapNativeHz.load(std::memory_order_relaxed);
    sensors.dspOn = plan.dspOn ? 1 : 0;
    sensors.packBits = plan.bits;
    sensors.packChannels = plan.channels;
    sensors.candidateBits = quantap_grid_hunt_candidate_bits(hunt);
    sensors.cadenceSeq = seq;
    sensors.nowNs = nowNs;
    return sensors;
}

namespace {

void commitCadenceDepthWindow(QuantapTapPath* path) {
    if (path->slidingGrid == nullptr) return;
    const int before = quantap_sliding_grid_confirm_windows(path->slidingGrid);
    const int beforeBits = quantap_sliding_grid_confirm_bits(path->slidingGrid);
    quantap_sliding_grid_commit_depth_window(path->slidingGrid);
    const int after = quantap_sliding_grid_confirm_windows(path->slidingGrid);
    const int afterBits = quantap_sliding_grid_confirm_bits(path->slidingGrid);
    if (after > 0 && (afterBits == 16 || afterBits == 24) &&
        (after != before || afterBits != beforeBits) &&
        quantap_rt_log_pack_allows(quantapLogAmountGeneral)) {
        QuantapRTLogRecord record = quantap_rt_log_record_zero();
        record.amount = static_cast<uint8_t>(quantapLogAmountGeneral);
        record.kind = static_cast<uint8_t>(quantapRTLogKindGridConfirm);
        record.component = (uint32_t)quantapLogComponentHunt;
        record.windowKind = afterBits == 16
                                ? static_cast<uint8_t>(quantapRTLogWindowPerfect16)
                                : static_cast<uint8_t>(quantapRTLogWindowPerfect24);
        record.i0 = after;
        (void)quantap_rt_log_push(&record);
    }
}

void logSlidingProbeIfChanged(QuantapTapPath* path, const QuantapGridHuntSensors& sensors) {
    if (path->slidingGrid == nullptr || !quantap_rt_log_pack_allows(quantapLogAmountGeneral)) return;
    int token = 0; // build
    if (sensors.slidingOn)
        token = 1;
    else if (sensors.slidingOff)
        token = 2;
    const int goodRun = sensors.slidingGoodRun;
    const int depthZ = sensors.depthPadZeros;
    const int depthM = sensors.depthMaterialStrays;
    const int burst = quantap_sliding_grid_off_burst(path->slidingGrid);
    const int hard = quantap_sliding_grid_off_burst_hard(path->slidingGrid);
    const int firstOff = quantap_sliding_grid_ioproc_first_off(path->slidingGrid);
    const int ioprocBad = sensors.ioprocBadCount;
    const int changed = !path->slideProbeValid || path->slideProbeToken != token ||
                        path->slideProbeGoodRun != goodRun || path->slideProbeDepthZ != depthZ ||
                        path->slideProbeDepthM != depthM || path->slideProbeBurst != burst ||
                        path->slideProbeHard != hard || path->slideProbeFirstOff != firstOff ||
                        path->slideProbeIoprocBad != ioprocBad;
    if (!changed) return;
    path->slideProbeValid = 1;
    path->slideProbeToken = token;
    path->slideProbeGoodRun = goodRun;
    path->slideProbeDepthZ = depthZ;
    path->slideProbeDepthM = depthM;
    path->slideProbeBurst = burst;
    path->slideProbeHard = hard;
    path->slideProbeFirstOff = firstOff;
    path->slideProbeIoprocBad = ioprocBad;
    const char* tokenName = token == 1 ? "on" : (token == 2 ? "off" : "build");
    double firstErr = quantap_sliding_grid_off_burst_first_err(path->slidingGrid);
    double worstErr = quantap_sliding_grid_off_burst_worst_err(path->slidingGrid);
    if (!std::isfinite(firstErr)) firstErr = 0;
    if (!std::isfinite(worstErr)) worstErr = 0;
    quantap_rt_log_notef_at(
        quantapLogAmountDebug,
        quantapLogComponentSource,
        "slide=%s goodRun=%d/%d depthZ=%d depthM=%d burst=%d firstErr=%.3f worstErr=%.3f hard=%d firstOff=%d ioprocBad=%d",
        tokenName, goodRun, quantap_sliding_grid_live_window_frames(path->slidingGrid),
        depthZ, depthM, burst, firstErr, worstErr, hard, firstOff, ioprocBad);
}

} // namespace

void huntListenOnCadenceWindow(
    QuantapTapPath* path,
    const QuantapTapPathPlan& plan,
    double measuredHz,
    int lost,
    uint64_t nowNs,
    int ioprocFrames,
    int closeCadenceWindow) {
    if (path == nullptr) return;
    const uint64_t huntStart = quantap_now_ns();
    // Always bump seq and commit depth on window close even if an Off/recovery listen already voted.
    uint64_t seq = 0;
    uint64_t* cadenceSeq = path->cadenceWindowSeq.load(std::memory_order_acquire);
    if (cadenceSeq != nullptr) {
        seq = closeCadenceWindow
                  ? __atomic_fetch_add(cadenceSeq, 1, __ATOMIC_ACQ_REL) + 1
                  : __atomic_load_n(cadenceSeq, __ATOMIC_ACQUIRE);
    }
    QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
    if (hunt == nullptr) {
        path->huntListenDone = 1;
        return;
    }
    if (quantap_grid_hunt_is_armed(hunt) == 0) {
        if (!path->huntListenDone) postSideHunt(path, 0);
        path->huntListenDone = 1;
        return;
    }
    if (closeCadenceWindow) {
        commitCadenceDepthWindow(path);
    }
    if (path->huntListenDone) return;
    path->huntListenDone = 1;
    QuantapGridHuntSensors sensors =
        gatherHuntSensors(path, plan, hunt, measuredHz, lost, seq, nowNs, ioprocFrames);
    QuantapGridHuntDecision decision = quantap_grid_hunt_on_window(hunt, sensors);
    if (path->slidingGrid != nullptr) {
        quantap_sliding_grid_set_budget_ioproc_used(path->slidingGrid, quantap_grid_hunt_budget_ioproc_used(hunt));
        if (decision.action == quantapGridHuntActionPlay) {
            quantap_sliding_grid_note_lock(path->slidingGrid);
        }
    }
    logSlidingProbeIfChanged(path, sensors);
    if (decision.apply != 0) postSideHunt(path, 1);
    path->huntNsThisBuffer += quantap_now_ns() - huntStart;
}

void noteCadence(QuantapTapPath* path, const QuantapTapPathPlan& plan, int frames, uint64_t hostNs) {
    uint64_t* word = plan.cadenceWord;
    uint64_t* hop = plan.hopWords;
    auto loadHop = [&](int slot) -> uint64_t {
        if (hop == nullptr) return 0;
        return hop[slot];
    };
    auto storeHop = [&](int slot, uint64_t value) {
        if (hop == nullptr) return;
        __atomic_store_n(hop + slot, value, __ATOMIC_RELEASE);
    };
    auto storeCadence = [&](double hz, int lost) {
        if (word == nullptr) return;
        __atomic_store_n(word, cadenceWord(hz, lost), __ATOMIC_RELEASE);
    };
    double liveHz = plan.tapRate;
    if (QuantapGridHunt* hunt = path->gridHunt.load(std::memory_order_acquire);
        (!std::isfinite(liveHz) || liveHz < kPCMMinRate) && hunt != nullptr) {
        liveHz = quantap_grid_hunt_candidate_hz(hunt);
    }
    int rateKey = path->cadenceRateKey;
    if (quantap_grid_note_rate_hop(&rateKey, liveHz)) {
        path->cadenceRateKey = rateKey;
        storeCadence(0, 0);
        path->cadenceHostNs = hostNs;
        path->cadenceFrames = 0;
        path->cadenceCallbacks = 0;
        return;
    }
    path->cadenceRateKey = rateKey;
    if (path->cadenceHostNs == 0 || hostNs <= path->cadenceHostNs || hostNs - path->cadenceHostNs > 500000000ull) {
        uint64_t prev = word != nullptr ? __atomic_load_n(word, __ATOMIC_ACQUIRE) : 0;
        double wasHz = 0.0;
        int wasLost = 0;
        decodeCadenceWord(prev, &wasHz, &wasLost);
        if (wasHz >= kPCMMinRate) {
            storeCadence(0, 1);
            if (loadHop(2) > 0 && loadHop(4) == 0) storeHop(4, hostNs);
            huntListenOnCadenceWindow(path, plan, 0, 1, hostNs, 0);
        } else {
            storeCadence(0, wasLost);
        }
        path->cadenceHostNs = hostNs;
        path->cadenceFrames = 0;
        path->cadenceCallbacks = 0;
        return;
    }
    path->cadenceFrames += frames;
    path->cadenceCallbacks += 1;
    const int liveClock = std::isfinite(liveHz) && liveHz >= kPCMMinRate;
    if (liveClock
            ? quantap_grid_depth_window_reached(path->cadenceFrames, liveHz)
            : path->cadenceCallbacks >= quantapGridHuntCadenceHopsPerWindow) {
        uint64_t dt = hostNs - path->cadenceHostNs;
        if (dt > 0) {
            double hz = (double)path->cadenceFrames * 1000000000.0 / (double)dt;
            storeCadence(hz, 0);
            uint64_t target = loadHop(0);
            double thz = 0;
            std::memcpy(&thz, &target, sizeof(thz));
            if (std::isfinite(thz) && thz >= kPCMMinRate && loadHop(1) == 0) storeHop(1, hostNs);
            if (std::isfinite(thz) && thz >= kPCMMinRate && loadHop(2) == 0 && cadenceAllows(hz, thz, 0)) {
                storeHop(2, hostNs);
                storeHop(3, cadenceWord(hz, 0));
            }
            if (loadHop(4) > 0 && loadHop(5) == 0) storeHop(5, cadenceWord(hz, 0));
            huntListenOnCadenceWindow(path, plan, hz, 0, hostNs, 0);
        }
        path->cadenceHostNs = hostNs;
        path->cadenceFrames = 0;
        path->cadenceCallbacks = 0;
    }
}

void packFloat(QuantapTapPath* path, const float* left, int leftStride, const float* right, int rightStride, int frames, int outBPS, uint8_t* out) QUANTAP_RT {
    if (path == nullptr) return;
    packFloatCore(&path->dither, path->scratch.get(), path->i16L.get(), path->i16R.get(), path->i32L.get(), path->i32R.get(),
                  left, leftStride, right, rightStride, frames, outBPS, out);
}

bool packTapWords(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    int outBPS,
    int outCh) {
    if (path == nullptr || path->packed == nullptr || abl == nullptr) return false;
    if (abl->mNumberBuffers < 1 || abl->mBuffers[0].mData == nullptr) return false;
    if (plan.isFloat && plan.containerBytes >= 4) {
        const auto ch = resolveFloatChannels(abl, plan);
        packFloat(path, ch.left, ch.leftStride, ch.right, ch.rightStride, frames, outBPS, path->packed.get());
        return true;
    }
    if (plan.isFloat) return false;
    QuantapTapSourceFormat fmt{};
    fmt.isFloat = 0;
    fmt.isNonInterleaved = plan.planar ? 1 : 0;
    fmt.containerBytes = std::max(plan.containerBytes, 1);
    fmt.bitsPerChannel = plan.bits;
    fmt.alignedHigh = plan.alignedHigh ? 1 : 0;
    fmt.channels = std::max(plan.channels, 1);
    const void* left = nullptr;
    const void* right = nullptr;
    const void* interleaved = nullptr;
    if (plan.planar) {
        left = abl->mBuffers[0].mData;
        right = left;
        if (plan.channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = abl->mBuffers[1].mData;
        }
    } else {
        interleaved = abl->mBuffers[0].mData;
        left = interleaved;
    }
    quantap_tap_pack_generic(
        &fmt, left, right, interleaved, frames, outBPS, outCh,
        &path->dither.state, &path->dither.prevL, &path->dither.prevR, path->packed.get());
    return true;
}
