#include "SourceToSinkAB.hpp"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPQuantizer.h"
#include "LivePipelineDoor.h"
#include "QuantapRTLog.h"
#include "SpectrumFFTRing.h"
#include "SpectrumPolicyDoor.h"
#include <climits>
#include <cmath>
#include <mutex>
#include "UnfairLock.hpp"
#include <vector>
#include "SourceToSinkInternal.hpp"
#include "QuantapDbLin.hpp"
#include "SourceToSinkSettingsLog.hpp"
#include "AudioDeadlinePolicy.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "PlayPathFacts.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapPath.h"
#include "PCMRingDoor.h"
#include <algorithm>
#include <time.h>

namespace quantap {
namespace sourcesink {
namespace {

QuantapDSPLiveGraph* assembleCompare(const Slot* slot, const QuantapLivePipelineKernelSnap& b, QuantapToneEQ* tone) {
    const int ditherMode =
        slot->hal.dspEmitBits < 32 ? quantap_dsp_last_stage_dither(b.multiplier) : quantapDitherModeTruncate;
    QuantapDSPLiveGraph* graph = nullptr;
    if (quantap_dsp_live_open(&b, tone, slot->hal.dspParkHz, ditherMode, 1, liveCeilingDb(slot), 1, &graph) == 0) {
        return nullptr;
    }
    return graph;
}

void freeCompare(void* graph, QuantapToneEQ*& tone) {
    quantap_dsp_live_graph_destroy(static_cast<QuantapDSPLiveGraph*>(graph));
    halDetachCompareTone(tone);
}

// `quantap_dsp_run_set_compare` synchronizes with the DSP thread before `oldGraph` is freed.
void armCompare(Slot* slot, QuantapDSPRun* run, int lookA) {
    const QuantapSourceToSinkLiveRun& want = slot->dspLive;
    const bool zohHold = abHoldNeedsCompareBlock(want);
    QuantapLivePipelineKernelSnap b = abCompareSnap(slot);
    if (zohHold) {
        b.filterLength = 31;
        b.phase = quantapDSPPhaseMinimum;
        b.convolve = quantapDSPConvolvePolyphase;
    }
    const bool bypass = abCompareToneBypass(want);
    const bool useCustomCompareTone = want.abKind == quantapDSPABKindPEQCurve || want.compareToneGen != 0;
    QuantapToneEQ* tone = halCompareTone(slot->hal.dspParkHz, bypass, useCustomCompareTone);
    QuantapDSPLiveGraph* graph = assembleCompare(slot, b, tone);
    if (graph == nullptr) {
        halDetachCompareTone(tone);
        halDropCompare(slot);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "play dsp-ab arm-fail kind=%d taps=%d", want.abKind, b.filterLength);
        return;
    }
    QuantapDSPBlock* const cmpBlock = quantap_dsp_live_graph_block(graph);
    if (zohHold && cmpBlock != nullptr) {
        quantap_dsp_block_set_dither(cmpBlock, quantapDitherModeTruncate);
        cmpBlock->zohHold = 1;
    }
    const auto* live = slot->hal.dspGraph;
    const int livePeakA = quantap_dsp_live_graph_peak_index(live);
    const int livePeakB = zohHold ? 0 : quantap_dsp_live_graph_peak_index(graph);
    const int lookB = zohHold ? 0 : quantap_dsp_live_graph_look_ahead_tap_frames(graph);
    const int toneDelayA = quantap_tone_eq_group_delay_tap_frames(slot->hal.dspTone);
    const ABAlign align = abAlign(
        livePeakA > 0 ? livePeakA : want.peakA,
        zohHold ? 0 : (livePeakB > 0 ? livePeakB : want.peakB),
        b.multiplier,
        lookA,
        lookB,
        toneDelayA,
        quantap_tone_eq_group_delay_tap_frames(tone));
    void* oldGraph = slot->hal.dspCompareGraph;
    QuantapToneEQ* oldTone = slot->hal.dspCompareTone;
    quantap_dsp_run_set_compare_aligned(
        run, cmpBlock, align.padAOut, align.padBOut, align.needTapFrames, bypass ? 1 : 0);
    quantap_dsp_run_set_compare_chrome(run, 1);
    freeCompare(oldGraph, oldTone);
    slot->hal.dspCompareGraph = graph;
    slot->hal.dspCompareTone = tone;
    slot->hal.dspCompareBuilt = want;
    slot->hal.dspCompareToneDelayA = toneDelayA;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "play dsp-ab arm kind=%d taps=%d phase=%d L=%d padA=%d padB=%d need=%d bypass=%d",
                            want.abKind,
                            b.filterLength,
                            b.phase,
                            b.multiplier,
                            align.padAOut,
                            align.padBOut,
                            align.needTapFrames,
                            bypass ? 1 : 0);
}

} // namespace

void halDropCompare(Slot* slot) {
    if (slot->hal.dspCompareGraph == nullptr) {
        return;
    }
    quantap_dsp_run_set_compare_chrome(slot->hal.dspRun, 0);
    quantap_dsp_run_set_compare_aligned(slot->hal.dspRun, nullptr, 0, 0, 0, 0);
    quantap_dsp_run_set_compare_gain(slot->hal.dspRun, 1.0);
    quantap_dsp_run_set_compare_crossfeed(slot->hal.dspRun, -1);
    quantap_dsp_run_set_hold_dry(slot->hal.dspRun, 0);
    freeCompare(slot->hal.dspCompareGraph, slot->hal.dspCompareTone);
    slot->hal.dspCompareGraph = nullptr;
    slot->hal.dspCompareTone = nullptr;
    slot->hal.dspCompareBuilt = {};
    slot->hal.dspCompareToneDelayA = 0;
}

void halApplyAB(Slot* slot) {
    auto* run = slot->hal.dspRun;
    auto* live = slot->hal.dspGraph;
    if (run == nullptr || live == nullptr) {
        return;
    }
    const QuantapSourceToSinkLiveRun& want = slot->dspLive;
    const int lookA = quantap_dsp_live_graph_look_ahead_tap_frames(live);
    const int livePeak = quantap_dsp_live_graph_peak_index(live);
    const int holdDelay = quantap_spectrum_lrebin_tap_delay_frames(
        livePeak > 0 ? livePeak : want.holdPeak,
        quantap_spectrum_lrebin_stride(slot->hal.dspMultiplier),
        lookA);
    if (holdDelay != slot->hal.dspHoldDelay) {
        quantap_dsp_run_set_hold_delay(run, holdDelay);
        slot->hal.dspHoldDelay = holdDelay;
    }
    const int cmpXfeed = want.compareCrossfeedOverride > 0 ? (want.compareCrossfeedOverride - 1) : -1;
    quantap_dsp_run_set_compare_crossfeed(run, cmpXfeed);
    const double gainB = (std::isfinite(want.compareGainDb) && std::abs(want.compareGainDb) > 1e-6)
                             ? quantap::dbToLin(std::clamp(want.compareGainDb, -18.0, 18.0))
                             : 1.0;
    quantap_dsp_run_set_compare_gain(run, gainB);
    const int toneDelayA = quantap_tone_eq_group_delay_tap_frames(slot->hal.dspTone);
    const int dryHoldDelay = holdDelay + std::max(toneDelayA, 0);
    if (dryHoldDelay != slot->hal.dspDryHoldDelay) {
        dspRunSetDryHoldDelay(run, dryHoldDelay);
        slot->hal.dspDryHoldDelay = dryHoldDelay;
    }
    dspRunSetHoldArmed(run, want.abHoldArmed != 0 ? 1 : 0);
    if (!abWantsCompare(want)) {
        halDropCompare(slot);
    } else if (slot->hal.dspCompareGraph == nullptr ||
               !abSameCompare(slot->hal.dspCompareBuilt, want) ||
               toneDelayA != slot->hal.dspCompareToneDelayA) {
        armCompare(slot, run, lookA);
    }
    const bool zohHoldCompare = abHoldNeedsCompareBlock(want) && slot->hal.dspCompareGraph != nullptr;
    const int hold = (!zohHoldCompare && want.abOutput == quantapDSPABOutputHold) ? 1 : 0;
    const int holdDry = (hold != 0 && abCompareToneBypass(want)) ? 1 : 0;
    const int hearB = (slot->hal.dspCompareGraph != nullptr && want.abListenLane == 2) ? 1 : 0;
    quantap_dsp_run_set_hold_dry(run, holdDry);
    quantap_dsp_run_set_ab(run, hold, hearB);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "play dsp-ab out=%d kind=%d hold=%d hearB=%d holdDelay=%d",
                            want.abOutput,
                            want.abKind,
                            hold,
                            hearB,
                            holdDelay);
}

} // namespace sourcesink
} // namespace quantap

namespace {

uint64_t outputMusicStamp(int delay, const QuantapDSPChrome& chrome) {
    if (delay < 0) {
        return 0;
    }
    return quantap_spectrum_lrebin_output_music_end(chrome.tapFrames, delay);
}

void writeDSPLane(QuantapSpectrumRing* feed,
                  const QuantapDSPChrome& chrome,
                  int holdDelay,
                  void* run,
                  void*& loggedRun,
                  char lane) {
    if (chrome.outFrames <= 0 || feed == nullptr || quantap_spectrum_ring_is_armed(feed) == 0) {
        return;
    }
    const uint64_t stamp = outputMusicStamp(holdDelay, chrome);
    quantap_spectrum_ring_write_planar_double(
        feed,
        chrome.outL,
        chrome.outR,
        chrome.outFrames,
        chrome.pipeRate,
        stamp != 0 ? 1 : 0,
        stamp);
    if (loggedRun != run) {
        loggedRun = run;
        quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                "play spectrum dsp first frames=%d rate=%.0f lane=%c", chrome.outFrames, chrome.pipeRate, lane);
    }
}

void writeHoldLane(
    QuantapSpectrumRing* feed,
    const QuantapDSPChrome& chrome,
    int holdDelay,
    const float* pcm,
    int frames) {
    if (feed == nullptr || quantap_spectrum_ring_is_armed(feed) == 0 || pcm == nullptr ||
        frames <= 0 || !std::isfinite(chrome.tapRate) || !(chrome.tapRate > 0)) {
        return;
    }
    const uint64_t stamp = outputMusicStamp(holdDelay, chrome);
    quantap_spectrum_ring_write_interleaved(feed, pcm, frames, chrome.tapRate, stamp != 0 ? 1 : 0, stamp);
}

void writeShapedLane(
    QuantapSpectrumRing* feed,
    const QuantapDSPChrome& chrome,
    int holdDelay,
    float* scratch,
    int scratchFrames) {
    if (feed == nullptr || quantap_spectrum_ring_is_armed(feed) == 0 || chrome.packed == nullptr ||
        chrome.outFrames <= 0 || scratch == nullptr || scratchFrames < chrome.outFrames) {
        return;
    }
    const int got = quantap_dsp_shaped_pcm_decode(
        chrome.packed, chrome.outFrames, chrome.outputBits, scratch);
    if (got <= 0) {
        return;
    }
    const uint64_t stamp = outputMusicStamp(holdDelay, chrome);
    quantap_spectrum_ring_write_interleaved(feed, scratch, got, chrome.pipeRate, stamp != 0 ? 1 : 0, stamp);
}

} // namespace

int32_t quantap_spectrum_ring_fill_source_to_sink_dsp(QuantapSpectrumRing* dspFeed,
                                                      QuantapSpectrumRing* dspBFeed,
                                                      QuantapSpectrumRing* holdFeed,
                                                      QuantapSpectrumRing* toneFeed,
                                                      QuantapSpectrumRing* shapedFeed,
                                                      int32_t* lanes) {
    using namespace quantap::sourcesink;
    Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    constexpr int kChromeCap = 1 << 17;
    static std::mutex drainMu;
    static std::vector<float> shaped(static_cast<size_t>(kChromeCap) * 2);
    // Static scratch allows one drain at a time; gTapPathMu only guards run pointer.
    std::lock_guard<std::mutex> drain(drainMu);
    struct RunHold {
        QuantapDSPRun* run = nullptr;
        ~RunHold() { quantap_dsp_run_release(run); }
    } held;
    int holdDelay = -1;
    bool resetFeeds = false;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        auto* raw = slot->hal.dspRun;
        if (raw != nullptr) quantap_dsp_run_retain(raw);
        held.run = raw;
        holdDelay = slot->hal.dspHoldDelay;
        if (raw != nullptr && slot->dspSpectrumSyncRun != raw) {
            slot->dspSpectrumSyncRun = raw;
            resetFeeds = true;
        }
    }
    if (resetFeeds) {
        if (dspFeed != nullptr) quantap_spectrum_ring_clear(dspFeed);
        if (dspBFeed != nullptr) quantap_spectrum_ring_clear(dspBFeed);
        if (holdFeed != nullptr) quantap_spectrum_ring_clear(holdFeed);
        if (toneFeed != nullptr) quantap_spectrum_ring_clear(toneFeed);
        if (shapedFeed != nullptr) quantap_spectrum_ring_clear(shapedFeed);
    }
    QuantapDSPRun* run = held.run;
    uint32_t mask = 0;
    if (dspFeed != nullptr && quantap_spectrum_ring_is_armed(dspFeed) != 0) mask |= (uint32_t)quantapDSPChromeMaskOut;
    if (dspBFeed != nullptr && quantap_spectrum_ring_is_armed(dspBFeed) != 0) mask |= (uint32_t)quantapDSPChromeMaskCompare;
    if (holdFeed != nullptr && quantap_spectrum_ring_is_armed(holdFeed) != 0) mask |= (uint32_t)quantapDSPChromeMaskDry;
    if (toneFeed != nullptr && quantap_spectrum_ring_is_armed(toneFeed) != 0) mask |= (uint32_t)quantapDSPChromeMaskHold;
    if (shapedFeed != nullptr && quantap_spectrum_ring_is_armed(shapedFeed) != 0) mask |= (uint32_t)quantapDSPChromeMaskPacked;
    quantap_dsp_run_set_chrome_mask(run, mask);
    int32_t drained = 0;
    for (int i = 0; run != nullptr && i < 8; i++) {
        QuantapDSPChrome chrome{};
        if (quantap_dsp_run_peek_chrome(run, &chrome) == 0) {
            break;
        }
        drained += 1;
        if (lanes != nullptr) {
            *lanes = (chrome.laneCompare ? 1 : 0) | (chrome.compareReady ? 2 : 0);
        }
        if (chrome.outL != nullptr && chrome.outR != nullptr) {
            writeDSPLane(dspFeed, chrome, holdDelay, run, slot->dspSpectrumLoggedRun, 'A');
        }
        if (chrome.dry != nullptr) {
            writeHoldLane(holdFeed, chrome, holdDelay, chrome.dry, chrome.dryFrames);
        }
        if (chrome.toneOn != 0 && chrome.hold != nullptr) {
            writeHoldLane(toneFeed, chrome, holdDelay, chrome.hold, chrome.holdFrames);
        }
        if (chrome.packed != nullptr) {
            writeShapedLane(shapedFeed, chrome, holdDelay, shaped.data(), static_cast<int>(shaped.size() / 2));
        }
        quantap_dsp_run_pop_chrome(run);
    }
    for (int i = 0; run != nullptr && i < 8; i++) {
        QuantapDSPChrome chromeB{};
        if (quantap_dsp_run_peek_compare_chrome(run, &chromeB) == 0) {
            break;
        }
        if (chromeB.outL != nullptr && chromeB.outR != nullptr) {
            writeDSPLane(dspBFeed, chromeB, holdDelay, run, slot->dspSpectrumLoggedRunB, 'B');
        }
        quantap_dsp_run_pop_compare_chrome(run);
    }
    return drained;
}

namespace quantap {
namespace sourcesink {

constexpr int kSlotCount = 4;
constexpr uint64_t kWaitToken = UINT64_MAX;
constexpr uint64_t kListenEgressWaitToken = UINT64_MAX - 2;

std::mutex gDSPStageMu;
QuantapLivePipelineKernelSnap gStagedDSPKernel{};
QuantapSourceToSinkLiveRun gStagedLiveRun = [] {
    QuantapSourceToSinkLiveRun r{};
    r.limitCeilingDb = -1.0;
    return r;
}();
std::mutex gTapPathMu;
int gStagedDSPPending = 0;

void applyStagedDSPSettings(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(gDSPStageMu);
    if (gStagedDSPPending != 0) {
        slot->dspKernel = gStagedDSPKernel;
        slot->dspKernelStaged = 1;
        gStagedDSPPending = 0;
    }
    slot->dspLive = gStagedLiveRun;
}

int32_t musicPlayKickEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    halMusicPlayKick(slot);
    return 0;
}

int32_t allowMixParkEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    halAllowMixParkRun(slot);
    return 0;
}

int32_t queueOnControlLoop(Slot* slot, QuantapControlRunFn fn) {
    if (slot == nullptr || slot->control == nullptr || fn == nullptr) {
        return 0;
    }
    if (slot->control->isVirtual()) {
        return 0;
    }
    return quantap_control_post_run_detached(slot->control, fn, slot) != 0 ? 1 : 0;
}

namespace {

quantap::support::UnfairLock gSlotTableMu;
Slot gSlots[kSlotCount];

Slot* findUnlocked(const QuantapControl* control) {
    if (control == nullptr) {
        return nullptr;
    }
    for (Slot& slot : gSlots) {
        if (slot.control == control) {
            return &slot;
        }
    }
    return nullptr;
}

int32_t pollCancel(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    return slot->cancel.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

void releaseResume(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    slot->waitToken = 0;
    QuantapControl* control = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        control = slot->control;
    }
    if (control == nullptr) {
        return;
    }
    (void)postStepEntryOrRunInline(slot, control);
}

} // namespace

Slot* live() {
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    for (Slot& slot : gSlots) {
        if (slot.control != nullptr) {
            return &slot;
        }
    }
    return nullptr;
}

Slot* find(const QuantapControl* control) {
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    return findUnlocked(control);
}

Slot* findLoop(const quantap::control::ControlLoop* loop) {
    if (loop == nullptr) {
        return nullptr;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    for (Slot& slot : gSlots) {
        if (slot.loop == loop) {
            return &slot;
        }
    }
    return nullptr;
}

Slot* claim(QuantapControl* control) {
    if (control == nullptr) {
        return nullptr;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    Slot* existing = findUnlocked(control);
    if (existing != nullptr) {
        return existing;
    }
    for (Slot& slot : gSlots) {
        if (!slot.occupied && slot.control == nullptr) {
            slot.occupied = true;
            slot.control = control;
            slot.loop = &control->loop;
            slot.upstreamSource.store(
                static_cast<int32_t>(halPreferredUpstreamSource()),
                std::memory_order_release);
            publishHuntLock(&slot);
            return &slot;
        }
    }
    return nullptr;
}

int armTimer(Slot* slot, uint64_t ns) {
    if (quantap_control_post_wait(slot->control, pollCancel, releaseResume, slot, 0, ns, kWaitToken) == 0) {
        slot->waitToken = 0;
        return 0;
    }
    slot->waitToken = kWaitToken;
    return 1;
}

static void listenEgressResume(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return;
    }
    slot->listenEgressWaitArmed = 0;
    if (slot->control == nullptr) {
        return;
    }
    if (slot->liveRateHandoff != 0) {
        halStepLiveRateHandoff(slot);
        return;
    }
    if (slot->retargetClockWait != 0) {
        if (halRetargetAU(slot) != 0) {
            (void)armListenEgressWait(slot);
        }
        return;
    }
    if (gHALListenDepth != 0) {
        return;
    }
    halListen(slot, 1);
}

int armListenEgressWait(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr || slot->listenEgressWaitArmed != 0) {
        return slot != nullptr && slot->control != nullptr ? 1 : 0;
    }
    if (quantap_control_post_wait(
            slot->control, pollCancel, listenEgressResume, slot, 0, 25000000ULL, kListenEgressWaitToken) == 0) {
        return 0;
    }
    slot->listenEgressWaitArmed = 1;
    return 1;
}

void finish(Slot* slot) {
    slot->waitToken = 0;
    if (slot->pendingKick != 0) {
        slot->pendingKick = 0;
        slot->job = Job::kStart;
        slot->sub = JobSub::kInit;
        slot->opIndex = 0;
        slot->opSub = OpSub::kEntry;
        slot->playing = 1;
        slot->cancel.store(0, std::memory_order_release);
        (void)postStepEntryOrRunInline(slot, slot->control);
        return;
    }
    // Start must not leave job=kStart (blocks later Start arm).
    if (slot->job == Job::kStart) {
        slot->job = slot->hal.tap != 0 ? Job::kArmed : Job::kIdle;
    }
    slot->busy.store(0, std::memory_order_release);
    if (slot->playing == 0 && slot->loop != nullptr) {
        slot->loop->setSessionStreaming(0);
    }
}

int32_t stepEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    switch (slot->job) {
    case Job::kMonitor:
        monitorStep(slot);
        break;
    case Job::kStop:
        stopStep(slot);
        break;
    case Job::kStart:
        startStep(slot);
        break;
    case Job::kIdle:
    case Job::kArmed:
        break;
    }
    return 0;
}

void resetSlotLocked(Slot* slot) {
    slot->job = Job::kIdle;
    slot->playing = 0;
    slot->pendingKick = 0;
    slot->pendingMonitor = 0;
    slot->cancel.store(0, std::memory_order_release);
    slot->busy.store(0, std::memory_order_release);
    slot->settings = {};
    slot->facts = {};
    slot->plan = {};
    slot->hal = {};
    slot->sourceDepthHeld24 = 0;
    slot->sub = JobSub::kInit;
    slot->opIndex = 0;
    slot->opSub = OpSub::kEntry;
    slot->parkSkip = 0;
    slot->rateWaits = 0;
    slot->retargetClockWait = 0;
    slot->tapAttempts = 0;
    slot->tapMax = 0;
    slot->waitToken = 0;
    slot->parkHz = 0;
    slot->pendingTrackHz = 0;
    slot->huntSweeps = 0;
    slot->listenEgressPolls = 0;
    slot->listenHoldPolls = 0;
    slot->listenEgressWaitArmed = 0;
    slot->listenHoldFaded = 0;
    slot->liveRateHandoff = 0;
    slot->playFromZeroCause = 0;
    slot->openingFillArmed = 0;
    slot->openingFillHz = 0;
    slot->preparedMusicBits.store(0, std::memory_order_release);
    slot->depthPromoteQueued.store(0, std::memory_order_release);
    slot->occupied = false;
    publishHuntLock(slot);
}

void nudgeSlotForMusicVolumeForce(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    if (slot->occupied && slot->control != nullptr) {
        slot->musicControlsSeq.fetch_add(1, std::memory_order_relaxed);
        quantap_control_nudge_main(slot->control);
    }
}

void unbindSlot(QuantapControl* control) {
    Slot* slot = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        slot = findUnlocked(control);
        if (slot == nullptr) {
            return;
        }
        slot->control = nullptr;
        slot->loop = nullptr;
    }
    halRelease(slot);
    if (slot->hal.proc != nullptr) {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        slot->occupied = false;
        return;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    resetSlotLocked(slot);
}

void testClearSlots() {
    for (Slot& slot : gSlots) {
        {
            quantap::support::UnfairLockGuard lock(gSlotTableMu);
            slot.occupied = true;
            slot.control = nullptr;
            slot.loop = nullptr;
        }
        halRelease(&slot);
        if (slot.hal.proc != nullptr) {
            continue;
        }
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        resetSlotLocked(&slot);
    }
}
} // namespace sourcesink
} // namespace quantap
