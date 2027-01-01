#include "DSPBlockInternal.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkInternal.hpp"
#include "SpectrumFFTRing.h"

#include <cmath>

namespace {

using quantap::sourcesink::ABAlign;
using quantap::sourcesink::Slot;

void testABHelpersAndAlignmentMath() {
    QuantapSourceToSinkLiveRun live{};
    live.abOutput = quantapDSPABOutputDual;
    live.abKind = quantapDSPABKindPEQOff;
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::abWantsCompare(live));
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::abCompareToneBypass(live));

    QuantapSourceToSinkLiveRun other = live;
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::abSameCompare(live, other));
    other.compareToneGen = 2;
    QUANTAP_NATIVE_EXPECT(!quantap::sourcesink::abSameCompare(live, other));

    live.abKind = quantapDSPABKindDSP;
    live.abToneBypass = 0;
    QUANTAP_NATIVE_EXPECT(!quantap::sourcesink::abCompareToneBypass(live));

    const ABAlign align = quantap::sourcesink::abAlign(10, 4, 4, 2, 1, 3, 1);
    QUANTAP_NATIVE_EXPECT(align.padAOut >= 0 && align.padBOut >= 0);
    QUANTAP_NATIVE_EXPECT(align.needTapFrames > 0);
}

void testHALApplyABRoutesDualHoldAndDropCompare() {
    QuantapLivePipelineKernelSnap snap{};
    snap.multiplier = 2;
    snap.blockFrames = 256;
    snap.filterLength = 63;
    snap.phase = quantapDSPPhaseLinear;
    snap.allowImaging = 0;

    QuantapToneEQ* tone = quantap_tone_eq_create(kPCMRate48000, 0);
    QuantapDSPLiveGraph* graph = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, tone, kPCMRate48000, 0, 1, -0.5, 1, &graph), 1);

    QuantapDSPRun* run = quantap_dsp_run_create();
    Slot slot{};
    slot.hal.dspRun = run;
    slot.hal.dspGraph = graph;
    slot.hal.dspTone = tone;
    slot.hal.dspMultiplier = 2;
    slot.hal.dspHoldDelay = -1;
    slot.dspLive.abOutput = quantapDSPABOutputDual;
    slot.dspLive.abKind = quantapDSPABKindPEQOff;
    slot.dspLive.abListenLane = 2;
    slot.dspLive.compareGainDb = -3.0;
    slot.dspLive.compareCrossfeedOverride = 2;

    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(run->abHold.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(run->hearCompare.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(run->compareCrossfeed.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(std::abs(run->compareGainB.load(std::memory_order_acquire) - std::pow(10.0, -3.0 / 20.0)) < 1e-6);

    // Switching to Hold + PEQOff drops compare graph, enables holdDry, and preserves compareGainDb.
    slot.dspLive.abOutput = quantapDSPABOutputHold;
    slot.dspLive.compareCrossfeedOverride = 0;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(run->abHold.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(run->holdDry.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT(std::abs(run->compareGainB.load(std::memory_order_acquire) - std::pow(10.0, -3.0 / 20.0)) < 1e-6);

    // Custom B Crossfeed on Hold routes through a zohHold compare block.
    slot.dspLive.compareCrossfeedOverride = 2;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph != nullptr);
    if (slot.hal.dspCompareGraph != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dsp_live_graph_block(slot.hal.dspCompareGraph)->zohHold, 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(run->abHold.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(run->hearCompare.load(std::memory_order_acquire), 1);

    quantap::sourcesink::halDropCompare(&slot);
    slot.hal.dspRun = nullptr;
    slot.hal.dspGraph = nullptr;
    slot.hal.dspTone = nullptr;
    quantap_dsp_run_destroy(run);
    quantap_dsp_live_graph_destroy(graph);
    quantap_tone_eq_destroy(tone);
}

void testHALApplyABReusesFlatCompareToneAcrossBypassPreGainTransition() {
    QuantapLivePipelineKernelSnap snap{};
    snap.multiplier = 2;
    snap.blockFrames = 256;
    snap.filterLength = 63;
    snap.phase = quantapDSPPhaseLinear;
    snap.allowImaging = 0;

    QuantapToneSpec flatOff{};
    flatOff.on = 0;
    quantap_source_to_sink_stage_tone_spec(1, &flatOff);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -6.020599913279624);

    QuantapToneEQ* tone = quantap_tone_eq_create(kPCMRate48000, 0);
    QuantapDSPLiveGraph* graph = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, tone, kPCMRate48000, 0, 1, -0.5, 1, &graph), 1);

    QuantapDSPRun* run = quantap_dsp_run_create();
    Slot slot{};
    slot.hal.dspRun = run;
    slot.hal.dspGraph = graph;
    slot.hal.dspTone = tone;
    slot.hal.dspParkHz = kPCMRate48000;
    slot.hal.dspMultiplier = 2;
    slot.hal.dspHoldDelay = -1;
    slot.dspLive.abOutput = quantapDSPABOutputDual;
    slot.dspLive.abKind = quantapDSPABKindPEQOff;
    slot.dspLive.abToneBypass = 1;
    slot.dspLive.compareToneGen = 0;
    slot.dspLive.abListenLane = 2;

    quantap::sourcesink::halApplyAB(&slot);
    auto* const initialGraph = slot.hal.dspCompareGraph;
    auto* const initialTone = slot.hal.dspCompareTone;
    QUANTAP_NATIVE_EXPECT(initialGraph != nullptr);
    QUANTAP_NATIVE_EXPECT(initialTone != nullptr);

    // Gapless 0 dB -> -6.02 dB promotion followed by MainActor PEQOff -> PEQCurve must NOT rebuild lane B.
    quantap::sourcesink::halPromoteNextTrackPreGainAt(0u);
    quantap_source_to_sink_stage_tone_spec(1, &flatOff);
    slot.dspLive.abKind = quantapDSPABKindPEQCurve;
    slot.dspLive.abToneBypass = 0;
    slot.dspLive.compareToneGen = 1;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareGraph, initialGraph);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareTone, initialTone);

    // Reverse -6.02 dB -> 0 dB transition (PEQCurve -> PEQOff) must also reuse lane B.
    quantap_source_to_sink_stage_track_pre_gain(-6.020599913279624, 1, 0.0);
    quantap::sourcesink::halPromoteNextTrackPreGainAt(0u);
    slot.dspLive.abKind = quantapDSPABKindPEQOff;
    slot.dspLive.abToneBypass = 1;
    slot.dspLive.compareToneGen = 0;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareGraph, initialGraph);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareTone, initialTone);

    // Switching to an active non-flat compare PEQ preset MUST rebuild lane B.
    QuantapToneSpec activePreset{};
    activePreset.on = 1;
    activePreset.trimDb = -3.0;
    quantap_source_to_sink_stage_tone_spec(1, &activePreset);
    slot.dspLive.abKind = quantapDSPABKindPEQCurve;
    slot.dspLive.abToneBypass = 0;
    slot.dspLive.compareToneGen = 2;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph != initialGraph);

    // DSP preset + PEQ bypass also reuses lane B across abToneBypass 1 <-> 0 when flat.
    quantap_source_to_sink_stage_tone_spec(1, &flatOff);
    slot.dspLive.abKind = quantapDSPABKindDSP;
    slot.dspLive.compare = snap;
    slot.dspLive.abToneBypass = 1;
    slot.dspLive.compareToneGen = 0;
    quantap::sourcesink::halApplyAB(&slot);
    auto* const dspGraph = slot.hal.dspCompareGraph;
    auto* const dspTone = slot.hal.dspCompareTone;
    QUANTAP_NATIVE_EXPECT(dspGraph != nullptr);

    slot.dspLive.abToneBypass = 0;
    slot.dspLive.compareToneGen = 1;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareGraph, dspGraph);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspCompareTone, dspTone);

    quantap::sourcesink::halDropCompare(&slot);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 0, 0.0);
    slot.hal.dspRun = nullptr;
    slot.hal.dspGraph = nullptr;
    slot.hal.dspTone = nullptr;
    quantap_dsp_run_destroy(run);
    quantap_dsp_live_graph_destroy(graph);
    quantap_tone_eq_destroy(tone);
}

void testSpectrumRingFillSourceToSinkNullGuards() {
    int32_t lanes = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_ring_fill_source_to_sink_dsp(nullptr, nullptr, nullptr, nullptr, nullptr, &lanes), 0);
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(1024, 512);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_ring_fill_source_to_sink_dsp(ring, nullptr, nullptr, nullptr, nullptr, &lanes), 0);
    quantap_spectrum_ring_destroy(ring);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkABPolicyTests) {
    testABHelpersAndAlignmentMath();
    testHALApplyABRoutesDualHoldAndDropCompare();
    testHALApplyABReusesFlatCompareToneAcrossBypassPreGainTransition();
    testSpectrumRingFillSourceToSinkNullGuards();
}
