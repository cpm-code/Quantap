#include "DSPBlock.h"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "DSPToneCurveBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

extern "C" void quantap_dsp_tone_graphic_fft_set_test_serial(int on);
extern "C" int quantap_dsp_tone_graphic_fft_worker_live_for_test(void);

namespace sub_DSPToneCrossfadePolicyTests {
namespace {

void testCrossfadeDurationsAndFrames() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_seconds(), 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_history_seconds(), 0.25);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_ab_seconds(), 0.02);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_min_history_frames(), 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_frames(kPCMRate44100), 2205);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_frames(96000.0), 4800);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_frames(1.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_frames(-5.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_history_frames(kPCMRate44100), 11025);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_history_frames(kPCMRate192000), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_history_frames(8000.0), 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_ab_frames(kPCMRate44100), 882);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_ab_frames(1.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_crossfade_ab_frames(NAN), 1);
}

void testCrossfadeRaisedCosineWeight() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(0.0), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(1.0), 1.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(0.5), 0.5);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(-1.0), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(2.0), 1.0);
    const double ts[] = {0.0, 0.25, 0.5, 0.75, 1.0};
    for (double t : ts) {
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_tone_crossfade_weight(t) + quantap_tone_crossfade_weight(1.0 - t), 1.0);
    }
    QUANTAP_NATIVE_EXPECT(quantap_tone_crossfade_weight(0.001) / 0.001 < 0.01);
    QUANTAP_NATIVE_EXPECT((1.0 - quantap_tone_crossfade_weight(0.999)) / 0.001 < 0.01);
}

void testMixABSteadyAndRamp() {
    constexpr int n = 4;
    std::vector<double> wetL(n, 100.0);
    std::vector<double> wetR(n, 100.0);
    const std::vector<double> dry(n, 0.0);
    const double kept = quantap_dsp_mix_ab(
        wetL.data(), wetR.data(), dry.data(), dry.data(), 0, 0.3, 1.0, 4);
    QUANTAP_NATIVE_EXPECT_EQ(kept, 0.3);
    QUANTAP_NATIVE_EXPECT_EQ(wetL[0], 100.0);
    QUANTAP_NATIVE_EXPECT_EQ(wetL[3], 100.0);

    const double rest = quantap_dsp_mix_ab(
        wetL.data(), wetR.data(), dry.data(), dry.data(), n, 1.0, 1.0, 4);
    QUANTAP_NATIVE_EXPECT_EQ(rest, 1.0);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(wetL[i], 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(wetR[i], 0.0);
    }

    wetL.assign(n, 100.0);
    wetR.assign(n, 100.0);
    const std::vector<double> dry2 = {10.0, 20.0, 30.0, 40.0};
    const double mid = quantap_dsp_mix_ab(
        wetL.data(), wetR.data(), dry2.data(), dry2.data(), 1, 0.5, 1.0, 4);
    const double w = quantap_tone_crossfade_weight(0.75);
    QUANTAP_NATIVE_EXPECT_EQ(mid, 0.75);
    QUANTAP_NATIVE_EXPECT_EQ(wetL[0], quantap::native_test::unfusedLerp(100.0, dry2[0], w));
}

void testToneEQRTGroupDelayDuringCrossfade() {
    constexpr double kRate = 48'000.0;
    constexpr int kBlock = 512;
    QuantapToneEQ* eq = quantap_tone_eq_create(kRate, 1);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    QuantapDSPBlock* block = quantap_dsp_block_create(
        kBlock, 1, kRate, 24, 0, -1.0, 0, nullptr, nullptr, nullptr, nullptr, eq, nullptr);
    QUANTAP_NATIVE_EXPECT(block != nullptr);

    std::vector<double> ir(129, 0.0);
    ir[64] = 1.0;
    QuantapToneBlob graphic{};
    graphic.bypass = 0;
    graphic.trimGain = 1.0;
    graphic.nTaps = static_cast<int>(ir.size());
    graphic.ir = ir.data();
    graphic.kind = "graphic";
    quantap_tone_eq_load(eq, &graphic);

    std::vector<int32_t> words(static_cast<size_t>(kBlock) * 2, 0x01000000);
    std::vector<uint8_t> packed(static_cast<size_t>(kBlock) * 2 * 4, 0);
    quantap_dsp_block_process_words(block, words.data(), packed.data(), nullptr, 0, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(toneEQCurrentGroupDelayRT(eq), 64);
    QUANTAP_NATIVE_EXPECT_EQ(block->toneABDelayFrames, 64);

    // Queue pending bypass/PEQ stage (0 delay): control postedGroupDelay drops immediately,
    // but RT dry delay must stay at 64 while the 50 ms (2400-frame) crossfade is in progress.
    QuantapToneBlob peq{};
    peq.bypass = 1;
    peq.trimGain = 1.0;
    peq.kind = "bypass";
    quantap_tone_eq_set_pending(eq, &peq);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_eq_group_delay_tap_frames(eq), 0);
    QUANTAP_NATIVE_EXPECT_EQ(toneEQCurrentGroupDelayRT(eq), 64);

    quantap_dsp_block_process_words(block, words.data(), packed.data(), nullptr, 0, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(block->toneABDelayFrames, 64);
    QUANTAP_NATIVE_EXPECT_EQ(toneEQCurrentGroupDelayRT(eq), 64);

    for (int i = 0; i < 8; ++i) {
        quantap_dsp_block_process_words(block, words.data(), packed.data(), nullptr, 0, nullptr, nullptr, nullptr);
    }
    QUANTAP_NATIVE_EXPECT_EQ(toneEQCurrentGroupDelayRT(eq), 0);
    QUANTAP_NATIVE_EXPECT_EQ(block->toneABDelayFrames, 0);

    quantap_dsp_block_destroy(block);
    quantap_tone_eq_destroy(eq);
}

} // namespace

int runDSPToneCrossfadePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testCrossfadeDurationsAndFrames();
    testCrossfadeRaisedCosineWeight();
    testMixABSteadyAndRamp();
    testToneEQRTGroupDelayDuringCrossfade();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DSPToneCrossfadePolicyTests
