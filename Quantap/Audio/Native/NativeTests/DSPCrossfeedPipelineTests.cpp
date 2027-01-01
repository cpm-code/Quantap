#include "DSPBlock.h"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "DSPCrossfeedTestSupport.hpp"
#include "DSPKernelBridge.h"
#include "LivePipelineBridge.h"
#include "DACClockIntent.h"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "RTAllocGuard.hpp"

#include <cstring>

namespace {

using namespace xfeedtest;
using quantap::sourcesink::Slot;

constexpr double kFs = kPCMRate48000;
constexpr int kFrames = 1024;

QuantapDSPLiveGraph* openGraph() {
    QuantapDSPLiveAssembleRequest request{};
    request.phase = quantapDSPPhaseMinimum;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = quantapDSPConvolvePolyphase;
    request.hpssSplit = quantapDSPHybridSplitHPSS;
    request.taps = quantap_dsp_sinc_tap_length_default();
    request.sampleRate = kFs;
    request.frames = kFrames;
    request.multiplier = 2;
    request.outFrames = kFrames * 2;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 7;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    return assembled.graph;
}

std::vector<int32_t> words(const Stereo& s) {
    std::vector<int32_t> w((size_t)kFrames * 2);
    for (int i = 0; i < kFrames; ++i) {
        w[(size_t)i * 2] = (int32_t)std::llround(s.l[(size_t)i] * 2'147'483'647.0);
        w[(size_t)i * 2 + 1] = (int32_t)std::llround(s.r[(size_t)i] * 2'147'483'647.0);
    }
    return w;
}

struct GraphRun {
    std::vector<uint8_t> packed;
    std::vector<float> tap;
    QuantapDSPNanos nanos{};
};

/// Runs `blocks` blocks of `in` through a fresh graph with crossfeed `code`.
GraphRun runGraph(int32_t code, const Stereo& in, int blocks) {
    GraphRun out;
    QuantapDSPLiveGraph* graph = openGraph();
    if (graph == nullptr) return out;
    quantap_dsp_block_set_crossfeed(quantap_dsp_live_graph_block(graph), code);
    const std::vector<int32_t> w = words(in);
    std::vector<uint8_t> packed((size_t)kFrames * 2 * 2 * 4);
    std::vector<float> tap((size_t)kFrames * 2);
    for (int b = 0; b < blocks; ++b) {
        QuantapDSPLiveProcessResult result{};
        quantap_dsp_live_graph_process_words(graph, w.data(), packed.data(), tap.data(), 0, 24, 0, &result);
        out.packed.insert(out.packed.end(), packed.begin(), packed.end());
        out.nanos = result.nanos;
    }
    out.tap = tap;
    quantap_dsp_live_graph_destroy(graph);
    return out;
}

void testMonoIsBitExactThroughWholeGraph() {
    const Stereo in = mono(kFrames, 71);
    const GraphRun off = runGraph(0, in, 6);
    const GraphRun wide = runGraph(7, in, 6);
    QUANTAP_NATIVE_EXPECT(!off.packed.empty());
    QUANTAP_NATIVE_EXPECT(off.packed == wide.packed);
}

void testStereoChangesThroughGraph() {
    const Stereo in = noise(kFrames, 72);
    QUANTAP_NATIVE_EXPECT(runGraph(0, in, 3).packed != runGraph(2, in, 3).packed);
}

void testAnalyserTapShowsCrossfedSignal() {
    Stereo in = sine(kFrames, 375, kFs, 0.5, 0);
    const GraphRun off = runGraph(0, in, 4);
    const GraphRun on = runGraph(3, in, 4);
    float offRight = 0, onRight = 0;
    for (int i = 0; i < kFrames; ++i) {
        offRight = std::max(offRight, std::fabs(off.tap[(size_t)i * 2 + 1]));
        onRight = std::max(onRight, std::fabs(on.tap[(size_t)i * 2 + 1]));
    }
    QUANTAP_NATIVE_EXPECT(offRight == 0.0f);
    // 375 Hz sits under the 650 Hz corner: about 0.31 × the left level crosses over.
    QUANTAP_NATIVE_EXPECT(onRight > 0.1f);
    QUANTAP_NATIVE_EXPECT(onRight < 0.3f);
}

void testCrossfeedHasItsOwnTiming() {
    const Stereo in = noise(kFrames, 73);
    uint64_t onBest = 0;
    uint64_t offBest = 0;
    for (int i = 0; i < 5; ++i) {
        const uint64_t on = runGraph(3, in, 3).nanos.xfeed;
        const uint64_t off = runGraph(0, in, 3).nanos.xfeed;
        if (i == 0 || on < onBest) onBest = on;
        if (i == 0 || off < offBest) offBest = off;
    }
    QUANTAP_NATIVE_EXPECT(onBest > 0);
    QUANTAP_NATIVE_EXPECT(offBest < onBest);
}

void testBlockResetAndRateKeepRequestedCode() {
    QuantapDSPLiveGraph* graph = openGraph();
    if (graph == nullptr) return;
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(graph);
    quantap_dsp_block_set_crossfeed(b, 6);
    QUANTAP_NATIVE_EXPECT_EQ(b->xfeed.requested.load(), 6);
    QUANTAP_NATIVE_EXPECT_DBL(b->xfeed.sampleRate, kFs);
    quantap_dsp_block_reset(b);
    QUANTAP_NATIVE_EXPECT_EQ(b->xfeed.primed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(b->xfeed.requested.load(), 6);
    dspBlockApplyRateRT(b, 96000, nullptr, 0, false);
    QUANTAP_NATIVE_EXPECT_DBL(b->xfeed.sampleRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(b->xfeed.requested.load(), 6);
    quantap_dsp_block_set_crossfeed(nullptr, 3);
    quantap_dsp_live_graph_destroy(graph);
}

void testProcessAllocatesNothing() {
    auto xf = make(384000, 7);
    Stereo s = noise(4096, 74);
    quantap::native_test::rtAllocArm();
    run(xf.get(), s, 4096);
    quantap_crossfeed_request(xf.get(), 2);
    run(xf.get(), s, 512);
    quantap_crossfeed_prepare(xf.get(), 192000);
    quantap_crossfeed_reset(xf.get());
    run(xf.get(), s, 4096);
    const auto counts = quantap::native_test::rtAllocDisarm();
    QUANTAP_NATIVE_EXPECT_EQ(counts.total(), (uint64_t)0);
}

void stageCrossfeed(Slot& slot, int32_t code) {
    QuantapSourceToSinkLiveRun live{};
    live.limitCeilingDb = -1.0;
    live.crossfeedCode = code;
    quantap::sourcesink::stageDSPState(&slot, nullptr, live);
}

void testLiveRunCarriesCrossfeedToRun() {
    Slot slot{};
    QuantapDSPRun* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    stageCrossfeed(slot, 7);
    quantap::sourcesink::applyStagedDSPSettings(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.dspLive.crossfeedCode, 7);
    quantap::sourcesink::halApplyLiveRunCommands(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(run->crossfeed.load(std::memory_order_acquire), 7);
    stageCrossfeed(slot, 0x7fc);
    quantap::sourcesink::applyStagedDSPSettings(&slot);
    quantap::sourcesink::halApplyLiveRunCommands(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(run->crossfeed.load(std::memory_order_acquire), 0);
    quantap_dsp_run_set_crossfeed(run, 2);
    QUANTAP_NATIVE_EXPECT_EQ(run->crossfeed.load(std::memory_order_acquire), 2);
    quantap_dsp_run_set_crossfeed(nullptr, 2);
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
    stageCrossfeed(slot, 0);
}

void testCrossfeedChangeNeedsNoRebuild() {
    Slot slot{};
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 2;
    slot.settings.endpointBits = 16;
    slot.settings.dspOutputBits = 24;
    slot.settings.dspOutputCeilingBits = 32;
    slot.facts.confirmBits = 24;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    QuantapDSPRun* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    slot.hal.dspMultiplier = 2;
    slot.hal.dspParkHz = kPCMRate44100;
    const quantap::sourcesink::DSPWidths built = quantap::sourcesink::dspWidths(&slot);
    slot.hal.dspEmitBits = built.emitBits;
    slot.hal.dspRingBpf = built.ringBpf;
    stageCrossfeed(slot, 0);
    quantap::sourcesink::applyStagedDSPSettings(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halDSPNeedsConfigure(&slot), 0);
    for (int32_t code : {1, 2, 3, 7, 0}) {
        stageCrossfeed(slot, code);
        quantap::sourcesink::applyStagedDSPSettings(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(slot.dspLive.crossfeedCode, code);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halDSPNeedsConfigure(&slot), 0);
    }
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
}

void testEndpointPatchStoresCrossfeed() {
    QuantapLocalDACEndpointRecord row{};
    row.hasWireBits = 1;
    row.wireBitsValue = 24;
    QuantapLocalDACEndpointRecord patch{};
    patch.hasCrossfeedCode = 1;
    patch.crossfeedCodeValue = 6;
    quantap_local_dac_endpoint_record_apply_patch(&row, &patch);
    QUANTAP_NATIVE_EXPECT_EQ(row.hasCrossfeedCode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(row.crossfeedCodeValue, 6);
    QUANTAP_NATIVE_EXPECT_EQ(row.wireBitsValue, 24);
    // Off is a saved choice too, not "never set".
    patch.crossfeedCodeValue = 0;
    quantap_local_dac_endpoint_record_apply_patch(&row, &patch);
    QUANTAP_NATIVE_EXPECT_EQ(row.hasCrossfeedCode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(row.crossfeedCodeValue, 0);
}

void testEndpointPatchWithoutCrossfeedKeepsIt() {
    QuantapLocalDACEndpointRecord row{};
    row.hasCrossfeedCode = 1;
    row.crossfeedCodeValue = 3;
    QuantapLocalDACEndpointRecord patch{};
    patch.hasWireBits = 1;
    patch.wireBitsValue = 32;
    quantap_local_dac_endpoint_record_apply_patch(&row, &patch);
    QUANTAP_NATIVE_EXPECT_EQ(row.crossfeedCodeValue, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(row.hasCrossfeedCode, row.crossfeedCodeValue), 3);
    const QuantapLocalDACEndpointRecord speakers{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_restore_code(speakers.hasCrossfeedCode, speakers.crossfeedCodeValue), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedPipelineTests) {
    testMonoIsBitExactThroughWholeGraph();
    testStereoChangesThroughGraph();
    testAnalyserTapShowsCrossfedSignal();
    testCrossfeedHasItsOwnTiming();
    testBlockResetAndRateKeepRequestedCode();
    testProcessAllocatesNothing();
    testLiveRunCarriesCrossfeedToRun();
    testCrossfeedChangeNeedsNoRebuild();
    testEndpointPatchStoresCrossfeed();
    testEndpointPatchWithoutCrossfeedKeepsIt();
}
