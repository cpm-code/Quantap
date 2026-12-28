#include "LivePipelineBridge.h"
#include "SpectrumFFTInternal.h"
#include "AudioDeadlinePolicy.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPKernelBridge.h"
#include "DSPPolicyBridge.h"
#include "HPSSDSP.h"
#include "InterpolatorDSP.h"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"
#include "SpectrumFFT.h"

#include <cmath>
#include <limits>
#include <vector>

namespace {

QuantapLivePipelineKernelSnap baseSnap() {
    QuantapLivePipelineKernelSnap s{};
    s.phase = quantapDSPPhaseMinimum;
    s.filterLength = quantap_dsp_sinc_tap_length_default();
    s.multiplier = 4;
    s.passband = 0; // brick-wall
    s.allowImaging = 0;
    s.prototype = 0; // hann
    s.phaseMath = quantapDSPPhaseMathSoxLerp;
    s.hybridSplit = quantapDSPHybridSplitComplementary;
    s.convolve = quantapDSPConvolvePolyphase;
    s.blockFrames = 512;
    return s;
}

void testMatchesKernelsEqualityAndClamps() {
    const QuantapLivePipelineKernelSnap self = baseSnap();
    QuantapLivePipelineKernelSnap proposed = self;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 1);

    proposed.phase = quantapDSPPhaseLinear;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed = self;

    proposed.filterLength = 16384;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed.filterLength = 999;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed.filterLength = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 1);
    proposed = self;

    proposed.multiplier = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed.multiplier = 4;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 1);

    proposed.blockFrames = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed = self;
    proposed.allowImaging = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed = self;
    proposed.convolve = quantapDSPConvolveHalfband;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed = self;
    proposed.phaseMath = quantapDSPPhaseMathCepstral;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);
    proposed = self;
    proposed.hybridSplit = quantapDSPHybridSplitHPSS;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, &proposed), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(nullptr, &proposed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_matches_kernels(&self, nullptr), 0);
}

void testAdoptTapRateSkip() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(kPCMRate44100, 44100.5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(kPCMRate44100, 44099.1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(kPCMRate44100, 44101.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(kPCMRate44100, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(1.0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_live_pipeline_adopt_tap_rate_skip(2.0, 0.5), 0);
}

void testPackHoldBits() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_pack_hold_bits(24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_pack_hold_bits(16), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_pack_hold_bits(31), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_pack_hold_bits(32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_pack_hold_bits(64), 32);
}

void testBudgetTapRate() {
    const double floorHz = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(floorHz), floorHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(7999.0), floorHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(0.0), floorHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(-1.0), floorHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(-std::numeric_limits<double>::infinity()), floorHz);
    QUANTAP_NATIVE_EXPECT(std::isinf(
        quantap_live_pipeline_budget_tap_rate(std::numeric_limits<double>::infinity())));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(std::numeric_limits<double>::quiet_NaN()), floorHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_live_pipeline_budget_tap_rate(176400.0), 176400.0);
}

void testBlockBudgetNs() {
    const double floorHz = quantap_pcm_min_rate();
    const double want441 =
        4096.0 / floorHz * 1'000'000'000.0;
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_live_pipeline_block_budget_ns(44100.0, 4096) - want441) < 1.0);
    const double want176 = 4096.0 / 176400.0 * 1'000'000'000.0;
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_live_pipeline_block_budget_ns(176400.0, 4096) - want176) < 1.0);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(
            quantap_live_pipeline_block_budget_ns(kPCMRate44100, 0) - (1.0 / floorHz * 1'000'000'000.0)) < 1.0);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_live_pipeline_block_budget_ns(1.0, 4096) - want441) < 1.0);
}

QuantapDSPLiveAssembleRequest assembleRequest(
    int phase,
    int convolve,
    int dither,
    int truePeak,
    double ceiling,
    QuantapToneEQ* tone) {
    QuantapDSPLiveAssembleRequest request{};
    request.phase = phase;
    request.passband = 0;
    request.allowImaging = 0;
    request.prototype = 0;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = convolve;
    request.hpssSplit = 0;
    request.taps = 32;
    request.sampleRate = 44100.0;
    request.frames = 32;
    request.multiplier = 2;
    request.outFrames = 64;
    request.ditherMode = dither;
    request.truePeakLimit = truePeak;
    request.limitCeilingDb = ceiling;
    request.quantizerSeed = 1;
    request.tone = tone;
    return request;
}

void testLiveAssembleResetDestroy() {
    quantap_dsp_live_assemble(nullptr, nullptr);
    quantap_dsp_live_graph_destroy(nullptr);
    quantap_dsp_live_graph_reset(nullptr);
    QuantapToneEQ* tone = quantap_tone_eq_create(44100.0, 0);
    QuantapDSPLiveAssembleRequest linearReq = assembleRequest(
        quantapDSPPhaseLinear, quantapDSPConvolvePolyphase, quantapDitherModeHPTPDFShaped, 0, -1.0, tone);
    QuantapDSPLiveAssemble linear{};
    quantap_dsp_live_assemble(&linearReq, &linear);
    QUANTAP_NATIVE_EXPECT_EQ(linear.ok, 1);
    QUANTAP_NATIVE_EXPECT_EQ(linear.build.mode, 0);
    QUANTAP_NATIVE_EXPECT(linear.graph != nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_live_graph_block(linear.graph) != nullptr);
    quantap_dsp_live_graph_reset(linear.graph);
    quantap_dsp_live_graph_destroy(linear.graph);
    quantap_tone_eq_destroy(tone);

    tone = quantap_tone_eq_create(44100.0, 0);
    QuantapDSPLiveAssembleRequest cascadeReq = assembleRequest(
        quantapDSPPhaseLinear, quantapDSPConvolveHalfband, quantapDitherModeTruncate, 1, -2.0, tone);
    QuantapDSPLiveAssemble cascade{};
    quantap_dsp_live_assemble(&cascadeReq, &cascade);
    QUANTAP_NATIVE_EXPECT_EQ(cascade.ok, 1);
    QUANTAP_NATIVE_EXPECT_EQ(cascade.build.mode, 3);
    QuantapDSPLiveGraphInfo info{};
    quantap_dsp_live_graph_read(cascade.graph, &info);
    QUANTAP_NATIVE_EXPECT_EQ(info.outputBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(info.solo, 0);
    QUANTAP_NATIVE_EXPECT_EQ(info.ditherMode, quantapDitherModeTruncate);
    quantap_dsp_live_graph_set_bits(cascade.graph, 32);
    quantap_dsp_live_graph_set_solo(cascade.graph, 1);
    quantap_dsp_live_graph_set_dither(cascade.graph, quantapDitherModeHPTPDFShaped);
    quantap_dsp_live_graph_read(cascade.graph, &info);
    QUANTAP_NATIVE_EXPECT_EQ(info.outputBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(info.solo, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.ditherMode, quantapDitherModeHPTPDFShaped);
    quantap_dsp_live_graph_set_bits(nullptr, 24);
    quantap_dsp_live_graph_set_solo(nullptr, 0);
    quantap_dsp_live_graph_destroy(cascade.graph);
    quantap_tone_eq_destroy(tone);
}

void testHPSSCrossoverAndSpectrumOpen() {
    QuantapHPSSOpen hpss{};
    quantap_hpss_open(0, nullptr);
    quantap_hpss_open(1024, &hpss);
    QUANTAP_NATIVE_EXPECT(hpss.hpss != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(hpss.fftN, quantap_hpss_fft_n(hpss.hpss));
    QUANTAP_NATIVE_EXPECT_EQ(hpss.hop, quantap_hpss_hop(hpss.hpss));
    QUANTAP_NATIVE_EXPECT_EQ(hpss.bins, quantap_hpss_bins(hpss.hpss));
    quantap_hpss_destroy(hpss.hpss);

    double taps[255];
    QuantapCrossoverOpen xo{};
    quantap_crossover_open(nullptr, 255, 48000.0, 5000.0, 64, &xo);
    QUANTAP_NATIVE_EXPECT(xo.crossover == nullptr);
    quantap_crossover_open(taps, 255, 48000.0, 5000.0, 64, &xo);
    QUANTAP_NATIVE_EXPECT(xo.crossover != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(xo.tapCount, 255);
    QUANTAP_NATIVE_EXPECT_EQ(xo.delay, 127);
    QUANTAP_NATIVE_EXPECT(taps[127] != 0.0);
    quantap_crossover_destroy(xo.crossover);

    QuantapSpectrumTrio trio{};
    quantap_spectrum_trio_create(nullptr);
    quantap_spectrum_trio_create(&trio);
    QUANTAP_NATIVE_EXPECT(trio.fft != nullptr);
    QUANTAP_NATIVE_EXPECT(trio.meters != nullptr);
    QUANTAP_NATIVE_EXPECT(trio.hop != nullptr);
    quantap_spectrum_trio_destroy(&trio);
    QUANTAP_NATIVE_EXPECT(trio.fft == nullptr);
    quantap_spectrum_trio_destroy(nullptr);
}

void expectSameOutput(QuantapInterpolator* adopted, QuantapInterpolator* designed, int block, int multiplier) {
    const int outCount = block * multiplier;
    std::vector<double> in(static_cast<size_t>(block), 0.0);
    std::vector<double> fromAdopt(static_cast<size_t>(outCount), 0.0);
    std::vector<double> fromDesign(static_cast<size_t>(outCount), 0.0);
    in[0] = 1.0;
    quantap_interpolator_process(adopted, in.data(), fromAdopt.data());
    quantap_interpolator_process(designed, in.data(), fromDesign.data());
    for (int i = 0; i < outCount; ++i) {
        QUANTAP_NATIVE_EXPECT(fromAdopt[static_cast<size_t>(i)] == fromDesign[static_cast<size_t>(i)]);
    }
    in[0] = 0.0;
    in[static_cast<size_t>(block / 2)] = -0.5;
    quantap_interpolator_process(adopted, in.data(), fromAdopt.data());
    quantap_interpolator_process(designed, in.data(), fromDesign.data());
    for (int i = 0; i < outCount; ++i) {
        QUANTAP_NATIVE_EXPECT(fromAdopt[static_cast<size_t>(i)] == fromDesign[static_cast<size_t>(i)]);
    }
}

void testLoadDesignedRejectsBadGeometry() {
    const int taps[] = {0, 1, 2, 63};
    const int multipliers[] = {0, 1, 2, 4};
    for (int length : taps) {
        for (int multiplier : multipliers) {
            QuantapInterpolator* dsp = quantap_interpolator_create(63, 32, 2);
            QUANTAP_NATIVE_EXPECT(dsp != nullptr);
            const int ok = (length >= 3 && multiplier >= 1) ? 1 : 0;
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_interpolator_load_designed(
                    dsp, length, multiplier, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
                ok);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_interpolator_load_designed(
                    nullptr, 63, 2, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
                0);
            quantap_interpolator_destroy(dsp);
        }
    }
}

void testLoadKernelRejectsWrongCount() {
    const int lengths[] = {31, 63, 127, 255};
    const int multipliers[] = {1, 2, 4};
    for (int length : lengths) {
        for (int multiplier : multipliers) {
            QuantapInterpolator* dsp = quantap_interpolator_create(length, 32, multiplier);
            QUANTAP_NATIVE_EXPECT(dsp != nullptr);
            std::vector<double> kernel(static_cast<size_t>(length), 0.0);
            kernel[static_cast<size_t>(length / 2)] = 1.0;
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_interpolator_load_kernel(dsp, kernel.data(), length), 1);
            const int outCount = 32 * multiplier;
            std::vector<double> before(static_cast<size_t>(outCount), 0.0);
            std::vector<double> in(32, 0.0);
            in[0] = 1.0;
            quantap_interpolator_process(dsp, in.data(), before.data());
            const int badCounts[] = {0, 1, length - 1, length + 1};
            for (int bad : badCounts) {
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_interpolator_load_kernel(dsp, kernel.data(), bad), 0);
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_interpolator_load_second_kernel(dsp, kernel.data(), bad), 0);
            }
            QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(nullptr, kernel.data(), length), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(dsp, nullptr, length), 0);
            quantap_interpolator_reset(dsp);
            std::vector<double> after(static_cast<size_t>(outCount), 0.0);
            quantap_interpolator_process(dsp, in.data(), after.data());
            for (int i = 0; i < outCount; ++i) {
                QUANTAP_NATIVE_EXPECT(before[static_cast<size_t>(i)] == after[static_cast<size_t>(i)]);
            }
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_interpolator_load_second_kernel(dsp, kernel.data(), length), 1);
            quantap_interpolator_destroy(dsp);
        }
    }
}

void testHybridCrossoverKeepsRateWhenReloadFails() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            QuantapHybrid* hybrid = quantap_hybrid_assemble(
                0, 64, 2, held, 31, 0, 0, 0, 0, 0, nullptr);
            QUANTAP_NATIVE_EXPECT(hybrid != nullptr);
            if (hybrid == nullptr) {
                return;
            }
            QUANTAP_NATIVE_EXPECT_NEAR(hybrid->sampleRate, held);
            double bad[8] = {};
            quantapHybridLoadCrossoverRT(hybrid, bad, 8, want);
            QUANTAP_NATIVE_EXPECT_NEAR(hybrid->sampleRate, held);
            double xo[255] = {};
            quantap_crossover_design(xo, 255, want, 5000.0);
            quantapHybridLoadCrossoverRT(hybrid, xo, 255, want);
            QUANTAP_NATIVE_EXPECT_NEAR(hybrid->sampleRate, want);
            quantap_hybrid_destroy(hybrid);
        }
    }
}

void testAdoptedPrimaryKernelMatchesASecondDesign() {
    const int taps = 63;
    const int block = 32;
    const int mult = 2;
    QuantapInterpolator* left = quantap_interpolator_create(taps, block, mult);
    QuantapInterpolator* copy = quantap_interpolator_create(taps, block, mult);
    QuantapInterpolator* again = quantap_interpolator_create(taps, block, mult);
    QuantapInterpolator* wider = quantap_interpolator_create(taps, block, 4);
    QUANTAP_NATIVE_EXPECT(left != nullptr && copy != nullptr && again != nullptr && wider != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_interpolator_load_designed(
            left, taps, mult, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(nullptr, left), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(copy, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(copy, copy), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(wider, left), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(copy, left), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_interpolator_load_designed(
            again, taps, mult, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
        1);
    expectSameOutput(copy, again, block, mult);

    const int partTaps = 200;
    const int partBlock = 64;
    QuantapInterpolator* partL = quantap_interpolator_create(partTaps, partBlock, mult);
    QuantapInterpolator* partR = quantap_interpolator_create(partTaps, partBlock, mult);
    QuantapInterpolator* partAgain = quantap_interpolator_create(partTaps, partBlock, mult);
    QUANTAP_NATIVE_EXPECT(partL != nullptr && partR != nullptr && partAgain != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_interpolator_load_designed(
            partL, partTaps, mult, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_adopt_primary(partR, partL), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_interpolator_load_designed(
            partAgain, partTaps, mult, quantapDSPPhaseLinear, 0, 0, 0, quantapDSPPhaseMathSoxLerp),
        1);
    expectSameOutput(partR, partAgain, partBlock, mult);

    quantap_interpolator_destroy(left);
    quantap_interpolator_destroy(copy);
    quantap_interpolator_destroy(again);
    quantap_interpolator_destroy(wider);
    quantap_interpolator_destroy(partL);
    quantap_interpolator_destroy(partR);
    quantap_interpolator_destroy(partAgain);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(LivePipelineBridgePolicyTests) {
    testMatchesKernelsEqualityAndClamps();
    testAdoptTapRateSkip();
    testPackHoldBits();
    testBudgetTapRate();
    testBlockBudgetNs();
    testLiveAssembleResetDestroy();
    testLoadDesignedRejectsBadGeometry();
    testLoadKernelRejectsWrongCount();
    testHybridCrossoverKeepsRateWhenReloadFails();
    testAdoptedPrimaryKernelMatchesASecondDesign();
    testHPSSCrossoverAndSpectrumOpen();
}
