#include "SourceToSinkAB.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPQuantizer.h"
#include "LivePipelineBridge.h"
#include "QuantapRTLog.h"
#include "SpectrumFFTRing.h"
#include "SpectrumPolicyBridge.h"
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
#include "PCMRingBridge.h"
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
    const int toneDelayB = quantap_tone_eq_group_delay_tap_frames(tone);
    const ABAlign align = abAlign(
        livePeakA > 0 ? livePeakA : want.peakA,
        zohHold ? 0 : (livePeakB > 0 ? livePeakB : want.peakB),
        b.multiplier,
        lookA,
        lookB,
        toneDelayA,
        toneDelayB);
    void* oldGraph = slot->hal.dspCompareGraph;
    QuantapToneEQ* oldTone = slot->hal.dspCompareTone;
    // Bypass compare ToneEQ starts flat/unity and stays active so C++ can promote track pre-gain smoothly.
    quantap_dsp_run_set_compare_aligned(
        run, cmpBlock, align.padAOut, align.padBOut, align.needTapFrames, tone != nullptr ? 0 : (bypass ? 1 : 0));
    quantap_dsp_run_set_compare_chrome(run, 1);
    freeCompare(oldGraph, oldTone);
    slot->hal.dspCompareGraph = graph;
    slot->hal.dspCompareTone = tone;
    slot->hal.dspCompareBuilt = want;
    slot->hal.dspCompareToneDelayA = toneDelayA;
    slot->hal.dspCompareToneDelayB = toneDelayB;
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
    slot->hal.dspCompareToneDelayB = 0;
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
    const int toneDelayA = quantap_tone_eq_group_delay_tap_frames(slot->hal.dspTone);
    const int toneDelayB = quantap_tone_eq_group_delay_tap_frames(slot->hal.dspCompareTone);
    const int dryHoldDelay = holdDelay + std::max(toneDelayA, 0);
    if (dryHoldDelay != slot->hal.dspDryHoldDelay) {
        dspRunSetDryHoldDelay(run, dryHoldDelay);
        slot->hal.dspDryHoldDelay = dryHoldDelay;
    }
    dspRunSetHoldArmed(run, want.abHoldArmed != 0 ? 1 : 0);
    if (!abWantsCompare(want)) {
        halDropCompare(slot);
    } else if (slot->hal.dspCompareGraph == nullptr ||
               toneDelayA != slot->hal.dspCompareToneDelayA ||
               toneDelayB != slot->hal.dspCompareToneDelayB) {
        armCompare(slot, run, lookA);
    } else if (!abSameCompare(slot->hal.dspCompareBuilt, want)) {
        if (abIsFlatBypassPreGainTransition(slot->hal.dspCompareBuilt, want) &&
            halCompareToneIsFlatCustomAtRate(slot->hal.dspCompareTone, slot->hal.dspParkHz)) {
            slot->hal.dspCompareBuilt = want;
        } else {
            armCompare(slot, run, lookA);
        }
    }
    // Apply after halDropCompare so pure Hold keeps compareGainDb (e.g. -3 dB ISP match).
    const int cmpXfeed = want.compareCrossfeedOverride > 0 ? (want.compareCrossfeedOverride - 1) : -1;
    quantap_dsp_run_set_compare_crossfeed(run, cmpXfeed);
    const double gainB = (std::isfinite(want.compareGainDb) && std::abs(want.compareGainDb) > 1e-6)
                             ? quantap::dbToLin(std::clamp(want.compareGainDb, -18.0, 18.0))
                             : 1.0;
    quantap_dsp_run_set_compare_gain(run, gainB);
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
                  uint64_t runID,
                  uint64_t& loggedRunID,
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
    if (loggedRunID != runID) {
        loggedRunID = runID;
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
    uint64_t runID = 0;
    bool resetFeeds = false;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        auto* raw = slot->hal.dspRun;
        if (raw != nullptr) quantap_dsp_run_retain(raw);
        held.run = raw;
        runID = raw != nullptr ? slot->hal.dspRunID : 0;
        holdDelay = slot->hal.dspHoldDelay;
        if (raw != nullptr && slot->dspSpectrumSyncRunID != runID) {
            slot->dspSpectrumSyncRunID = runID;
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
            writeDSPLane(dspFeed, chrome, holdDelay, runID, slot->dspSpectrumLoggedRunID, 'A');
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
            writeDSPLane(dspBFeed, chromeB, holdDelay, runID, slot->dspSpectrumLoggedRunBID, 'B');
        }
        quantap_dsp_run_pop_compare_chrome(run);
    }
    return drained;
}
