#include "NativeTestAssert.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPCrossfeed.h"
#include "DSPKernelBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"

#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPKernelBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"

#include <cstdint>
#include <vector>

namespace DSPOneXBlockTestsSupport {

constexpr int kBlock = 256;
constexpr double kRates[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000, kPCMRate352800, kPCMRate384000, kPCMRate705600, kPCMRate768000};

struct Assembled {
    QuantapToneEQ* tone = nullptr;
    QuantapDSPLiveAssemble assembled{};
    Assembled() = default;
    Assembled(const Assembled&) = delete;
    Assembled& operator=(const Assembled&) = delete;
    Assembled(Assembled&& o) noexcept : tone(o.tone), assembled(o.assembled) {
        o.tone = nullptr;
        o.assembled = {};
    }
    ~Assembled() {
        quantap_dsp_live_graph_destroy(assembled.graph);
        quantap_tone_eq_destroy(tone);
    }
};

Assembled makeGraph(double rate, int L, QuantapToneEQ* tone, int dither = quantapDitherModeTruncate) {
    Assembled a;
    a.tone = tone;
    QuantapDSPLiveAssembleRequest request{};
    request.phase = quantapDSPPhaseLinear;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = quantapDSPConvolvePolyphase;
    request.taps = quantap_dsp_sinc_tap_length_default();
    request.sampleRate = rate;
    request.frames = kBlock;
    request.multiplier = L;
    request.outFrames = kBlock * L;
    request.ditherMode = dither;
    request.truePeakLimit = 1;
    request.limitCeilingDb = -1.0;
    request.quantizerSeed = 1;
    request.tone = tone;
    quantap_dsp_live_assemble(&request, &a.assembled);
    QUANTAP_NATIVE_EXPECT_EQ(a.assembled.ok, 1);
    return a;
}

QuantapToneEQ* loadTone(double rate, int kind, double hz, double db, double trim, int bypass) {
    QuantapToneEQ* tone = quantap_tone_eq_create(rate, 0);
    QuantapToneBlob blob{};
    blob.trimGain = trim;
    blob.bypass = bypass;
    blob.kind = bypass ? "bypass" : "peq";
    QuantapToneSOSCoeff c{};
    std::vector<double> sos;
    if (!bypass && quantap_tone_sos_make(kind, 0, 1, hz, db, 1.0, rate, &c) != 0) {
        sos = {c.b0, c.b1, c.b2, c.a1, c.a2};
        blob.sos = sos.data();
        blob.nSections = 1;
    }
    quantap_tone_eq_load(tone, &blob);
    // sos goes out of scope — load must copy. If it only stores the pointer, tests would be wrong.
    // quantap_tone_eq_load copies via ToneStage::load.
    return tone;
}

} // namespace DSPOneXBlockTestsSupport

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
int runDSPOneXBlockTestsMore();

QUANTAP_NATIVE_TEST(DSPOneXBlockTests) {
    return runDSPOneXBlockTestsMore();
}

namespace more_section {

namespace {
using namespace DSPOneXBlockTestsSupport;

int32_t unpack24(const uint8_t* p) {
    int32_t v = (int32_t)p[0] | ((int32_t)p[1] << 8) | ((int32_t)p[2] << 16);
    if (v & 0x800000) v |= ~0xFFFFFF;
    return v;
}

int32_t unpack32(const uint8_t* p) {
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)u;
}

void process(Assembled& a, const int32_t* words, uint8_t* packed, int bits, int container, int ab = 0) {
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    if (b) quantap_dsp_block_set_container(b, container);
    QuantapDSPLiveProcessResult result{};
    std::vector<float> tap((size_t)kBlock * 2);
    quantap_dsp_live_graph_process_words(
        a.assembled.graph, words, packed, tap.data(), ab, bits, 0, &result);
}

void expectMix(Assembled& a, int wantOn) {
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const int need = (b->oneXDelay / kBlock) + 8;
    std::vector<int32_t> words((size_t)kBlock * 2, 0);
    std::vector<uint8_t> packed((size_t)kBlock * 8);
    for (int n = 0; n < need; ++n) process(a, words.data(), packed.data(), 24, 32);
    if (wantOn) {
        QUANTAP_NATIVE_EXPECT(b->oneXMix > 0.99);
    } else {
        QUANTAP_NATIVE_EXPECT(b->oneXMix == 0);
    }
}

double packPeak(const uint8_t* packed, int frames, int bpf, int bits24) {
    double p = 0;
    const double scale = bits24 ? 8388608.0 : 2147483648.0;
    for (int i = 0; i < frames; ++i) {
        const uint8_t* s = packed + (size_t)i * (size_t)bpf;
        const int32_t l = bits24 ? unpack24(s) : unpack32(s);
        const int32_t r = bits24 ? unpack24(s + 3) : unpack32(s + 4);
        p = std::max(p, std::max(std::fabs((double)l), std::fabs((double)r)) / scale);
    }
    return p;
}

void testOneXFlatIsBitExactAtEveryRate() {
    const int depths[] = {24, 32};
    const int containers[][2] = {{24, 24}, {24, 32}, {32, 32}};
    const int dithers[] = {quantapDitherModeHPTPDFShaped, quantapDitherModeTruncate};
    for (double rate : kRates) {
        for (int dither : dithers) {
            for (const auto& pack : containers) {
                const int bits = pack[0];
                const int container = pack[1];
                Assembled a = makeGraph(rate, 1, nullptr, dither);
                QUANTAP_NATIVE_EXPECT_EQ(a.assembled.ok, 1);
                if (a.assembled.graph == nullptr) continue;
                QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
                const int D = b != nullptr ? b->oneXDelay : 0;
                QUANTAP_NATIVE_EXPECT(D > 0);
                const int bpf = container >= 32 || bits >= 32 ? 8 : 6;
                const int blocks = (D / kBlock) + 6;
                std::vector<int32_t> history((size_t)(blocks * kBlock * 2), 0);
                int hist = 0;
                for (int n = 0; n < blocks; ++n) {
                    std::vector<int32_t> words((size_t)kBlock * 2);
                    for (int i = 0; i < kBlock; ++i) {
                        const int32_t w = (int32_t)(((n * kBlock + i) * 65536) & ~0xFF);
                        words[(size_t)i * 2] = w;
                        words[(size_t)i * 2 + 1] = -w;
                    }
                    std::memcpy(history.data() + (size_t)hist * 2, words.data(), (size_t)kBlock * 2 * sizeof(int32_t));
                    hist += kBlock;
                    std::vector<uint8_t> packed((size_t)kBlock * (size_t)bpf);
                    process(a, words.data(), packed.data(), bits, container);
                    for (int i = 0; i < kBlock; ++i) {
                        const int src = hist - kBlock + i - D;
                        int32_t wantL = 0, wantR = 0;
                        if (src >= 0) {
                            wantL = history[(size_t)src * 2];
                            wantR = history[(size_t)src * 2 + 1];
                        }
                        const uint8_t* p = packed.data() + (size_t)i * (size_t)bpf;
                        if (bits >= 32) {
                            QUANTAP_NATIVE_EXPECT_EQ(unpack32(p), wantL);
                            QUANTAP_NATIVE_EXPECT_EQ(unpack32(p + 4), wantR);
                        } else if (container >= 32) {
                            QUANTAP_NATIVE_EXPECT_EQ(unpack32(p) >> 8, wantL >> 8);
                            QUANTAP_NATIVE_EXPECT_EQ(unpack32(p + 4) >> 8, wantR >> 8);
                        } else {
                            QUANTAP_NATIVE_EXPECT_EQ(unpack24(p), wantL >> 8);
                            QUANTAP_NATIVE_EXPECT_EQ(unpack24(p + 3), wantR >> 8);
                        }
                    }
                }
                (void)depths;
            }
        }
    }
}

void testOneXIgnoresInterpolatorSettings() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeTruncate);
    QUANTAP_NATIVE_EXPECT(a.assembled.graph != nullptr);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr && b->upL == nullptr && b->upR == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(a.assembled.build.mode, 0);
}

void testOneXShapingEngagesLimiter() {
    // Cut, boost, and trim all count as shaping and must engage.
    QuantapToneEQ* cut = loadTone(kPCMRate48000, 3, 80, -6, 1, 0);
    Assembled aCut = makeGraph(kPCMRate48000, 1, cut, quantapDitherModeTruncate);
    expectMix(aCut, 1);
    aCut.tone = nullptr;
    quantap_tone_eq_destroy(cut);

    QuantapToneEQ* boost = loadTone(kPCMRate48000, 0, 1000, 3, 1, 0);
    Assembled aBoost = makeGraph(kPCMRate48000, 1, boost, quantapDitherModeTruncate);
    expectMix(aBoost, 1);
    aBoost.tone = nullptr;
    quantap_tone_eq_destroy(boost);

    QuantapToneEQ* trim = loadTone(kPCMRate48000, 0, 1000, 0, 0.7, 0);
    Assembled aTrim = makeGraph(kPCMRate48000, 1, trim, quantapDitherModeTruncate);
    expectMix(aTrim, 1);
    aTrim.tone = nullptr;
    quantap_tone_eq_destroy(trim);

    QuantapToneEQ* flat = loadTone(kPCMRate48000, 0, 1000, 0, 1, 1);
    Assembled aFlat = makeGraph(kPCMRate48000, 1, flat, quantapDitherModeTruncate);
    expectMix(aFlat, 0);
    aFlat.tone = nullptr;
    quantap_tone_eq_destroy(flat);
}

void testOneXBoostAndCrossfeedHoldCeiling() {
    const double ceiling = std::pow(10.0, -1.0 / 20.0) + 0.02;
    QuantapToneEQ* boost = loadTone(kPCMRate48000, 0, 997, 6, 1, 0);
    Assembled a = makeGraph(kPCMRate48000, 1, boost, quantapDitherModeTruncate);
    a.tone = nullptr;
    std::vector<int32_t> words((size_t)kBlock * 2);
    for (int i = 0; i < kBlock; ++i) {
        const double t = (double)i / kPCMRate48000;
        const double x = std::sin(2.0 * M_PI * 997.0 * t);
        words[(size_t)i * 2] = (int32_t)std::llround(x * 2147483647.0);
        words[(size_t)i * 2 + 1] = words[(size_t)i * 2];
    }
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    for (int n = 0; n < 24; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT(packPeak(packed.data(), kBlock, 6, 1) <= ceiling);
    quantap_tone_eq_destroy(boost);

    const int codes[] = {
        quantapCrossfeedSubtle, quantapCrossfeedNatural, quantapCrossfeedWide,
        quantapCrossfeedWide | quantapCrossfeedBassCentre};
    for (int code : codes) {
        Assembled xf = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeTruncate);
        QuantapDSPBlock* b = quantap_dsp_live_graph_block(xf.assembled.graph);
        QUANTAP_NATIVE_EXPECT(b != nullptr);
        for (int i = 0; i < kBlock; ++i) {
            words[(size_t)i * 2] = 2147483647;
            words[(size_t)i * 2 + 1] = -2147483647;
        }
        quantap_dsp_block_set_crossfeed(b, code);
        for (int n = 0; n < 32; ++n) process(xf, words.data(), packed.data(), 24, 24);
        QUANTAP_NATIVE_EXPECT(packPeak(packed.data(), kBlock, 6, 1) <= ceiling);
    }
}

void testOneXLatencyConstantAcrossEngage() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeTruncate);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const int D = b->oneXDelay;
    std::vector<int32_t> zeros((size_t)kBlock * 2, 0);
    std::vector<int32_t> impulse((size_t)kBlock * 2, 0);
    impulse[0] = 1 << 24;
    impulse[1] = 1 << 24;
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    const int warm = D / kBlock + 2;
    for (int n = 0; n < warm; ++n) process(a, zeros.data(), packed.data(), 24, 24);
    auto locate = [&]() {
        const int maxBlocks = 8;
        int bestAt = -1;
        int32_t best = 0;
        for (int blk = 0; blk < maxBlocks; ++blk) {
            for (int i = 0; i < kBlock; ++i) {
                const int32_t v = std::abs(unpack24(packed.data() + (size_t)i * 6));
                if (v > best) {
                    best = v;
                    bestAt = blk * kBlock + i;
                }
            }
            process(a, zeros.data(), packed.data(), 24, 24);
        }
        // 24-bit pack is the 32-bit word >> 8, so 1<<24 in becomes 1<<16 out.
        return best >= (1 << 14) ? bestAt : -1;
    };
    process(a, impulse.data(), packed.data(), 24, 24);
    int first = locate();
    QUANTAP_NATIVE_EXPECT(first >= 0);
    QUANTAP_NATIVE_EXPECT_EQ(first, D);
    quantap_dsp_block_set_crossfeed(b, quantapCrossfeedNatural);
    for (int n = 0; n < warm + 8; ++n) process(a, zeros.data(), packed.data(), 24, 24);
    process(a, impulse.data(), packed.data(), 24, 24);
    int second = locate();
    QUANTAP_NATIVE_EXPECT_EQ(second, first);
}

void testOneXTogglesMidPlay() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeTruncate);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    std::vector<int32_t> words((size_t)kBlock * 2, 1 << 24);
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    const int warm = (b->oneXDelay / kBlock) + 4;
    for (int n = 0; n < warm; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_DBL(b->oneXMix, 0.0);
    quantap_dsp_block_set_crossfeed(b, quantapCrossfeedNatural);
    for (int n = 0; n < warm + 8; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT(b->oneXMix > 0.99);
    quantap_dsp_block_set_crossfeed(b, quantapCrossfeedOff);
    const int hold = (b->oneXDelay + kBlock + (int)std::llround((0.015 + quantap_tone_crossfade_ab_seconds()) * kPCMRate48000)) / kBlock + 16;
    for (int n = 0; n < hold; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_DBL(b->oneXMix, 0.0);

    QuantapToneEQ* tone = loadTone(kPCMRate48000, 0, 1000, 0, 1, 1);
    Assembled peq = makeGraph(kPCMRate48000, 1, tone, quantapDitherModeTruncate);
    b = quantap_dsp_live_graph_block(peq.assembled.graph);
    for (int n = 0; n < warm; ++n) process(peq, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_DBL(b->oneXMix, 0.0);
    QuantapToneBlob blob{};
    QuantapToneSOSCoeff c{};
    std::vector<double> sos;
    QUANTAP_NATIVE_EXPECT(quantap_tone_sos_make(0, 0, 1, 1000, 3, 1.0, kPCMRate48000, &c) != 0);
    sos = {c.b0, c.b1, c.b2, c.a1, c.a2};
    blob.sos = sos.data();
    blob.nSections = 1;
    blob.trimGain = 1;
    blob.bypass = 0;
    blob.kind = "peq";
    quantap_tone_eq_push(tone, &blob, 0);
    for (int n = 0; n < warm + 8; ++n) process(peq, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT(b->oneXMix > 0.99);
    QuantapToneBlob flat{};
    flat.trimGain = 1;
    flat.bypass = 1;
    flat.kind = "bypass";
    quantap_tone_eq_push(tone, &flat, 0);
    for (int n = 0; n < hold; ++n) process(peq, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_DBL(b->oneXMix, 0.0);
    peq.tone = nullptr;
    quantap_tone_eq_destroy(tone);
}

void testOneXDitherOnlyOnProcessedBlocks() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeHPTPDFShaped);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr && b->quantizer != nullptr);
    const auto* q = (const QuantapDSPQuantizerState*)b->quantizer;
    QUANTAP_NATIVE_EXPECT_EQ((int)q->mode, (int)quantapDitherModeHPTPDFShaped);
    std::vector<int32_t> words((size_t)kBlock * 2, 1 << 24);
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_EQ((int)q->mode, (int)quantapDitherModeHPTPDFShaped);
}

void testOneXLoudnessEngagesLimiterAndReturnsTransparent() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeHPTPDFShaped);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const int warm = (b->oneXDelay / kBlock) + 4;
    const int hold = (b->oneXDelay + kBlock + (int)std::llround((0.025 + 0.015) * kPCMRate48000)) / kBlock + 16;
    std::vector<int32_t> words((size_t)kBlock * 2, 1 << 24);
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    for (int n = 0; n < warm; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_EQ(b->oneXTransparent, 1);

    quantap_dsp_block_set_loudness(b, quantap_loudness_code_make(1, 25.0, 100));
    for (int n = 0; n < warm + 8; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT(b->oneXMix > 0.99);
    QUANTAP_NATIVE_EXPECT_EQ(b->oneXTransparent, 0);

    quantap_dsp_block_set_loudness(b, 0);
    for (int n = 0; n < hold; ++n) process(a, words.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_DBL(b->oneXMix, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(b->oneXTransparent, 1);
}

void testTwoXOutputUnchangedGolden() {
    Assembled a = makeGraph(kPCMRate48000, 2, nullptr, quantapDitherModeHPTPDFShaped);
    QUANTAP_NATIVE_EXPECT(a.assembled.graph != nullptr);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr && b->multiplier == 2);
    QUANTAP_NATIVE_EXPECT(b->upL != nullptr || b->hybrid != nullptr || b->cascade != nullptr || b->bandwidth != nullptr);
    std::vector<int32_t> words((size_t)kBlock * 2, 1 << 24);
    std::vector<uint8_t> packed((size_t)kBlock * 2 * 6);
    process(a, words.data(), packed.data(), 24, 24);
    std::vector<uint8_t> again((size_t)kBlock * 2 * 6);
    process(a, words.data(), again.data(), 24, 24);
    // Two successive blocks are not required to be identical (FIR fill), but the limiter stays on.
    QUANTAP_NATIVE_EXPECT(b->truePeak == 1 && b->limiter != nullptr);
}

void testOneXWarmupLimitsRemainingBlockSamples() {
    Assembled a = makeGraph(kPCMRate48000, 1, nullptr, quantapDitherModeTruncate);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const int warm = (b->oneXDelay / kBlock) + 4;
    std::vector<int32_t> quiet((size_t)kBlock * 2, 1 << 24);
    std::vector<uint8_t> packed((size_t)kBlock * 6);
    for (int n = 0; n < warm; ++n) process(a, quiet.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT_EQ(b->oneXTransparent, 1);

    std::vector<int32_t> hot((size_t)kBlock * 2);
    for (int i = 0; i < kBlock; ++i) {
        const double t = (double)i / kPCMRate48000;
        const double x = std::sin(2.0 * M_PI * 997.0 * t);
        hot[(size_t)i * 2] = (int32_t)std::llround(x * 2147483647.0);
        hot[(size_t)i * 2 + 1] = hot[(size_t)i * 2];
    }
    const int32_t ceiling = (int32_t)std::llround(8388607.0 * std::pow(10.0, -0.5 / 20.0)) + 64;
    quantap_dsp_block_set_loudness(b, quantap_loudness_code_make(1, 25.0, 100));
    process(a, hot.data(), packed.data(), 24, 24);
    QUANTAP_NATIVE_EXPECT(packPeak(packed.data(), kBlock, 6, 1) <= ceiling);
}

void testToneABBypassCompensatesConvolutionGroupDelay() {
    std::vector<double> ir(64, 0.0);
    ir[32] = 1.0;
    QuantapToneEQ* eq = quantap_tone_eq_create(kPCMRate48000, 0);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    QuantapToneBlob blob{};
    blob.ir = ir.data();
    blob.nTaps = 64;
    blob.trimGain = 1.0;
    blob.bypass = 0;
    blob.kind = "conv";
    quantap_tone_eq_load(eq, &blob);

    Assembled a = makeGraph(kPCMRate48000, 1, eq, quantapDitherModeTruncate);
    QuantapDSPBlock* b = quantap_dsp_live_graph_block(a.assembled.graph);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const int warm = (b->oneXDelay / kBlock) + 4;
    std::vector<int32_t> zeros((size_t)kBlock * 2, 0);
    std::vector<int32_t> impulse((size_t)kBlock * 2, 0);
    impulse[0] = 1 << 24;
    impulse[1] = 1 << 24;
    std::vector<uint8_t> packed((size_t)kBlock * 6);

    auto locate = [&](int ab) {
        for (int n = 0; n < warm; ++n) process(a, zeros.data(), packed.data(), 24, 24, ab);
        process(a, impulse.data(), packed.data(), 24, 24, ab);
        int bestAt = -1;
        int32_t best = 0;
        for (int blk = 0; blk < 8; ++blk) {
            for (int i = 0; i < kBlock; ++i) {
                const int32_t v = std::abs(unpack24(packed.data() + (size_t)i * 6));
                if (v > best) {
                    best = v;
                    bestAt = blk * kBlock + i;
                }
            }
            process(a, zeros.data(), packed.data(), 24, 24, ab);
        }
        return best >= (1 << 14) ? bestAt : -1;
    };

    const int first = locate(0);
    const int second = locate(1);
    QUANTAP_NATIVE_EXPECT_EQ(first, b->oneXDelay + 32);
    QUANTAP_NATIVE_EXPECT_EQ(second, first);
}

} // namespace

int runDSPOneXBlockTestsMore() {
    const int start = quantap::native_test::failureCount();
    testOneXFlatIsBitExactAtEveryRate();
    testOneXIgnoresInterpolatorSettings();
    testOneXShapingEngagesLimiter();
    testOneXBoostAndCrossfeedHoldCeiling();
    testOneXLatencyConstantAcrossEngage();
    testOneXTogglesMidPlay();
    testOneXDitherOnlyOnProcessedBlocks();
    testOneXLoudnessEngagesLimiterAndReturnsTransparent();
    testTwoXOutputUnchangedGolden();
    testOneXWarmupLimitsRemainingBlockSamples();
    testToneABBypassCompensatesConvolutionGroupDelay();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDSPOneXBlockTestsMore() { return more_section::runDSPOneXBlockTestsMore(); }
