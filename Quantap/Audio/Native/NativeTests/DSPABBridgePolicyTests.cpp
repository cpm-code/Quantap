#include "DSPABBridge.h"
#include "DSPBlockXInternal.h"
#include "NativeTestAssert.hpp"
#include "QuantapTestHooks.h"
#include "DSPBlock.h"
#include "DSPCrossfeed.h"
#include "DSPKernelBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
#include "DSPEndpointReconcileSession.h"
#include "HostPipeSamplePolicyBridge.h"
#include "TrackRateNotify.h"
#include <cstring>
#include "DSPEngineControlSession.h"
#include <string>

namespace sub_0 {
namespace {

void testSlotCycleAndOutput() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_slot_cycle(quantapDSPABSlotLive, 1), quantapDSPABSlotPreset);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_slot_cycle(quantapDSPABSlotLive, 0), quantapDSPABSlotBypass);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_slot_cycle(quantapDSPABSlotPreset, 1), quantapDSPABSlotBypass);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_slot_cycle(quantapDSPABSlotBypass, 1), quantapDSPABSlotLive);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_cycle_action_resolve(1), quantapDSPABCycleCycle);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_cycle_action_resolve(0), quantapDSPABCycleNeedsDSP);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_output_resolve(quantapDSPABSlotBypass, quantapDSPABSlotLive),
        quantapDSPABOutputHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_output_resolve(quantapDSPABSlotLive, quantapDSPABSlotLive),
        quantapDSPABOutputLiveFIR);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_output_resolve(quantapDSPABSlotLive, quantapDSPABSlotBypass),
        quantapDSPABOutputDual);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_output_needs_dual(quantapDSPABSlotLive, quantapDSPABSlotBypass, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_output_needs_dual(quantapDSPABSlotLive, quantapDSPABSlotBypass, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_output_effective(
            quantapDSPABSlotLive, quantapDSPABSlotBypass, 0),
        quantapDSPABOutputLiveFIR);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_output_effective(
            quantapDSPABSlotLive, quantapDSPABSlotBypass, 1),
        quantapDSPABOutputDual);
}

void testKindGateKickPadResolved() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_kind_resolve(quantapDSPABSlotLive, quantapDSPABSlotLive), quantapDSPABKindNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_kind_resolve(quantapDSPABSlotPreset, quantapDSPABSlotLive), quantapDSPABKindDSP);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_kind_resolve(quantapDSPABSlotLive, quantapDSPABSlotBypass),
        quantapDSPABKindPEQOff);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_kind_resolve(quantapDSPABSlotLive, quantapDSPABSlotPreset),
        quantapDSPABKindPEQCurve);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_target_needs_dual_interpolator(quantapDSPABTargetHold), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_target_needs_dual_interpolator(quantapDSPABTargetDSP), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_on(quantapDSPABSlotLive, quantapDSPABSlotLive), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_on(quantapDSPABSlotBypass, quantapDSPABSlotLive), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_action_resolve(0, 1, quantapDSPABSlotLive, quantapDSPABSlotLive),
        quantapDSPABGateNeedsDSP);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_action_resolve(1, 1, quantapDSPABSlotBypass, quantapDSPABSlotLive),
        quantapDSPABGateAlreadyOn);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_action_resolve(1, 1, quantapDSPABSlotLive, quantapDSPABSlotLive),
        quantapDSPABGateHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_gate_action_resolve(1, 0, quantapDSPABSlotLive, quantapDSPABSlotLive),
        quantapDSPABGateLive);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_should_kick_second_interpolator(1, quantapDSPABKindDSP), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dspab_should_kick_second_interpolator(1, quantapDSPABKindNone), 0);

    const QuantapDSPABTapPad pad = quantap_dspab_tap_pad_frames(10, 40);
    QUANTAP_NATIVE_EXPECT_EQ(pad.padA, 30);
    QUANTAP_NATIVE_EXPECT_EQ(pad.padB, 0);
    const QuantapDSPABTapPad padB = quantap_dspab_tap_pad_frames(40, 10);
    QUANTAP_NATIVE_EXPECT_EQ(padB.padA, 0);
    QUANTAP_NATIVE_EXPECT_EQ(padB.padB, 30);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_resolved_l_matches(4, 4, 4, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_resolved_l_matches(4, 4, 8, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_resolved_l_matches(4, 4, 8, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dspab_resolved_l_matches(99, 4, 0, 8), 1);
}

void testVerdict() {
    QuantapDSPABVerdict v = quantap_dspab_verdict(
        quantapDSPABTargetHold, 0, 4, 1, 0, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockDSPOff);

    v = quantap_dspab_verdict(
        quantapDSPABTargetHold, 1, 4, 0, 0, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockAllow);

    v = quantap_dspab_verdict(
        quantapDSPABTargetPEQOff, 1, 4, 0, 0, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPEQNeedsShaping);

    v = quantap_dspab_verdict(
        quantapDSPABTargetDSP, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPresetMissing);

    v = quantap_dspab_verdict(
        quantapDSPABTargetDSP, 1, 4, 1, 1, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPresetDSPOff);

    v = quantap_dspab_verdict(
        quantapDSPABTargetDSP, 1, 4, 1, 1, 1, 1, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPresetSameParameters);

    v = quantap_dspab_verdict(
        quantapDSPABTargetDSP, 1, 4, 1, 1, 1, 0, 1, 8, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPresetDifferentL);
    QUANTAP_NATIVE_EXPECT_EQ(v.liveL, 4);
    QUANTAP_NATIVE_EXPECT_EQ(v.wantL, 8);

    v = quantap_dspab_verdict(
        quantapDSPABTargetDSP, 1, 4, 1, 1, 1, 0, 1, 4, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockAllow);

    v = quantap_dspab_verdict(
        quantapDSPABTargetPEQ, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPresetMissing);

    v = quantap_dspab_verdict(
        quantapDSPABTargetPEQ, 1, 4, 1, 0, 0, 0, 0, 0, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockPEQNotShaping);

    v = quantap_dspab_verdict(
        quantapDSPABTargetPEQ, 1, 4, 1, 0, 0, 0, 0, 0, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(v.block, quantapDSPABBlockAllow);
}

void testSymmetricEgressAlignmentAndToneDelay() {
    const QuantapDSPABTapPad padA = quantap_dspab_egress_pad_frames(13, 47);
    QUANTAP_NATIVE_EXPECT_EQ(padA.padA, 34);
    QUANTAP_NATIVE_EXPECT_EQ(padA.padB, 0);
    const QuantapDSPABTapPad padB = quantap_dspab_egress_pad_frames(100, 25);
    QUANTAP_NATIVE_EXPECT_EQ(padB.padA, 0);
    QUANTAP_NATIVE_EXPECT_EQ(padB.padB, 75);
    const QuantapDSPABTapPad padEqual = quantap_dspab_egress_pad_frames(42, 42);
    QUANTAP_NATIVE_EXPECT_EQ(padEqual.padA, 0);
    QUANTAP_NATIVE_EXPECT_EQ(padEqual.padB, 0);

    // Non-multiple-of-L DAC-sample delay (37 samples across 32-sample blocks).
    constexpr int kBlocks = 4;
    constexpr int kBlockFrames = 32;
    constexpr int kTotal = kBlocks * kBlockFrames;
    constexpr int kDelay = 37;
    std::vector<double> inL(kTotal, 0.0), inR(kTotal, 0.0), outL(kTotal, 0.0), outR(kTotal, 0.0);
    for (int i = 0; i < kTotal; ++i) {
        inL[static_cast<size_t>(i)] = static_cast<double>(i + 1);
        inR[static_cast<size_t>(i)] = -static_cast<double>(i + 1);
    }
    quantap_planar_double_delay_probe(inL.data(), inR.data(), outL.data(), outR.data(), kBlocks, kBlockFrames, kDelay);
    for (int i = 0; i < kDelay; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(outL[static_cast<size_t>(i)], 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(outR[static_cast<size_t>(i)], 0.0);
    }
    for (int i = kDelay; i < kTotal; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(outL[static_cast<size_t>(i)], static_cast<double>(i - kDelay + 1));
        QUANTAP_NATIVE_EXPECT_EQ(outR[static_cast<size_t>(i)], -static_cast<double>(i - kDelay + 1));
    }

    // ToneEQ group delay: 0 for bypass, peak index for IR.
    QuantapToneEQ* eq = quantap_tone_eq_create(48'000.0, 1);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    if (eq != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_eq_group_delay_tap_frames(eq), 0);
        double ir[129] = {};
        ir[64] = 1.0;
        QuantapToneBlob blob{};
        blob.bypass = 0;
        blob.trimGain = 1.0;
        blob.nTaps = 129;
        blob.ir = ir;
        quantap_tone_eq_load(eq, &blob);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_eq_group_delay_tap_frames(eq), 64);
        quantap_tone_eq_destroy(eq);
    }

    quantap_dsp_run_set_compare_crossfeed(nullptr, 2);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPABBridgePolicyTests) {
    testSlotCycleAndOutput();
    testKindGateKickPadResolved();
    testVerdict();
    testSymmetricEgressAlignmentAndToneDelay();
}

} // namespace sub_0

namespace sub_1 {
namespace {

// 48 kHz × 16 = 768 kHz stereo, live block size, shipped default kernel.
constexpr double kSourceHz = 48'000.0;
constexpr int kMultiplier = 16;
constexpr int kBlockFrames = 4'096;
constexpr int kWarmBlocks = 8;
constexpr int kTimedBlocks = 24;
constexpr int kPEQBands = 10;
// Median block must stay under half the real-time period.
constexpr double kMaxBudgetFraction = 0.5;

struct StageNanos {
    std::vector<double> total;
    std::vector<double> widen;
    std::vector<double> peq;
    std::vector<double> render;
    std::vector<double> limit;
    std::vector<double> pack;
};

double median(std::vector<double> values) {
    if (values.empty()) return 0;
    std::ranges::sort(values);
    return values[values.size() / 2];
}

std::vector<double> peqSections(double fs = kSourceHz) {
    std::vector<double> sos;
    for (int i = 0; i < kPEQBands; ++i) {
        QuantapToneSOSCoeff c{};
        const double hz = 40.0 * std::pow(2.0, i);
        const double db = (i % 2 == 0) ? 3.0 : -3.0;
        if (quantap_tone_sos_make(0, 0, 1, hz, db, 1.0, fs, &c) == 0) continue;
        sos.insert(sos.end(), {c.b0, c.b1, c.b2, c.a1, c.a2});
    }
    return sos;
}

std::vector<int32_t> musicWords() {
    std::vector<int32_t> words((size_t)kBlockFrames * 2);
    for (int i = 0; i < kBlockFrames; ++i) {
        const double t = (double)i / kSourceHz;
        const double x = 0.3 * std::sin(2.0 * M_PI * 997.0 * t) + 0.2 * std::sin(2.0 * M_PI * 6'101.0 * t);
        words[(size_t)i * 2] = (int32_t)std::llround(x * 2'147'483'647.0);
        words[(size_t)i * 2 + 1] = (int32_t)std::llround(-x * 2'147'483'647.0);
    }
    return words;
}

StageNanos timeLiveChain(int phase, int convolve, int taps) {
    StageNanos out;
    QuantapToneEQ* tone = quantap_tone_eq_create(kSourceHz, 0);
    const std::vector<double> sos = peqSections();
    QuantapToneBlob blob{};
    blob.sos = sos.data();
    blob.nSections = (int)(sos.size() / 5);
    blob.trimGain = 0.7;
    blob.kind = "headroom peq";
    quantap_tone_eq_load(tone, &blob);
    QuantapDSPLiveAssembleRequest request{};
    request.phase = phase;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = convolve;
    request.hpssSplit = quantapDSPHybridSplitHPSS;
    request.taps = taps;
    request.sampleRate = kSourceHz;
    request.frames = kBlockFrames;
    request.multiplier = kMultiplier;
    request.outFrames = kBlockFrames * kMultiplier;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 1;
    request.tone = tone;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    if (assembled.graph != nullptr) {
        const std::vector<int32_t> words = musicWords();
        std::vector<uint8_t> packed((size_t)kBlockFrames * kMultiplier * 2 * 4);
        std::vector<float> toneTap((size_t)kBlockFrames * 2);
        for (int b = 0; b < kWarmBlocks + kTimedBlocks; ++b) {
            QuantapDSPLiveProcessResult result{};
            const auto start = std::chrono::steady_clock::now();
            quantap_dsp_live_graph_process_words(
                assembled.graph, words.data(), packed.data(), toneTap.data(), 0, 24, 0, &result);
            const auto stop = std::chrono::steady_clock::now();
            if (b < kWarmBlocks) continue;
            out.total.push_back((double)std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count());
            out.widen.push_back((double)result.nanos.widen);
            out.peq.push_back((double)result.nanos.peq);
            out.render.push_back((double)result.nanos.render);
            out.limit.push_back((double)result.nanos.limit);
            out.pack.push_back((double)result.nanos.pack);
        }
    }
    quantap_dsp_live_graph_destroy(assembled.graph);
    quantap_tone_eq_destroy(tone);
    return out;
}

void expectHeadroom(const char* label, int phase, int convolve, int taps) {
    const StageNanos n = timeLiveChain(phase, convolve, taps);
    const double budget = quantap_live_pipeline_block_budget_ns(kSourceHz, kBlockFrames);
    const double total = median(n.total);
    std::fprintf(
        stderr,
        "dsp-headroom 768k %s: total %.1f%% (widen %.1f peq %.1f render %.1f limit %.1f pack %.1f) of %.1f ms\n",
        label,
        100.0 * total / budget,
        100.0 * median(n.widen) / budget,
        100.0 * median(n.peq) / budget,
        100.0 * median(n.render) / budget,
        100.0 * median(n.limit) / budget,
        100.0 * median(n.pack) / budget,
        budget / 1e6);
    QUANTAP_NATIVE_EXPECT_EQ(n.total.size(), (size_t)kTimedBlocks);
    QUANTAP_NATIVE_EXPECT(total > 0);
    QUANTAP_NATIVE_EXPECT(total < kMaxBudgetFraction * budget);
}

// Crossfeed at the top DSP-on source rate (384 kHz × 2), Wide + bass centre.
void expectCrossfeedHeadroomAtTopRate() {
    constexpr double kTopHz = 384'000.0;
    QuantapDSPLiveAssembleRequest request{};
    request.phase = quantapDSPPhaseLinear;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = quantapDSPConvolvePolyphase;
    request.hpssSplit = quantapDSPHybridSplitHPSS;
    request.taps = quantap_dsp_sinc_tap_length_default();
    request.sampleRate = kTopHz;
    request.frames = kBlockFrames;
    request.multiplier = 2;
    request.outFrames = kBlockFrames * 2;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 1;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    if (assembled.graph == nullptr) return;
    quantap_dsp_block_set_crossfeed(quantap_dsp_live_graph_block(assembled.graph), quantapCrossfeedWide | quantapCrossfeedBassCentre);
    const std::vector<int32_t> words = musicWords();
    std::vector<uint8_t> packed((size_t)kBlockFrames * 2 * 2 * 4);
    std::vector<double> xfeed;
    for (int b = 0; b < kWarmBlocks + kTimedBlocks; ++b) {
        QuantapDSPLiveProcessResult result{};
        quantap_dsp_live_graph_process_words(assembled.graph, words.data(), packed.data(), nullptr, 0, 24, 0, &result);
        if (b >= kWarmBlocks) xfeed.push_back((double)result.nanos.xfeed);
    }
    quantap_dsp_live_graph_destroy(assembled.graph);
    const double budget = quantap_live_pipeline_block_budget_ns(kTopHz, kBlockFrames);
    const double share = median(xfeed) / budget;
    std::fprintf(stderr, "dsp-headroom 384k crossfeed: %.3f%% of %.2f ms\n", 100.0 * share, budget / 1e6);
    QUANTAP_NATIVE_EXPECT(median(xfeed) > 0);
    // Unoptimised test build; the shipped -O3 stage is several times cheaper.
    QUANTAP_NATIVE_EXPECT(share < 0.05);
}

void testOneXChainAt768kFitsBudget() {
    constexpr double kHz = 768'000.0;
    constexpr int kL = 1;
    QuantapToneEQ* tone = quantap_tone_eq_create(kHz, 0);
    const std::vector<double> sos = peqSections(kHz);
    QuantapToneBlob blob{};
    blob.sos = sos.data();
    blob.nSections = (int)(sos.size() / 5);
    blob.trimGain = 0.7;
    blob.kind = "headroom peq";
    quantap_tone_eq_load(tone, &blob);
    QuantapDSPLiveAssembleRequest request{};
    request.phase = quantapDSPPhaseLinear;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = quantapDSPConvolvePolyphase;
    request.taps = quantap_dsp_sinc_tap_length_default();
    request.sampleRate = kHz;
    request.frames = kBlockFrames;
    request.multiplier = kL;
    request.outFrames = kBlockFrames;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 1;
    request.tone = tone;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    std::vector<double> totals;
    if (assembled.graph != nullptr) {
        if (QuantapDSPBlock* b = quantap_dsp_live_graph_block(assembled.graph)) {
            quantap_dsp_block_set_crossfeed(b, quantapCrossfeedNatural);
        }
        const std::vector<int32_t> words = musicWords();
        std::vector<uint8_t> packed((size_t)kBlockFrames * 2 * 4);
        std::vector<float> toneTap((size_t)kBlockFrames * 2);
        for (int b = 0; b < kWarmBlocks + kTimedBlocks; ++b) {
            QuantapDSPLiveProcessResult result{};
            const auto start = std::chrono::steady_clock::now();
            quantap_dsp_live_graph_process_words(
                assembled.graph, words.data(), packed.data(), toneTap.data(), 0, 24, 0, &result);
            const auto stop = std::chrono::steady_clock::now();
            if (b < kWarmBlocks) continue;
            totals.push_back((double)std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count());
        }
    }
    quantap_dsp_live_graph_destroy(assembled.graph);
    quantap_tone_eq_destroy(tone);
    const double budget = quantap_live_pipeline_block_budget_ns(kHz, kBlockFrames);
    const double share = median(totals) / budget;
    std::fprintf(stderr, "dsp-headroom 768k 1x: %.3f%% of %.2f ms\n", 100.0 * share, budget / 1e6);
    QUANTAP_NATIVE_EXPECT(share < kMaxBudgetFraction);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCPUHeadroomTests) {
    const int taps = quantap_dsp_sinc_tap_length_default();
    expectHeadroom("hybrid-transient spectral-mix", quantapDSPPhaseHybridTransient, quantapDSPConvolveSpectralMix, taps);
    expectHeadroom("linear polyphase", quantapDSPPhaseLinear, quantapDSPConvolvePolyphase, taps);
    expectCrossfeedHeadroomAtTopRate();
    testOneXChainAt768kFitsBudget();
}

} // namespace sub_1

namespace sub_2 {
namespace {

QuantapDSPEndpointReconcileSamplePolicyIn makePlayingIn() {
    QuantapDSPEndpointReconcileSamplePolicyIn in{};
    in.sessionOn = 1;
    in.usesLocalDAC = 1;
    in.hasGlobal = 1;
    in.global = 1;
    in.hasRowDSPEnabled = 1;
    in.rowDSPEnabled = 1;
    in.huntPhase = quantapTrackRatePhasePlaying;
    in.rendererMaxBits = 32;
    return in;
}

void testNullIsNoop() {
    quantap_dsp_endpoint_reconcile_decide(nullptr, nullptr);
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
}

void testKeepWithoutHeal() {
    const auto in = makePlayingIn();
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
}

void testKeepHealsStaleUIDLocalVsRemote() {
    auto in = makePlayingIn();
    in.userChoseOff = 1;
    in.global = 0;
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logKind, quantapDSPEndpointReconcileLogHeal);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 1);
    QUANTAP_NATIVE_EXPECT(plan.logLine[0] != '\0');

    in.usesLocalDAC = 0;
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logKind, quantapDSPEndpointReconcileLogHeal);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 0);
}

void testBlockedSessionClampsOrKeeps() {
    auto in = makePlayingIn();
    in.blocked = 1;
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clampOff, 1);

    in.sessionOn = 0;
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
}

void testRestoreAppliesBitsAndLogs() {
    auto in = makePlayingIn();
    in.sessionOn = 0;
    in.rowHasMode = 1;
    in.rowMode = 4;
    in.currentMode = 0;
    in.rowHasBits = 1;
    in.rowBits = 99;
    in.currentBits = 24;
    in.rendererMaxBits = 24;
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.restore, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyStoredBits, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.storedBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writeBitsPrefs, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logKind, quantapDSPEndpointReconcileLogRestored);
    QUANTAP_NATIVE_EXPECT(plan.logLine[0] != '\0');

    in.isPreview = 1;
    in.rowMode = 99;
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writeBitsPrefs, 0);
}

void testRestoreSkipsMatchingBitsAndGlobalFallback() {
    QuantapDSPEndpointReconcileSamplePolicyIn in{};
    in.sessionOn = 0;
    in.usesLocalDAC = 0;
    in.hasGlobal = 1;
    in.global = 1;
    in.huntPhase = quantapTrackRatePhasePlaying;
    in.rowHasMode = 1;
    in.rowMode = 2;
    in.currentMode = 2;
    in.rowHasBits = 1;
    in.rowBits = 24;
    in.currentBits = 24;
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.restore, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyStoredBits, 0);
}

void testHuntKeepsStoredOn() {
    auto in = makePlayingIn();
    in.sessionOn = 0;
    in.huntPhase = quantapTrackRatePhaseHunting;
    QuantapDSPEndpointReconcilePlanOut plan{};
    quantap_dsp_endpoint_reconcile_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPEndpointReconcileSessionPolicyTests) {
    testNullIsNoop();
    testKeepWithoutHeal();
    testKeepHealsStaleUIDLocalVsRemote();
    testBlockedSessionClampsOrKeeps();
    testRestoreAppliesBitsAndLogs();
    testRestoreSkipsMatchingBitsAndGlobalFallback();
    testHuntKeepsStoredOn();
}

} // namespace sub_2

namespace sub_3 {
namespace {

void testCeilingDecideAllBranches() {
    quantap_dsp_limit_ceiling_decide(-0.1, -0.1, 0, nullptr);
    QuantapDSPLimitCeilingPlanOut plan = {};
    quantap_dsp_limit_ceiling_decide(-0.08, -0.1, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.unchanged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.nextCeilingCode, quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT(std::fabs(plan.nextCeilingDb + 0.1) < 1e-12);

    quantap_dsp_limit_ceiling_decide(-0.05, -0.1, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.unchanged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.nextCeilingCode, quantapDSPLimitCeilingTight);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(plan.logLine, "true-peak ceiling") != nullptr);

    quantap_dsp_limit_ceiling_decide(-1.5, -0.1, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.unchanged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 0);
}

void testRemoteMenuDecideAllBranches() {
    quantap_dsp_remote_menu_decide(0, 0, 0, 0, nullptr);
    QuantapDSPRemoteMenuPlanOut plan = {};
    quantap_dsp_remote_menu_decide(0, 0, 4, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);

    quantap_dsp_remote_menu_decide(1, 1, 4, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.menuOff, 1);

    quantap_dsp_remote_menu_decide(1, 0, 4, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.menuOff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clampedMode, 4);
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyPipeOn, 1);

    quantap_dsp_remote_menu_decide(1, 0, 2, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyPipeOn, 0);
}

void testRememberedChainShowsWaitingOnlyWhenCaptureIdle() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remembered_chain_shows_waiting(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remembered_chain_shows_waiting(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remembered_chain_shows_waiting(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remembered_chain_shows_waiting(1, 1), 0);
}

void testRememberedChainLogFormatCapsLabels() {
    char buf[192] = {};
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_remembered_chain_log_format("44.1k/24", "88.2k/24", "32-bit", buf, 192) != 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Chain armed Music 44.1k/24 → HAL 88.2k/24 (DAC 32-bit)") == 0);

    const std::string longMusic(80, 'm');
    const std::string longDAC(90, 'd');
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_remembered_chain_log_format(longMusic.c_str(), "c", longDAC.c_str(), buf, 192) != 0);
    const std::string line(buf);
    QUANTAP_NATIVE_EXPECT(line.find(std::string(47, 'm') + " → HAL c") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(line.find(std::string(48, 'm')) == std::string::npos);
    QUANTAP_NATIVE_EXPECT(line.find("(DAC " + std::string(63, 'd') + ")") != std::string::npos);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remembered_chain_log_format("a", "b", "c", nullptr, 192), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPEngineControlSessionPolicyTests) {
    testCeilingDecideAllBranches();
    testRemoteMenuDecideAllBranches();
    testRememberedChainShowsWaitingOnlyWhenCaptureIdle();
    testRememberedChainLogFormatCapsLabels();
}

} // namespace sub_3
