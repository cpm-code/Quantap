#include "AudioDeadlinePolicy.h"
#include "DSPKnobPaintDoor.h"
#include "DSPKernelDoor.h"
#include "PolicyTables.h"
#include "DSPMultiplierSession.h"
#include "DSPPolicyDoor.h"
#include "HostPipeDSPChromeDoor.h"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "PipeCommitSession.h"
#include "PolicyTablesSourceToSink.h"
#include "UpsamplerDSP.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

const int kAllowed[] = {2, 4, 8, 16};
const double kAllRates[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000, kPCMRate352800, kPCMRate384000, kPCMRate705600, kPCMRate768000};
const int kDepths24[] = {16, 24};
const int kDepths16[] = {16};

int rateCountUpTo(double dacMax) {
    int n = 0;
    for (double r : kAllRates) {
        if (r <= dacMax + 0.5) ++n;
    }
    return n;
}

int pointlessAt(double native, double dacMax, const int* depths, int depthCount) {
    const int n = rateCountUpTo(dacMax);
    return quantap_dsp_pointless(
        0, n == 0 ? 1 : 0, 0, 0, native, kAllowed, 4, kAllRates, n, nullptr, nullptr, 0,
        depths, depthCount);
}

int resolvedAt(int mode, double native, double dacMax) {
    const int n = rateCountUpTo(dacMax);
    return quantap_resolved_multiplier(
        1, mode, mode, 0, 0, 0, 0, native, kAllowed, 4, 2, kAllRates, n, nullptr, nullptr, 0,
        kDepths24, 2);
}

int expectedL(double native, double dacMax, int mode) {
    if (native > dacMax + 0.5) return 0; // off / pointless
    int grid[4];
    int g = 0;
    for (int L : kAllowed) {
        if (native * static_cast<double>(L) <= dacMax + 0.5) grid[g++] = L;
    }
    if (g == 0) return 1;
    if (mode == 0) return grid[g - 1];
    for (int i = 0; i < g; ++i) {
        if (grid[i] == mode) return mode;
    }
    int below = 0;
    for (int i = 0; i < g; ++i) {
        if (grid[i] < mode) below = grid[i];
    }
    return below != 0 ? below : grid[0];
}

void testPointlessOnlyWithoutTwentyFourBitAtSourceRate() {
    const double dacs[] = {kPCMRate48000, kPCMRate96000, kPCMRate192000, kPCMRate384000, kPCMRate768000};
    for (double native : kAllRates) {
        for (double dacMax : dacs) {
            const int off = native > dacMax + 0.5;
            QUANTAP_NATIVE_EXPECT_EQ(pointlessAt(native, dacMax, kDepths24, 2), off ? 1 : 0);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(pointlessAt(kPCMRate44100, kPCMRate192000, kDepths16, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 1, 1, 0, kPCMRate44100, kAllowed, 4, nullptr, 0, nullptr, nullptr, 0, kDepths16, 1),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 0, 0, 1, kPCMRate44100, kAllowed, 4, kAllRates, 2, nullptr, nullptr, 0, kDepths24, 2),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            1, 0, 0, 0, kPCMRate44100, kAllowed, 4, kAllRates, 2, nullptr, nullptr, 0, kDepths24, 2),
        0);
}

void testEnableGateNeverBlocksOneX() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(0, 0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(0, 1), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(0, 0), -1);
}

void testResolversAgreeAcrossRateTable() {
    const int modes[] = {0, 2, 4, 8, 16};
    const double dacs[] = {kPCMRate48000, kPCMRate96000, kPCMRate192000, kPCMRate384000, kPCMRate768000};
    for (double native : kAllRates) {
        for (double dacMax : dacs) {
            for (int mode : modes) {
                const int expect = expectedL(native, dacMax, mode);
                if (expect == 0) {
                    QUANTAP_NATIVE_EXPECT_EQ(pointlessAt(native, dacMax, kDepths24, 2), 1);
                    continue;
                }
                QUANTAP_NATIVE_EXPECT_EQ(resolvedAt(mode, native, dacMax), expect);
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_source_to_sink_resolve_multiplier(mode, native, dacMax, 1), expect);
            }
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(0, kPCMRate44100, 0, 1), 2);
}

void testMultiplierSessionAppliesOneXWithoutClamp() {
    QuantapDSPEnableGateSampleIn in{};
    QuantapDSPEnableGateSampleOut out{};
    in.pointless = 0;
    in.capsUnresolved = 0;
    quantap_dsp_enable_gate_sample_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.blocked, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayEnable, 1);

    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_session_step(&session), quantapDSPMultiplierHostSampleEnable);
    session.sessionOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_session_step(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_session_step(&session), quantapDSPMultiplierHostSampleApply);
    session.liveMultiplier = 1;
    session.mayEnable = 1;
    session.changed = 1;
    session.reconfigure = 1;
    session.isPreview = 0;
    session.dspLoopIsLive = 0;
    session.isAuto = 1;
    session.maxRendererRate = kPCMRate48000;
    const int32_t first = quantap_dsp_multiplier_session_step(&session);
    QUANTAP_NATIVE_EXPECT(first != quantapDSPMultiplierHostClamp);
}

void testWantedKernelSnapAndRebuildKeepAtOneX() {
    quantap::sourcesink::Slot slot{};
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 0;
    slot.settings.endpointBits = 24;
    slot.settings.dacMaxRateHz = kPCMRate48000;
    slot.parkHz = kPCMRate44100;
    slot.dspKernelStaged = 1;
    slot.dspKernel.filterLength = 1023;
    slot.dspKernel.blockFrames = 512;
    const auto snap = quantap::sourcesink::wantedDSPKernelSnap(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(snap.multiplier, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 1);

    slot.settings.multiplier = 1;
    slot.settings.dacMaxRateHz = kPCMIntRate768000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::wantedDSPKernelSnap(&slot).multiplier, 1);
}

void testOneXEgressIsLockedRate() {
    for (double r : kAllRates) {
        QUANTAP_NATIVE_EXPECT_DBL(quantap_sourcesink_locked_egress_hz(r, 1, 1), r);
        QUANTAP_NATIVE_EXPECT_DBL(quantap_sourcesink_locked_egress_hz(r, 0, 1), r);
    }
}

void testDeferSupplementalFinalHzAtOneX() {
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_pipe_commit_defer_supplemental_final_hz(kPCMRate44100, 0, 1, 1, 4), kPCMRate44100);
    const double fallback = quantap_pipe_commit_defer_supplemental_final_hz(kPCMRate44100, 0, 1, 0, 4);
    QUANTAP_NATIVE_EXPECT(fallback > kPCMRate44100);
}

void testRenderModeAndDelayVisualAtOneX() {
    const int phases[] = {
        quantapDSPPhaseLinear, quantapDSPPhaseMinimum, quantapDSPPhaseHybridTransient,
        quantapDSPPhaseHybridBands, quantapDSPPhaseApodizing};
    const int convs[] = {
        quantapDSPConvolvePolyphase, quantapDSPConvolveHalfband, quantapDSPConvolveBandwidthMix,
        quantapDSPConvolveSpectralMix};
    for (int phase : phases) {
        for (int conv : convs) {
            QuantapDSPRenderMode mode{};
            quantap_dsp_render_mode(phase, conv, 1, &mode);
            QUANTAP_NATIVE_EXPECT_EQ(mode.mode, 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_halfband(conv, phase, 1), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_bandwidth_mix(conv, phase, 1), 0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_delay_visual_peak_index(1000, 1, phase, conv, 50, 20), 0);
        }
    }
}

void testOneXDSPWidthsEmitTwentyFourBit() {
    quantap::sourcesink::Slot slot{};
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 0;
    slot.settings.endpointBits = 16;
    slot.settings.dspOutputBits = 0;
    slot.settings.dspOutputCeilingBits = 0;
    slot.settings.dacMaxRateHz = kPCMRate48000;
    slot.facts.confirmBits = 24;
    slot.parkHz = kPCMRate44100;
    const auto widths = quantap::sourcesink::dspWidths(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(widths.rendererMax, 24);
    QUANTAP_NATIVE_EXPECT_EQ(widths.emitBits, 24);
}

void testChromeAdoptsOneXOnlyWhenLive() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_chrome_adopts_multiplier(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_chrome_adopts_multiplier(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_chrome_adopts_multiplier(2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_chrome_adopts_multiplier(4, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_chrome_adopts_multiplier(0, 1), 0);
}

void testOneXReasonAndCopyLines() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_enable_block_reason_line(0), "Needs 24-bit at the source rate.") == 0);
    const char* banner = quantap_dsp_enable_block_reason_line(1);
    QUANTAP_NATIVE_EXPECT(std::strstr(banner, "upsampler is bypassed") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(banner, "DSP stays off") == nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(banner, "packed bits") == nullptr);

    QuantapDSPHearingFacts facts{};
    facts.enabled = 1;
    facts.multiplier = 1;
    facts.taps = 1023;
    facts.outputBits = 24;
    std::snprintf(facts.outputRateLabel, sizeof(facts.outputRateLabel), "48 kHz");
    QuantapDSPHearingStoryPaint story{};
    quantap_dsp_hearing_story_paint(&facts, &story);
    QUANTAP_NATIVE_EXPECT(std::strstr(story.headlineBuf, "upsampler bypassed") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(story.headlineBuf, "DSP stays off") == nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(story.timingBuf, "source rate") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(story.chipsBuf[0], "1×") != nullptr || story.chipCount > 0);

    QuantapDSPComboCopyPaint copy{};
    quantap_dsp_combo_copy_paint(&facts, &copy);
    QUANTAP_NATIVE_EXPECT(std::strstr(copy.headlineBuf, "upsampler bypassed") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(copy.headlineBuf, "packed bits") == nullptr);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPOneXPolicyTests) {
    testPointlessOnlyWithoutTwentyFourBitAtSourceRate();
    testEnableGateNeverBlocksOneX();
    testResolversAgreeAcrossRateTable();
    testMultiplierSessionAppliesOneXWithoutClamp();
    testWantedKernelSnapAndRebuildKeepAtOneX();
    testOneXEgressIsLockedRate();
    testDeferSupplementalFinalHzAtOneX();
    testRenderModeAndDelayVisualAtOneX();
    testOneXDSPWidthsEmitTwentyFourBit();
    testChromeAdoptsOneXOnlyWhenLive();
    testOneXReasonAndCopyLines();
}
