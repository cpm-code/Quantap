#include "SourceToSinkChrome.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkInternal.hpp"
#include "AudioTimingAcc.hpp"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "GridHuntListen.h"
#include "AudioDeadlinePolicy.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "QuantapRTLog.h"
#include "SessionOrchestrationState.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include <stdint.h>
#include <time.h>
#include "SourceToSinkHTTPFeed.hpp"
#include "SourceToSink.h"
#include "HTTPWireBridge.h"
#include "MixPlaybackBridge.h"
#include "LockFreePCMRingBuffer.hpp"
#include "QuiescedGlobal.hpp"
#include "SessionExecutionPlayPath.h"
#include "UnfairLock.hpp"
#include <atomic>
#include <mutex>

namespace quantap {
namespace sourcesink {

namespace {

SourceChromeSnapshot resolveChromeSnapshot(Slot* slot, const SourceChromeSnapshot* preSnap) {
    if (preSnap != nullptr) {
        return *preSnap;
    }
    SourceChromeSnapshot snap{};
    if (slot == nullptr) {
        return snap;
    }
    if (isOffLoop(slot)) {
        std::lock_guard<std::mutex> lock(slot->chromeMu);
        return slot->chromeSnapValid ? slot->chromeSnap : snap;
    }
    const SlotJobState& ls = slotLoopState(slot);
    const MusicTapSourceState* music = musicStateIf(slot);
    snap.facts = slot->facts;
    snap.sourceDepthHeld24 = ls.sourceDepthHeld24;
    snap.tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    snap.parkHz = ls.parkHz;
    snap.ioArmed = slot->hal.ioArmed;
    snap.huntSweeps = music != nullptr ? music->huntSweeps : 0;
    snap.dspOn = slot->settings.dspOn != 0 ? 1 : 0;
    snap.multiplier = appliedMultiplier(slot);
    snap.egressHz = halEgressRate(slot);
    snap.liveRateHandoff = music != nullptr ? music->liveRateHandoff : 0;
    return snap;
}

} // namespace

QuantapSilenceVerdict fillSilence(
    Slot* slot,
    uint64_t nowNs,
    const QuantapTapPathIOHealth* preReadIO,
    const SourceChromeSnapshot* preSnap) {
    if (slot == nullptr) {
        return QuantapSilenceVerdict{};
    }
    const SourceChromeSnapshot snap = resolveChromeSnapshot(slot, preSnap);
    QuantapSilenceFacts f{};
    f.playing = slotPlayingForReader(slot);
    f.musicRunningOutput = snap.facts.musicRunningOutput;
    f.ioArmed = snap.ioArmed;
    f.liveRateHandoff = snap.liveRateHandoff;
    f.holdCause = quantap_session_orch_hold_cause();
    f.gridPhase = snap.facts.gridPhase;
    f.parkHz = snap.parkHz;
    f.dspOn = snap.dspOn;
    f.egressHz = snap.egressHz;
    f.tapHz = snap.parkHz;
    f.volumeGain = halVolumeGain(slot);
    RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    uint64_t pathID = 0;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot->hal.path);
        pathID = slot->hal.pathID;
    }
    QuantapTapPathIOHealth localIO{};
    const QuantapTapPathIOHealth* ioPtr = preReadIO;
    if (ioPtr == nullptr && quantap_tap_path_copy_io_health(path.get(), &localIO) != 0) {
        ioPtr = &localIO;
    }
    if (ioPtr != nullptr) {
        f.pathID = pathID;
        f.tapCallbacks = ioPtr->callbacks;
        f.writeSkip = ioPtr->writeSkip;
        f.processHop = ioPtr->processHop;
        f.zeroRunFrames = ioPtr->zeroRunFrames;
    }
    RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    uint64_t dspID = 0;
    RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        const auto* handoff = slot->hal.handoff;
        f.handoffID = slot->hal.handoffID;
        f.tapDrops = quantap_tap_handoff_dropped(handoff);
        run = retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot->hal.dspRun);
        dspID = slot->hal.dspRunID;
        if (slot->hal.ingressRing != nullptr) {
            f.ingressBytes = quantap_pcm_ring_storage_available(slot->hal.ingressRing);
        }
        deadline = retainFrom<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(
            slot->hal.deadline);
    }
    if (run) {
        QuantapDSPRunPipelineDiag diag{};
        quantap_dsp_run_pipeline_diag(run.get(), &diag);
        f.dspID = dspID;
        f.dspTapFrames = diag.tapFrames;
        f.dspEgressBytes = diag.egressBytes;
    }
    if (deadline) {
        QuantapDACStatus st{};
        f.haveDAC = quantap_dac_deadline_status(deadline.get(), &st);
        f.dacReason = st.reason;
        f.egressAccepting = st.egressAccepting;
        f.underrunStreak = st.underrunStreak;
        quantap_dac_deadline_gain_snapshot(deadline.get(), &f.gain, &f.fadeTo, nullptr, nullptr, nullptr);
    }
    int32_t before = 0;
    QuantapSilenceVerdict v{};
    {
        std::lock_guard<std::mutex> lock(slot->chromeMu);
        before = slot->silence.kind;
        v = quantap_silence_decide(&f, &slot->silence, nowNs);
    }
    if (v.kind != before) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                QUANTAP_SOURCESINK_PLAY_SILENCE_FMT,
                                quantap_silence_kind_label(v.kind),
                                quantap_silence_sub_label(v.sub),
                                (int)f.writeSkip,
                                (int)f.processHop,
                                (int)f.liveRateHandoff,
                                (int)f.holdCause,
                                (int)f.gridPhase,
                                (int)f.egressAccepting,
                                (int)f.dacReason,
                                f.gain);
    }
    return v;
}

void fillSourceDisplay(
    Slot* slot,
    QuantapSourceToSinkSourceChrome* out,
    const SourceChromeSnapshot* preSnap) {
    if (slot == nullptr || out == nullptr) {
        return;
    }
    const SourceChromeSnapshot snap = resolveChromeSnapshot(slot, preSnap);
    constexpr uint64_t kCallbackStallNs = 750'000'000ULL;
    const uint64_t nowNs = quantap_now_ns();
    RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    uint64_t pathID = 0;
    bool haveHunt = false;
    QuantapGridHuntDecision decision{};
    int32_t cadenceReady = 0;
    uint64_t tapDrops = 0;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot->hal.path);
        pathID = slot->hal.pathID;
        tapDrops = quantap_tap_handoff_dropped(slot->hal.handoff);
        if (auto* hunt = slot->hal.hunt) {
            haveHunt = true;
            decision = quantap_grid_hunt_last_decision(hunt);
            cadenceReady = quantap_grid_hunt_cadence_ready(hunt);
        }
    }
    QuantapTapPathIOHealth io{};
    const bool haveIO = quantap_tap_path_copy_io_health(path.get(), &io) != 0;
    const QuantapSilenceVerdict sv = fillSilence(slot, nowNs, haveIO ? &io : nullptr, &snap);
    out->silence = quantap_silence_pack(sv);
    if (haveHunt) {
        out->silent = decision.silent != 0 ? 1 : 0;
        out->musicIO = decision.musicIO != 0 ? 1 : 0;
        out->modified24 = decision.modified24 != 0 ? 1 : 0;
        out->huntWhy = decision.why;
        out->cadenceReady = cadenceReady;
    }
    if (haveIO) {
        out->ioCycleUsage = io.usage;
        out->ioCyclePeak = io.peak;
        out->ioBufferFrames = io.bufferFrames;
        out->ioCallbacks = io.callbacks;
        out->ingestOn = io.ingestOn;
        out->gridUs = io.gridUs;
        out->huntUs = io.huntUs;
    }
    out->tapDrops = tapDrops;
    const uint64_t word = __atomic_load_n(&slot->hal.cadenceWord, __ATOMIC_ACQUIRE);
    double measured = 0.0;
    int32_t wordLost = 0;
    decodeCadenceWord(word, &measured, &wordLost);
    const double expected = snap.parkHz >= quantap_pcm_min_rate() ? snap.parkHz : out->rate;
    out->cadenceExpectedHz = expected;
    if (!haveIO || snap.tapInstalled == 0 || snap.ioArmed == 0 || io.callbacks == 0) {
        {
            std::lock_guard<std::mutex> lock(slot->chromeMu);
            slot->chromePathID = haveIO ? pathID : 0;
            slot->chromeLastCallbacks = haveIO ? io.callbacks : 0;
            slot->chromeLastCallbackNs = 0;
        }
        out->cadenceLost = wordLost;
        out->cadenceMeasuredHz = 0;
        out->noData = 1;
        out->zeroData = 0;
        return;
    }
    bool stalled = false;
    {
        std::lock_guard<std::mutex> lock(slot->chromeMu);
        if (pathID != slot->chromePathID || io.callbacks < slot->chromeLastCallbacks) {
            slot->chromePathID = pathID;
            slot->chromeLastCallbacks = io.callbacks;
            slot->chromeLastCallbackNs = nowNs;
        } else if (io.callbacks > slot->chromeLastCallbacks) {
            slot->chromeLastCallbacks = io.callbacks;
            slot->chromeLastCallbackNs = nowNs;
        }
        stalled = slot->chromeLastCallbackNs > 0 && nowNs > slot->chromeLastCallbackNs &&
                  (nowNs - slot->chromeLastCallbackNs) > kCallbackStallNs;
    }
    const int32_t effLost = (wordLost != 0 || stalled) ? 1 : 0;
    out->cadenceLost = effLost;
    out->cadenceMeasuredHz = effLost != 0 ? 0.0 : measured;
    out->noData = (effLost != 0 || sv.kind == quantapSilenceKindNoInput) ? 1 : 0;
    const uint32_t minZero = io.bufferFrames > 0 ? static_cast<uint32_t>(io.bufferFrames) : 1u;
    out->zeroData = (out->noData == 0 && (out->silent != 0 || io.zeroRunFrames >= minZero)) ? 1 : 0;
}

} // namespace sourcesink
} // namespace quantap

extern "C" int32_t quantap_source_to_sink_copy_dsp_chrome(QuantapSourceToSinkDSPChrome* out) {
    if (out == nullptr) {
        return 0;
    }
    if (quantap::sourcesink::copyTestDSPChrome(out)) {
        return 1;
    }
    *out = {};
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    const auto chromeSnap = quantap::sourcesink::resolveChromeSnapshot(slot, nullptr);
    out->dspOn = chromeSnap.dspOn;
    out->multiplier = chromeSnap.multiplier;
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    int32_t peakIndex = 0;
    int32_t limiterTapFrames = 0;
    bool haveInRing = false;
    size_t inAvail = 0;
    size_t inCapBytes = 0;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        quantap::sourcesink::Slot* sourceSlot = slot;
        auto* rawRun = slot->hal.dspRun;
        if (rawRun == nullptr) {
            if (quantap::sourcesink::Slot* live = quantap::sourcesink::live()) {
                if (live != slot && live->hal.dspRun != nullptr) {
                    sourceSlot = live;
                    rawRun = live->hal.dspRun;
                }
            }
        }
        run = quantap::sourcesink::retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(rawRun);
        if (run) {
            const auto* liveGraph = sourceSlot->hal.dspGraph;
            peakIndex = quantap_dsp_live_graph_peak_index(liveGraph);
            limiterTapFrames = quantap_dsp_live_graph_look_ahead_tap_frames(liveGraph);
            if (const auto* inRing = sourceSlot->hal.ingressRing) {
                haveInRing = true;
                inAvail = quantap_pcm_ring_storage_available(inRing);
                const int ceilBytes = quantap_pcm_ring_storage_producer_ceiling(inRing);
                inCapBytes =
                    ceilBytes > 0 ? static_cast<size_t>(ceilBytes) : quantap_pcm_ring_storage_capacity(inRing);
            }
        }
    }
    out->dspLive = run ? 1 : 0;
    if (!run) {
        return 1;
    }
    out->running = 1;
    QuantapDSPChrome display{};
    quantap_dsp_run_copy_display(run.get(), &display);
    out->tapFrames = display.tapFrames;
    out->compareFrames = display.compareFrames;
    out->tonePeak = display.tonePeak;
    out->deltaPeak = display.deltaPeak;
    out->limitGain = display.limitGain;
    out->outGainL = display.outGainL;
    out->outGainR = display.outGainR;
    out->outGainActive = display.outGainActive;
    out->limitTruePeakIn = display.limitTruePeakIn;
    out->limitOversampling = display.limitOversampling;
    out->limitDetectionRate = display.limitDetectionRate;
    out->loudnessActive = display.loudnessActive;
    out->peqDelaySamples = display.peqDelaySamples;
    out->limitDelaySamples = display.limitDelaySamples;
    out->laneHold = display.laneHold != 0 ? 1 : 0;
    out->laneCompare = display.laneCompare != 0 ? 1 : 0;
    out->compareReady = display.compareReady != 0 ? 1 : 0;
    out->tapRate = display.tapRate;
    out->pipeRate = display.pipeRate;
    out->blockFrames = display.outFrames;
    out->widenNs = display.widenNs;
    out->peqNs = display.peqNs;
    out->xfeedNs = display.xfeedNs;
    out->renderNs = display.renderNs;
    out->limitNs = display.limitNs;
    out->packNs = display.packNs;
    out->totalNs = display.totalNs;
    QuantapDSPRunPipelineDiag diag{};
    quantap_dsp_run_pipeline_diag(run.get(), &diag);
    out->blocks = diag.blocks;
    out->ingressStarve = diag.ingressStarve;
    out->egressMiss = diag.egressMiss;
    out->resetDiscard = diag.resetDiscard;
    out->ingestOn = diag.ingestOn != 0 ? 1 : 0;
    out->peakIndex = peakIndex;
    out->limiterTapFrames = limiterTapFrames;
    QuantapTimingPublished pub{};
    if (quantap_timing_try_read_bound(kTThDSP, &pub) && pub.live != 0) {
        out->overBudgetBlocks = pub.overBudget;
    }
    if (haveInRing && out->tapRate > 0) {
        const double bytesPerSecond = out->tapRate * 8.0;
        out->inputSeconds = static_cast<double>(inAvail) / bytesPerSecond;
        out->inputCapSeconds = static_cast<double>(inCapBytes) / bytesPerSecond;
    }
    static std::atomic<uint64_t> s_lastTap{0};
    static std::atomic<uint64_t> s_lastLogNs{0};
    const uint64_t lastTap = s_lastTap.load(std::memory_order_relaxed);
    if (out->tapFrames > 0 && (lastTap == 0 || out->tapFrames >= lastTap + 220500)) {
        const uint64_t now = quantap_now_ns();
        const uint64_t lastLogNs = s_lastLogNs.load(std::memory_order_relaxed);
        if (lastLogNs == 0 || now - lastLogNs > 2'000'000'000ULL) {
            s_lastLogNs.store(now, std::memory_order_relaxed);
            s_lastTap.store(out->tapFrames, std::memory_order_relaxed);
            quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                    "play dsp-chrome tapFrames=%llu compareFrames=%llu tone=%.3f "
                                    "hold=%d compare=%d ready=%d live=%d blocks=%llu",
                                    (unsigned long long)out->tapFrames,
                                    (unsigned long long)out->compareFrames,
                                    (double)out->tonePeak,
                                    out->laneHold,
                                    out->laneCompare,
                                    out->compareReady,
                                    out->dspLive,
                                    (unsigned long long)out->blocks);
        }
    }
    return 1;
}
