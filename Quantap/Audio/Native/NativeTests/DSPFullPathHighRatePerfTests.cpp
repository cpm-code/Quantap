#include "DSPBlock.h"
#include "DSPBlockXInternal.h"
#include "DSPCrossfeed.h"
#include "DSPKernelBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
#include "DSPParameterPresentationBridge.h"
#include <cstring>
#include "DSPQuantizer.h"
#include "TapPackTestHelpers.hpp"
#include <cstdint>
#include "DSPParameterSession.h"
#include "DSPPolicyBridge.h"

namespace sub_0 {
namespace {

constexpr int kBlockFrames = 4'096;
constexpr int kWarmBlocks = 8;
constexpr int kTimedBlocks = 64;
constexpr int kCrossfeedCode = quantapCrossfeedWide | quantapCrossfeedBassCentre;
constexpr double kMaxBudgetFraction = 0.5;

struct Node {
    double hz;
    double db;
};

// Same shape used by the GraphicEQ rate goldens: sub-bass cut, mid lift.
constexpr Node kNodes[] = {{31.5, -12.0}, {125.0, 0.0}, {1'000.0, 6.0}};
constexpr int kNodeCount = 3;

struct Row {
    const char* label;
    double tapHz;
    int multiplier;
    int phase;
    int convolve;
    bool linearGraphic = false;
};

double percentileOf(std::vector<double> values, double frac) {
    if (values.empty()) return 0;
    std::ranges::sort(values);
    const size_t idx = std::min(values.size() - 1, static_cast<size_t>(std::ceil(frac * static_cast<double>(values.size())) - 1.0));
    return values[idx];
}

double medianOf(std::vector<double> values) {
    return percentileOf(std::move(values), 0.5);
}

std::vector<double> graphicIR(double fs, bool linearPhase) {
    double hz[kNodeCount];
    double db[kNodeCount];
    for (int i = 0; i < kNodeCount; ++i) {
        hz[i] = kNodes[i].hz;
        db[i] = kNodes[i].db;
    }
    const double signedFs = linearPhase ? -std::abs(fs) : std::abs(fs);
    std::vector<double> ir((size_t)quantap_tone_graphic_tap_count_for_rate(signedFs), 0.0);
    quantap_tone_graphic_make(hz, db, kNodeCount, signedFs, ir.data());
    return ir;
}

std::vector<int32_t> musicWords(double tapHz) {
    std::vector<int32_t> words((size_t)kBlockFrames * 2);
    for (int i = 0; i < kBlockFrames; ++i) {
        const double t = (double)i / tapHz;
        const double x =
            0.3 * std::sin(2.0 * M_PI * 997.0 * t) + 0.2 * std::sin(2.0 * M_PI * 6'101.0 * t);
        words[(size_t)i * 2] = (int32_t)std::llround(x * 2'147'483'647.0);
        words[(size_t)i * 2 + 1] = (int32_t)std::llround(-x * 2'147'483'647.0);
    }
    return words;
}

void measureRow(const Row& row) {
    const int L = row.multiplier;
    const double signedFs = row.linearGraphic ? -std::abs(row.tapHz) : std::abs(row.tapHz);
    const int graphicTaps = quantap_tone_graphic_tap_count_for_rate(signedFs);
    const int firTaps = quantap_dsp_sinc_tap_length_default();
    const std::vector<double> ir = graphicIR(row.tapHz, row.linearGraphic);
    QUANTAP_NATIVE_EXPECT_EQ((int)ir.size(), graphicTaps);

    QuantapToneEQ* tone = quantap_tone_eq_create(row.tapHz, 1);
    QuantapToneBlob blob{};
    blob.ir = ir.data();
    blob.nTaps = (int)ir.size();
    blob.trimGain = 1.0;
    blob.kind = "graphic full-path";
    quantap_tone_eq_load(tone, &blob);

    QuantapDSPLiveAssembleRequest request{};
    request.phase = row.phase;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = row.convolve;
    request.hpssSplit = quantapDSPHybridSplitHPSS;
    request.taps = firTaps;
    request.sampleRate = row.tapHz;
    request.frames = kBlockFrames;
    request.multiplier = L;
    request.outFrames = kBlockFrames * L;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 1;
    request.tone = tone;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    if (assembled.graph == nullptr) {
        quantap_tone_eq_destroy(tone);
        return;
    }
    if (QuantapDSPBlock* block = quantap_dsp_live_graph_block(assembled.graph)) {
        quantap_dsp_block_set_crossfeed(block, kCrossfeedCode);
    }

    const std::vector<int32_t> words = musicWords(row.tapHz);
    std::vector<uint8_t> packed((size_t)kBlockFrames * L * 2 * 4);
    std::vector<float> toneTap((size_t)kBlockFrames * 2);
    std::vector<double> total, widen, peq, xfeed, render, limit, pack;
    for (int b = 0; b < kWarmBlocks + kTimedBlocks; ++b) {
        QuantapDSPLiveProcessResult result{};
        const auto start = std::chrono::steady_clock::now();
        quantap_dsp_live_graph_process_words(
            assembled.graph, words.data(), packed.data(), toneTap.data(), 0, 24, 0, &result);
        const auto stop = std::chrono::steady_clock::now();
        if (b < kWarmBlocks) continue;
        total.push_back((double)std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count());
        widen.push_back((double)result.nanos.widen);
        peq.push_back((double)result.nanos.peq);
        xfeed.push_back((double)result.nanos.xfeed);
        render.push_back((double)result.nanos.render);
        limit.push_back((double)result.nanos.limit);
        pack.push_back((double)result.nanos.pack);
    }
    quantap_dsp_live_graph_destroy(assembled.graph);
    quantap_tone_eq_destroy(tone);

    const double budget = quantap_live_pipeline_block_budget_ns(row.tapHz, kBlockFrames);
    const double used = medianOf(total);
    const double usedP99 = percentileOf(total, 0.99);
    std::fprintf(
        stderr,
        "full-path %s: out=%.1f kHz graphic=%d FIR=%d med=%.3f ms (%.1f%%) p99=%.3f ms (%.1f%%) "
        "[widen %.3f/%.3f peq %.3f/%.3f xfeed %.3f/%.3f render %.3f/%.3f limit %.3f/%.3f pack %.3f/%.3f ms] "
        "of %.3f ms\n",
        row.label,
        row.tapHz * (double)L / 1'000.0,
        graphicTaps,
        firTaps,
        used / 1e6,
        100.0 * used / budget,
        usedP99 / 1e6,
        100.0 * usedP99 / budget,
        medianOf(widen) / 1e6,
        percentileOf(widen, 0.99) / 1e6,
        medianOf(peq) / 1e6,
        percentileOf(peq, 0.99) / 1e6,
        medianOf(xfeed) / 1e6,
        percentileOf(xfeed, 0.99) / 1e6,
        medianOf(render) / 1e6,
        percentileOf(render, 0.99) / 1e6,
        medianOf(limit) / 1e6,
        percentileOf(limit, 0.99) / 1e6,
        medianOf(pack) / 1e6,
        percentileOf(pack, 0.99) / 1e6,
        budget / 1e6);
    QUANTAP_NATIVE_EXPECT_EQ(total.size(), (size_t)kTimedBlocks);
    QUANTAP_NATIVE_EXPECT(used > 0);
    QUANTAP_NATIVE_EXPECT(used < kMaxBudgetFraction * budget);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPFullPathHighRatePerfTests) {
    const int firTaps = quantap_dsp_sinc_tap_length_default();
    QUANTAP_NATIVE_EXPECT_EQ(firTaps, 1'048'576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_tap_count_for_rate(705'600.0), 32'768);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_tap_count_for_rate(768'000.0), 32'768);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_tap_count_for_rate(-192'000.0), 32'768);

    const Row rows[] = {
        {"48k x16 linear polyphase",
         48'000.0,
         16,
         quantapDSPPhaseLinear,
         quantapDSPConvolvePolyphase,
         false},
        {"48k x16 hybrid spectral-mix",
         48'000.0,
         16,
         quantapDSPPhaseHybridTransient,
         quantapDSPConvolveSpectralMix,
         false},
        {"176.4k x4 linear polyphase",
         176'400.0,
         4,
         quantapDSPPhaseLinear,
         quantapDSPConvolvePolyphase,
         true},
        {"192k x4 linear polyphase",
         192'000.0,
         4,
         quantapDSPPhaseLinear,
         quantapDSPConvolvePolyphase,
         true},
        {"192k x4 hybrid spectral-mix",
         192'000.0,
         4,
         quantapDSPPhaseHybridTransient,
         quantapDSPConvolveSpectralMix,
         true},
        {"192k x4 hybrid bands HPSS",
         192'000.0,
         4,
         quantapDSPPhaseHybridBands,
         quantapDSPConvolvePolyphase,
         true},
        {"768k x1 linear polyphase",
         768'000.0,
         1,
         quantapDSPPhaseLinear,
         quantapDSPConvolvePolyphase,
         false},
        {"705.6k x1 linear polyphase",
         705'600.0,
         1,
         quantapDSPPhaseLinear,
         quantapDSPConvolvePolyphase,
         false},
    };
    for (const Row& row : rows) {
        measureRow(row);
    }
}

} // namespace sub_0

namespace sub_1 {
namespace {

bool hasChip(const QuantapDSPExplainerStoryPresentation& story, const char* text) {
    for (int32_t i = 0; i < story.chipCount; ++i) {
        if (std::strcmp(story.chipsBuf[i], text) == 0) {
            return true;
        }
    }
    return false;
}

QuantapDSPExplainerFacts makeFacts(int32_t multiplier, int32_t code) {
    QuantapDSPExplainerFacts facts{};
    facts.enabled = 1;
    facts.multiplier = multiplier;
    facts.taps = 16384;
    facts.outputBits = 24;
    facts.limitCeilingDb = -0.1;
    facts.crossfeedCode = code;
    std::snprintf(facts.outputRateLabel, sizeof(facts.outputRateLabel), "176.4 kHz");
    return facts;
}

QuantapDSPExplainerStoryPresentation paint(const QuantapDSPExplainerFacts& facts) {
    QuantapDSPExplainerStoryPresentation story{};
    quantap_dsp_explainer_story_presentation(&facts, &story);
    return story;
}

void testMakeOffHasNoCrossfeedChip() {
    const auto story = paint(makeFacts(4, quantapCrossfeedOff));
    QUANTAP_NATIVE_EXPECT(!hasChip(story, "Crossfeed"));
    QUANTAP_NATIVE_EXPECT(hasChip(story, "Limit −0.1 dBFS") || story.chipCount > 0);
}

void testMakeNaturalShowsCrossfeedAfterPEQPath() {
    auto facts = makeFacts(4, quantapCrossfeedNatural);
    facts.toneShaping = 1;
    const auto story = paint(facts);
    QUANTAP_NATIVE_EXPECT(hasChip(story, "PEQ"));
    QUANTAP_NATIVE_EXPECT(hasChip(story, "Crossfeed"));
}

void testMakeSubtleWithBassStillSaysCrossfeed() {
    const int32_t code = quantap_crossfeed_code_make(quantapCrossfeedSubtle, 1);
    const auto story = paint(makeFacts(2, code));
    QUANTAP_NATIVE_EXPECT(hasChip(story, "Crossfeed"));
}

void testOneXShowsCrossfeedWhenEnabled() {
    const auto on = paint(makeFacts(1, quantapCrossfeedWide));
    QUANTAP_NATIVE_EXPECT(hasChip(on, "1×"));
    QUANTAP_NATIVE_EXPECT(hasChip(on, "Crossfeed"));

    const auto off = paint(makeFacts(1, quantapCrossfeedOff));
    QUANTAP_NATIVE_EXPECT(hasChip(off, "1×"));
    QUANTAP_NATIVE_EXPECT(!hasChip(off, "Crossfeed"));
}

void testDisabledDSPOmitsCrossfeedChip() {
    auto facts = makeFacts(4, quantapCrossfeedNatural);
    facts.enabled = 0;
    const auto story = paint(facts);
    QUANTAP_NATIVE_EXPECT(!hasChip(story, "Crossfeed"));
}

void testHoldAndCompareShowCrossfeedWhenOn() {
    auto hold = makeFacts(4, quantapCrossfeedNatural);
    hold.mode = quantapDSPExplainerStoryHold;
    QUANTAP_NATIVE_EXPECT(hasChip(paint(hold), "Crossfeed"));
    hold.crossfeedCode = quantapCrossfeedOff;
    QUANTAP_NATIVE_EXPECT(!hasChip(paint(hold), "Crossfeed"));

    auto compare = makeFacts(4, quantapCrossfeedNatural);
    compare.mode = quantapDSPExplainerStoryCompare;
    QUANTAP_NATIVE_EXPECT(hasChip(paint(compare), "Crossfeed"));
}

void testOffPresetWithBassBitIsInactive() {
    QUANTAP_NATIVE_EXPECT(!hasChip(paint(makeFacts(4, quantapCrossfeedBassCentre)), "Crossfeed"));
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPExplainerStoryPolicyTests) {
    testMakeOffHasNoCrossfeedChip();
    testMakeNaturalShowsCrossfeedAfterPEQPath();
    testMakeSubtleWithBassStillSaysCrossfeed();
    testOneXShowsCrossfeedWhenEnabled();
    testDisabledDSPOmitsCrossfeedChip();
    testHoldAndCompareShowCrossfeedWhenOn();
    testOffPresetWithBassBitIsInactive();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

int32_t scalarRecover(float f) {
    if (std::isnan(f)) return 0;
    const float scaled = f * 8388608.0f;
    if (scaled <= -8388608.0f) return -8388608;
    if (scaled >= 8388607.0f) return 8388607;
    return (int32_t)std::nearbyintf(scaled);
}

void store32(int32_t w, uint8_t* p) {
    const uint32_t u = (uint32_t)w;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

void store24(int32_t w, uint8_t* p) {
    const uint32_t u = (uint32_t)w;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
}

void expectHold(const float* tap, int tapFrames, int multiplier, int bits) {
    const int copies = multiplier > 0 ? multiplier : 1;
    const bool wide = bits >= 32;
    const int bps = wide ? 4 : 3;
    const int outFrames = tapFrames * copies;
    std::vector<uint8_t> want((size_t)outFrames * bps * 2, 0);
    float wantL = 0;
    float wantR = 0;
    uint8_t* p = want.data();
    for (int i = 0; i < tapFrames; ++i) {
        const float left = tap[i * 2];
        const float right = tap[i * 2 + 1];
        const float aL = std::fabs(left);
        const float aR = std::fabs(right);
        wantL = (aL < wantL) ? wantL : aL;
        wantR = (aR < wantR) ? wantR : aR;
        const int32_t latL = scalarRecover(left);
        const int32_t latR = scalarRecover(right);
        for (int k = 0; k < copies; ++k) {
            if (wide) {
                store32((int32_t)((uint32_t)latL << 8), p);
                p += 4;
                store32((int32_t)((uint32_t)latR << 8), p);
                p += 4;
            } else {
                store24(latL, p);
                p += 3;
                store24(latR, p);
                p += 3;
            }
        }
    }
    std::vector<uint8_t> got(want.size() + 8, 0xA5);
    float peakL = -1;
    float peakR = -1;
    quantap_dsp_pack_hold(tap, tapFrames, multiplier, bits, got.data(), &peakL, &peakR);
    QUANTAP_NATIVE_EXPECT(std::memcmp(got.data(), want.data(), want.size()) == 0);
    for (int i = 0; i < 8; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)got[want.size() + (size_t)i], 0xA5);
    if (std::isnan(wantL)) {
        QUANTAP_NATIVE_EXPECT(std::isnan(peakL));
    } else {
        expectBits(peakL, wantL);
    }
    if (std::isnan(wantR)) {
        QUANTAP_NATIVE_EXPECT(std::isnan(peakR));
    } else {
        expectBits(peakR, wantR);
    }
}

void testKnownWords() {
    const float tap[8] = {1.0f, 0.0f, 0.5f, -0.5f, -1.0f, 0.25f, 0.0f, 1.0f};
    uint8_t out[64];
    std::memset(out, 0xA5, sizeof(out));
    float peakL = 0;
    float peakR = 0;
    quantap_dsp_pack_hold(tap, 4, 1, 32, out, &peakL, &peakR);
    const auto* words = reinterpret_cast<const int32_t*>(out);
    QUANTAP_NATIVE_EXPECT_EQ(words[0], (int32_t)0x7FFFFF00);
    QUANTAP_NATIVE_EXPECT_EQ(words[1], 0);
    QUANTAP_NATIVE_EXPECT_EQ(words[2], (int32_t)0x40000000);
    QUANTAP_NATIVE_EXPECT_EQ(words[3], (int32_t)0xC0000000);
    QUANTAP_NATIVE_EXPECT_EQ(words[4], (int32_t)0x80000000);
    expectBits(peakL, 1.0f);
    expectBits(peakR, 1.0f);
}

void testMatrix() {
    float tap[26];
    for (int i = 0; i < 26; ++i) tap[i] = 0.01f * (float)(i - 8);
    tap[0] = std::nanf("");
    tap[3] = 1.0f;
    tap[4] = -1.0f;
    tap[7] = 0.5f;
    const int frames[] = {1, 2, 3, 4, 5, 8};
    const int multipliers[] = {-2, 0, 1, 2, 3, 4, 5, 8};
    const int bits[] = {24, 32};
    for (int n : frames) {
        for (int m : multipliers) {
            for (int b : bits) expectHold(tap, n, m, b);
        }
    }
}

void testTiesClampAndInf() {
    const float tieUp = 2.5f / 8388608.0f;
    const float tieDown = -1.5f / 8388608.0f;
    const float atClamp = 8388607.0f / 8388608.0f;
    const float tap[10] = {tieUp, tieDown, atClamp, -atClamp, INFINITY, -INFINITY, 0.0f, tieUp, -0.5f, 0.25f};
    expectHold(tap, 1, 1, 32);
    expectHold(tap, 4, 1, 32);
    expectHold(tap, 4, 1, 24);
    expectHold(tap, 5, 1, 32);
    expectHold(tap, 4, 6, 24);
    uint8_t out[64];
    std::memset(out, 0xA5, sizeof(out));
    quantap_dsp_pack_hold(tap, 4, 1, 32, out, nullptr, nullptr);
    std::vector<uint8_t> want(32, 0);
    float ignoredL = 0;
    float ignoredR = 0;
    quantap_dsp_pack_hold(tap, 4, 1, 32, want.data(), &ignoredL, &ignoredR);
    QUANTAP_NATIVE_EXPECT(std::memcmp(out, want.data(), 32) == 0);
    for (int i = 32; i < 64; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[i], 0xA5);
}

void testNullAndEmpty() {
    float peakL = 4;
    float peakR = 5;
    quantap_dsp_pack_hold(nullptr, 4, 1, 32, nullptr, &peakL, &peakR);
    expectBits(peakL, 0.0f);
    expectBits(peakR, 0.0f);
    uint8_t out[8] = {9, 9, 9, 9, 9, 9, 9, 9};
    const float tap[2] = {0.25f, -0.25f};
    quantap_dsp_pack_hold(tap, 0, 1, 24, out, &peakL, &peakR);
    QUANTAP_NATIVE_EXPECT_EQ((int)out[0], 9);
    quantap_dsp_pack_hold(nullptr, 2, 1, 24, out, &peakL, &peakR);
    QUANTAP_NATIVE_EXPECT_EQ((int)out[0], 9);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPHoldPackPolicyTests) {
    testKnownWords();
    testTiesClampAndInf();
    testMatrix();
    testNullAndEmpty();
}

} // namespace sub_2

namespace sub_3 {
namespace {

void testParameterSamplePolicyFilterLengthWritesPrefsLate() {
    QuantapDSPParameterSampleWork work = {};
    work.kind = quantapDSPParameterKindFilterLength;
    work.stage.taps = 65536;
    work.live.filterLength = 16384;
    work.live.multiplier = 1;
    work.live.multiplierMode = quantapDSPMultiplierModeAuto;
    work.live.phase = quantapDSPPhaseLinear;
    work.live.convolve = quantapDSPConvolvePolyphase;
    quantap_dsp_parameter_sample_policy_fill(&work);
    QUANTAP_NATIVE_EXPECT_EQ(work.applies, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.changed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.nextTaps, 65536);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsEarly, 0);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsLate, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.publishesDelay, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.syncsAB, 1);
    QUANTAP_NATIVE_EXPECT(work.logLine[0] != '\0');
}

void testParameterPassbandLiveVsPreviewAndSplitNoPublish() {
    QuantapDSPParameterSampleWork work = {};
    work.kind = quantapDSPParameterKindPassband;
    work.stage.hasPassband = 1;
    work.stage.passband = quantapDSPPassbandRelaxed;
    work.live.passband = quantapDSPPassbandBrickWall;
    work.live.phase = quantapDSPPhaseLinear;
    work.live.convolve = quantapDSPConvolvePolyphase;
    work.live.multiplier = 4;
    quantap_dsp_parameter_sample_policy_fill(&work);
    QUANTAP_NATIVE_EXPECT_EQ(work.applies, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.changed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsEarly, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsLate, 0);
    QUANTAP_NATIVE_EXPECT_EQ(work.publishesDelay, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.syncsAB, 1);

    work.isPreview = 1;
    quantap_dsp_parameter_sample_policy_fill(&work);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsEarly, 0);
    QUANTAP_NATIVE_EXPECT_EQ(work.writesPrefsLate, 0);

    QuantapDSPParameterSampleWork split = {};
    split.kind = quantapDSPParameterKindHybridSplit;
    split.stage.hasHybridSplit = 1;
    split.stage.hybridSplit = 1;
    split.live.hybridSplit = 0;
    split.live.phase = quantapDSPPhaseHybridTransient;
    split.live.convolve = quantapDSPConvolveBandwidthMix;
    split.live.multiplier = 4;
    quantap_dsp_parameter_sample_policy_fill(&split);
    QUANTAP_NATIVE_EXPECT_EQ(split.publishesDelay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(split.syncsAB, 1);

    QuantapDSPParameterSampleWork solo = {};
    solo.kind = quantapDSPParameterKindSoloDelta;
    solo.stage.hasSolo = 1;
    solo.stage.solo = 1;
    solo.live.phase = quantapDSPPhaseHybridTransient;
    solo.live.convolve = quantapDSPConvolvePolyphase;
    solo.live.multiplier = 4;
    quantap_dsp_parameter_sample_policy_fill(&solo);
    QUANTAP_NATIVE_EXPECT_EQ(solo.publishesDelay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(solo.syncsAB, 0);
}

void testParameterLogLineNullGuard() {
    quantap_dsp_parameter_sample_policy_fill(nullptr);
    char buf[8] = {};
    QuantapDSPParameterSampleWork work = {};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_log_line(quantapDSPParameterKindPassband, &work, buf, 0), 0);
}

void testParameterSamplePolicySoloGuideEnablingAndOff() {
    QuantapDSPParameterSampleWork work = {};
    work.kind = quantapDSPParameterKindSoloGuide;
    work.stage.hasWantOn = 1;
    work.stage.wantOn = 1;
    work.live.phase = quantapDSPPhaseMinimum;
    work.live.convolve = quantapDSPConvolvePolyphase;
    work.live.solo = 0;
    work.live.multiplier = 1;
    work.live.multiplierMode = quantapDSPMultiplierModeAuto;
    quantap_dsp_parameter_sample_policy_fill(&work);
    QUANTAP_NATIVE_EXPECT_EQ(work.wantOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.phaseChanged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(work.nextPhase, quantapDSPPhaseHybridTransient);
    QUANTAP_NATIVE_EXPECT_EQ(work.nextSolo, 1);

    QuantapDSPParameterSampleWork off = {};
    off.kind = quantapDSPParameterKindSoloGuide;
    off.stage.hasWantOn = 1;
    off.stage.wantOn = 0;
    off.live.phase = quantapDSPPhaseHybridTransient;
    off.live.convolve = quantapDSPConvolveBandwidthMix;
    off.live.solo = 1;
    off.live.multiplier = 4;
    off.live.multiplierMode = quantapDSPMultiplierModeTimes4;
    quantap_dsp_parameter_sample_policy_fill(&off);
    QUANTAP_NATIVE_EXPECT_EQ(off.wantOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(off.phaseChanged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(off.nextPhase, quantapDSPPhaseHybridTransient);
    QUANTAP_NATIVE_EXPECT_EQ(off.nextConvolve, quantapDSPConvolveBandwidthMix);
    QUANTAP_NATIVE_EXPECT_EQ(off.nextSolo, 0);
}

void testParameterCompatibleAppliesMatchesPolicyBridge() {
    const int32_t phase = quantapDSPPhaseLinear;
    const int32_t conv = quantapDSPConvolvePolyphase;
    const int32_t l = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindPassband, phase, conv, l),
        quantap_dsp_passband_applies(phase, conv, l) != 0 ? 1 : 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindAllowImaging, phase, conv, l),
        quantap_dsp_passband_applies(phase, conv, l) != 0 ? 1 : 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindPrototype, phase, conv, l),
        quantap_dsp_prototype_applies(phase, conv, l) != 0 ? 1 : 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindPhaseMath, phase, conv, l),
        quantap_dsp_phase_math_applies(phase, conv, l) != 0 ? 1 : 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindHybridSplit, phase, conv, l),
        quantap_dsp_split_applies(phase, conv, l) != 0 ? 1 : 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_parameter_compatible_applies(quantapDSPParameterKindFilterLength, phase, conv, l), 1);
}

void testUserConfigDecideAllBranches() {
    QuantapDSPUserConfigPlanOut plan = {};
    quantap_dsp_user_config_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.matches, 1);

    QuantapDSPUserConfigSamplePolicyIn in = {};
    in.hasPreset = 1;
    in.sessionOn = 0;
    in.liveMultiplier = 4;
    in.liveParameters.upsampleFilterLengthValue = 16384;
    in.preset.configOn = 1;
    in.preset.mode = 99;
    in.preset.taps = 65536;
    in.preset.phase = quantapDSPPhaseLinear;
    in.preset.passband = quantapDSPPassbandBrickWall;
    in.preset.convolve = quantapDSPConvolvePolyphase;
    in.configName = "Studio";
    quantap_dsp_user_config_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.matches, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.enableChanged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.wantOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rebuilds, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.nextParameters.upsampleMultiplierModeValue, quantapDSPMultiplierModeAuto);
    QUANTAP_NATIVE_EXPECT_EQ(plan.nextParameters.upsampleFilterLengthValue, 65536);
    QUANTAP_NATIVE_EXPECT(plan.logLine[0] != '\0');

    in.sessionOn = 1;
    in.liveParameters.isUpsamplingEnabledFlag = 1;
    quantap_dsp_user_config_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.enableChanged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rebuilds, 1);

    in.liveParameters = plan.nextParameters;
    quantap_dsp_user_config_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.matches, 1);
}

void testMultiplierModeDecideAllBranches() {
    quantap_dsp_multiplier_mode_decide(nullptr, nullptr);
    QuantapDSPMultiplierModePlanOut plan = {};
    quantap_dsp_multiplier_mode_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);

    QuantapDSPMultiplierModeSamplePolicyIn in = {};
    in.requestedMode = 99;
    in.currentMode = 0;
    quantap_dsp_multiplier_mode_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clamped, 0);

    in.requestedMode = 4;
    in.currentMode = 0;
    in.isPreview = 0;
    quantap_dsp_multiplier_mode_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clamped, 4);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 1);

    in.requestedMode = 1;
    in.currentMode = 0;
    in.isPreview = 0;
    quantap_dsp_multiplier_mode_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clamped, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 1);

    in.requestedMode = 8;
    in.isPreview = 1;
    quantap_dsp_multiplier_mode_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clamped, 8);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPParameterSessionPolicyTests) {
    testParameterCompatibleAppliesMatchesPolicyBridge();
    testParameterSamplePolicyFilterLengthWritesPrefsLate();
    testParameterPassbandLiveVsPreviewAndSplitNoPublish();
    testParameterSamplePolicySoloGuideEnablingAndOff();
    testParameterLogLineNullGuard();
    testUserConfigDecideAllBranches();
    testMultiplierModeDecideAllBranches();
}

} // namespace sub_3
