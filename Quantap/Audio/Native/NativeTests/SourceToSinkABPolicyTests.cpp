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

    // Switching to Hold + PEQOff drops compare graph and enables holdDry.
    slot.dspLive.abOutput = quantapDSPABOutputHold;
    slot.dspLive.compareCrossfeedOverride = 0;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(run->abHold.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(run->holdDry.load(std::memory_order_acquire), 1);

    // Custom B Crossfeed on Hold routes through a zohHold compare block.
    slot.dspLive.compareCrossfeedOverride = 2;
    quantap::sourcesink::halApplyAB(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspCompareGraph != nullptr);
    if (slot.hal.dspCompareGraph != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dsp_live_graph_block(static_cast<QuantapDSPLiveGraph*>(slot.hal.dspCompareGraph))->zohHold, 1);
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

QUANTAP_NATIVE_BELT_VOID(SourceToSinkABPolicyTests) {
    testABHelpersAndAlignmentMath();
    testHALApplyABRoutesDualHoldAndDropCompare();
    testSpectrumRingFillSourceToSinkNullGuards();
}
