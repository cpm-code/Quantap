#include <limits>
#include "SpectrumPolicyBridge.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumSharedBufferBridge.h"
#include "SpectrumFFT.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <vector>
#include "SpectrumTraceBuild.h"
#include "SpectrumFFTRing.h"
#include <cstring>

namespace {

void testUsagePlanResolve() {
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_spectrum_usage_target_bin_hz(), kPCMRate44100 / 32768.0, 1e-12);

    struct Row {
        double rate;
        int fft;
        int hop;
    };
    const Row expected[] = {
        {kPCMRate44100, 32768, 256},
        {kPCMRate48000, 32768, 256},
        {88200.0, 65536, 512},
        {96000.0, 65536, 512},
        {176400.0, 131072, 1024},
        {192000.0, 131072, 1024},
        {352800.0, 131072, 2048},
        {384000.0, 131072, 2048},
        {705600.0, 131072, 4096},
        {768000.0, 131072, 4096},
    };
    for (const Row& row : expected) {
        const QuantapSpectrumUsagePlan p =
            quantap_spectrum_usage_resolve(row.rate);
        QUANTAP_NATIVE_EXPECT_EQ(p.live, 1);
        QUANTAP_NATIVE_EXPECT_EQ(p.fftSize, row.fft);
        QUANTAP_NATIVE_EXPECT_EQ(p.hopFrames, row.hop);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_spectrum_usage_nearest_fft(row.rate), row.fft);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_spectrum_usage_hop_frames(row.fft, row.rate), row.hop);
    }

    const QuantapSpectrumUsagePlan idle = quantap_spectrum_usage_resolve(0.0);
    QUANTAP_NATIVE_EXPECT_EQ(idle.live, 0);
    QUANTAP_NATIVE_EXPECT_EQ(idle.hopFrames, 1);
    QUANTAP_NATIVE_EXPECT_EQ(idle.fftSize, 32768);

    const QuantapSpectrumUsagePlan bad =
        quantap_spectrum_usage_resolve(std::nan(""));
    QUANTAP_NATIVE_EXPECT_EQ(bad.live, 0);

    const int sizesTie[] = {32768, 65536};
    const double distTie[] = {0.5, 0.5};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_usage_choose_nearest(sizesTie, distTie, 2), 32768);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_usage_choose_nearest(nullptr, nullptr, 0), 2048);

    const double tieRate =
        std::sqrt(32768.0 * 65536.0) * kPCMRate44100 / 32768.0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_usage_nearest_fft(tieRate), 65536);
}

void testUsagePlanMatchingShorter() {
    const QuantapSpectrumUsagePlan tap =
        quantap_spectrum_usage_resolve(kPCMRate44100);
    const QuantapSpectrumUsagePlan dsp =
        quantap_spectrum_usage_resolve(352800.0);
    const QuantapSpectrumUsagePlan matched =
        quantap_spectrum_usage_matching_dsp(tap, dsp);
    QUANTAP_NATIVE_EXPECT(matched.fftSize <= tap.fftSize);
    QUANTAP_NATIVE_EXPECT_EQ(matched.live, 1);

    const QuantapSpectrumUsagePlan shortP =
        quantap_spectrum_usage_shorter(dsp, tap);
    const bool shortOk =
        shortP.fftSize == dsp.fftSize || shortP.fftSize == tap.fftSize;
    QUANTAP_NATIVE_EXPECT(shortOk);
}

void testLRebin() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_lrebin_max_stride(), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_feed_frames(), 131072 * 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_lrebin_stride(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_lrebin_stride(4), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_lrebin_stride(32), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_stride_rates(kPCMRate705600, kPCMRate44100, 4), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_stride_rates(kPCMRate176400, kPCMRate44100, 16), 4);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_stride_rates(0.0, kPCMRate44100, 8), 8);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_source_frames(32768, 4), 131072);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_lrebin_tap_phase(5, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_tap_delay_frames(5, 4, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_tap_delay_frames(5, 4, 10), 11);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_tap_delay_frames(5, 0, 10), 15);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_tap_delay_frames(-4, 4, 3), 3);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_source_hold_end(4000, 11), 3989ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_source_hold_end(10, 50), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_hold_end(16000, 4, 11), 3989ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_hold_end(100, 4, 50), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_output_music_end(4000, 11), 3989ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_music_end_for_pipe(17024, 4, 4256), 4256ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_music_end_for_pipe(17024, 4, 5000), 4256ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_music_end_for_pipe(17024, 4, 0), 4256ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_lrebin_hold_end_matching_pipe_lag(
            10000, 8000, 4000, 4, 11),
        10000ull - 11ull - (4000ull / 4ull));
}

void testHopGatesDecide() {
    QuantapSpectrumHopGatesIn in{};
    QuantapSpectrumHopGatesOut out{};
    quantap_spectrum_hop_gates_decide(nullptr, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.anyReady, 0);

    in.dspOn = 0;
    in.toneWanted = 0;
    in.sessionMultiplier = 1;
    in.peakIndex = 0;
    in.limiterTapFrames = 0;
    in.tapPeek = 10000;
    in.tapFeedRate = kPCMRate44100;
    in.dspRate = kPCMRate44100;
    in.shapedRate = kPCMRate44100;
    in.compareRate = kPCMRate44100;
    in.toneRate = kPCMRate44100;
    in.holdFeedRate = kPCMRate44100;
    in.lastTapSeq = 0;
    quantap_spectrum_hop_gates_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.anyReady, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.tapReady, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.tapPlan.live, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.tapPlan.fftSize, 32768);
    QUANTAP_NATIVE_EXPECT_EQ(out.multiplier, 1);

    // DSP on with shared peeks → shared cursor path, tap rides pipe.
    in = QuantapSpectrumHopGatesIn{};
    in.dspOn = 1;
    in.sessionMultiplier = 8;
    in.peakIndex = 100;
    in.limiterTapFrames = 11;
    in.tapPeek = 5000;
    in.dspPeek = 40000;
    in.shapedPeek = 40000;
    in.holdPeek = 5000;
    in.tapFeedRate = kPCMRate44100;
    in.dspRate = 352800.0;
    in.shapedRate = 352800.0;
    in.holdFeedRate = kPCMRate44100;
    in.compareRate = 352800.0;
    in.toneRate = 352800.0;
    in.lastDSPSeq = 0;
    in.lastShapedSeq = 0;
    in.lastTapSeq = 0;
    in.lastHoldSeq = 0;
    quantap_spectrum_hop_gates_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.multiplier, 8);
    QUANTAP_NATIVE_EXPECT_EQ(out.dspReady, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.shapedReady, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.hasDSPCursor, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.hasShapedCursor, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.dspCursor, out.shapedCursor);
    QUANTAP_NATIVE_EXPECT_EQ(out.tapReady, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.holdReady, 1);
    QUANTAP_NATIVE_EXPECT(out.tapDelayFrames > 0);
}

} // namespace

int runSpectrumPolicyBridgePolicyTestsMore();

QUANTAP_NATIVE_TEST(SpectrumPolicyBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testUsagePlanResolve();
    testUsagePlanMatchingShorter();
    testLRebin();
    testHopGatesDecide();
    if (runSpectrumPolicyBridgePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testSpectrumPlotPaintDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_should_paint(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_should_paint(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_link_paused(0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_link_paused(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_link_paused(0, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_should_redraw_on_unpause(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_should_redraw_on_unpause(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_defers_chrome_reveal_after_present(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_same_rate(1.0, 1.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_plot_same_rate(1.0, 2.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_plot_same_rate(
            std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::quiet_NaN()),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_plot_background_needs_redraw(
            0, 22050.0, 22050.0, 24, 1, 22050.0, 22050.0, 24),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_plot_needs_layout_paint(100, 100, 90, 90, 80, 80, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_plot_needs_layout_paint(100, 100, 100, 100, 80, 80, 8), 0);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_plot_preferred_frame_hertz(120, 120.0, 0) == 120.0f);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_plot_preferred_frame_hertz(60, 120.0, 0) == 60.0f);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_plot_preferred_frame_hertz(144, 120.0, 30) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_plot_preferred_frame_hertz(120, 120.0, 60) == 60.0f);
}

void testBitFloorOverlayAndPlotFloor() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_bitfloor_overlay_should_apply(
            100, 100, -110, 0, 8, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 100, 100, -110, 0, 16, -96.33),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_bitfloor_overlay_should_apply(
            4, 100, -110, 0, 8, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 4, 100, -110, 0, 16, -96.33),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_bitfloor_overlay_should_apply(
            100, 100, -110, 0, 8, 1,
            1, 2, 100, 100, -110, 0, 16, -96.33,
            1, 2, 100, 100, -110, 0, 16, -96.33),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_bitfloor_overlay_should_apply(
            100, 100, -110, 0, 8, 1,
            1, 2, 100, 100, -110, 0, 16, -96.33,
            1, 2, 100, 100, -110, 0, 24, -96.33),
        1);

    struct PlotFloorRow {
        int mode;
        int overlay;
        double floorDb;
        int bits;
        double expect;
    };
    // round(-20·log10(2^bits), 2): the bit-floor marks the plot resolves to.
    static constexpr double kBits16FloorDb = -96.33;
    static constexpr double kBits24FloorDb = -144.49;
    static constexpr PlotFloorRow kPlotFloors[] = {
        {0, 0, -30, 16, -30},
        {quantapSpectrumPlotFloorAuto, 1, -110, 0, -110},
        {quantapSpectrumPlotFloorAuto, 1, -110, 16, kBits16FloorDb},
        {quantapSpectrumPlotFloorAuto, 1, -110, 24, kBits24FloorDb},
        {quantapSpectrumPlotFloorDBFS110, 1, -110, 24, -110},
        {99, 1, -110, 16, -110},
    };
    for (const auto& row : kPlotFloors) {
        QUANTAP_NATIVE_EXPECT_DBL9(
            quantap_spectrum_plot_floor_resolved(row.mode, row.overlay, row.floorDb, row.bits),
            row.expect);
    }
}

void testFanoutAndDisplayBinning() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_fft_fanout_plan(0), quantapSpectrumFFTFanoutSerial);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_fft_fanout_plan(1), quantapSpectrumFFTFanoutSerial);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_fft_fanout_plan(2), quantapSpectrumFFTFanoutConcurrent);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_display_should_collapse_to_mix(10.0, 5.0, 22050.0, 20000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_display_should_collapse_to_mix(10.0, 5.0, 22050.0, 30000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_display_should_collapse_to_mix(1.0, 5.0, 22050.0, 20000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_display_should_collapse_to_mix(10.0, 0.0, 22050.0, 20000.0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_display_should_share_mix_passband(10.0, 5.0, 22050.0, 20.0, 30000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_display_should_share_mix_passband(10.0, 5.0, 22050.0, 22000.0, 30000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_display_should_share_mix_passband(10.0, 5.0, 22050.0, 20.0, 20000.0), 0);
}

void testBitFloorRecordingFloorPeel() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_exact_level_db(16), (-(20.0 * std::log10(std::pow(2.0, 16.0)))));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_exact_level_db(24), (-(20.0 * std::log10(std::pow(2.0, 24.0)))));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_exact_level_db(15), quantap_spectrum_bit_floor_exact_level_db(16));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_exact_level_db(17), quantap_spectrum_bit_floor_exact_level_db(24));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_lufs_from_ms(0.0, -0.691)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_lufs_from_ms(std::nan(""), -0.691)));
    const double lufs = quantap_spectrum_lufs_from_ms(0.1, -0.691);
    QUANTAP_NATIVE_EXPECT(std::isfinite(lufs));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_peak_hz(nullptr, 0, kPCMRate48000, 8192), 0.0);
    const float peakBins[] = {-120.f, -6.f, -12.f};
    const double peakHz = quantap_spectrum_peak_hz(peakBins, 3, kPCMRate48000, 8);
    QUANTAP_NATIVE_EXPECT(std::fabs(peakHz - 6000.0) < 1.0);

    double level = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_level_db(nullptr, 0, -96.33, -120.0, 0.5, 0.05, &level), 0);
    const float slamOnly[] = {-120.f};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_level_db(slamOnly, 1, -96.33, -120.0, 0.5, 0.05, &level), 0);
    const float content[] = {-80.f, -70.f, -60.f, -50.f};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_level_db(content, 4, -INFINITY, -120.0, 0.5, 0.0, &level), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(level, -(80.0));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_level_db(content, 4, -INFINITY, -120.0, 0.5, 1.0, &level), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(level, -(50.0));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_level_db(
            content, 4, -INFINITY, -120.0, 0.5, std::nan(""), &level),
        1);

    int bits = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_aligned_bit_depth(-96.33, &bits), 1);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_aligned_bit_depth(-102.35, &bits), 1);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 17);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_aligned_bit_depth(std::nan(""), &bits), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_slam(std::nan(""), -96.33, -120.0, 0.5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_slam(-120.0, -96.33, -120.0, 0.5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_slam(-96.33, -96.33, -200.0, 0.5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_slam(-80.0, -96.33, -120.0, 0.5), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_slam(std::numeric_limits<double>::infinity(), -96.33, -120.0, 0.5), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_is_meaningful(-95.0, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_is_meaningful(-70.0, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_is_meaningful(-100.0, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_is_meaningful(-143.0, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_recording_floor_is_meaningful(std::nan(""), 16), 0);

    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_recording_floor_exact_level_db(12), -(20.0 * std::log10(std::pow(2.0, 12.0))));
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_spectrum_recording_floor_exact_level_db(0),
        quantap_spectrum_recording_floor_exact_level_db(1));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_recording_floor_exact_level_db(20), -(20.0 * std::log10(std::pow(2.0, 20.0))));
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_spectrum_recording_floor_rounded_level_db(16),
        std::round(quantap_spectrum_recording_floor_exact_level_db(16) * 100.0) / 100.0);

    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_db_per_bit(), 20.0 * std::log10(2.0));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_legend_level_db(20), -(20.0 * std::log10(std::pow(2.0, 20.0))));
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_legend_level_db(0), quantap_spectrum_bit_floor_legend_level_db(1));
    QUANTAP_NATIVE_EXPECT(
        quantap_spectrum_bit_floor_legend_level_db(20) != quantap_spectrum_bit_floor_exact_level_db(20));

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_shows(std::nan(""), -110.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_shows(-96.33, -30.0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_shows_in_range(-96.33, -30.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_card_level_db(16), -96.33);
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_spectrum_bit_floor_card_level_db(16),
        std::round(quantap_spectrum_bit_floor_exact_level_db(16) * 100.0) / 100.0);
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_spectrum_bit_floor_card_level_db(24),
        std::round(quantap_spectrum_bit_floor_exact_level_db(24) * 100.0) / 100.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_card_level_db(0), -96.33);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_card_level_db(20), -144.49);
    char label[16] = {};
    quantap_spectrum_bit_floor_card_label(0, -110.0, 0.0, label, sizeof(label));
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "16-bit") == 0);
    quantap_spectrum_bit_floor_card_label(24, -110.0, 0.0, label, sizeof(label));
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "24-bit") == 0);
    quantap_spectrum_bit_floor_card_label(0, -110.0, 0.0, nullptr, 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_is_gutter_bit_major(-96.33, -110.0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_is_gutter_bit_major(-90.0, -110.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_is_gutter_bit_major(-144.49, -110.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_is_gutter_bit_major(std::nan(""), -110.0, 0.0), 0);
    int visible[3] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_visible_scale_bits(-110.0, 0.0, visible, 3), 1);
    QUANTAP_NATIVE_EXPECT_EQ(visible[0], 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_visible_scale_bits(-144.49, 0.0, visible, 3), 3);
    QUANTAP_NATIVE_EXPECT_EQ(visible[0], 16);
    QUANTAP_NATIVE_EXPECT_EQ(visible[1], 20);
    QUANTAP_NATIVE_EXPECT_EQ(visible[2], 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_visible_scale_bits(-96.33, 0.0, nullptr, 0), 1);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_mark_db(16, -110.0, 0.0), -96.33);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_mark_db(0, -110.0, 0.0), -96.33);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_mark_db(0, -144.49, 0.0), -144.49);
    double paint = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_paint_db(-96.33, -30.0, 0.0, &paint), 1);
    QUANTAP_NATIVE_EXPECT_DBL(paint, -30.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_paint_db(std::nan(""), -110.0, 0.0, &paint), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_replaces_grid_line(-99.0, -96.33, -110.0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_replaces_grid_line(-99.0, -96.33, -30.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_bit_floor_replaces_grid_line_for_scale_marks(-120.41, -144.49, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_replaces_grid_line_for_card(-120.0, 24, -144.49, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_paints_separate_reference_16(24, -144.49, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_paints_separate_reference_16(16, -110.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_gutter_axis_step_db(-15.0, 0.0, 200.0), 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_gutter_axis_step_db(-144.49, 0.0, 200.0), 2.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_bit_floor_gutter_axis_step_db(std::nan(""), 0.0, 200.0), 2.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_caption_toward_ceiling(100.0, 10.0, 11.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_bit_floor_caption_toward_ceiling(100.0, 10.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_DBL(
        quantap_spectrum_bit_floor_caption_origin_y(100.0, 10.0, 11.0, 1.0), 89.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_shows(-96.33, -110.0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_shows(-96.33, -30.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_recording_floor_shows(std::nan(""), -110.0, 0.0), 0);

    char text[32];
    quantap_spectrum_note_label(440.0, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "A4") == 0);
    quantap_spectrum_note_label(261.626, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "C4") == 0);
    quantap_spectrum_note_label(0.001, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "—") == 0);
    quantap_spectrum_hz_label(1500.0, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "1.5k") == 0);
    quantap_spectrum_hz_label(20.0, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "20.0") == 0);
    quantap_spectrum_db_label(-3.0, 0, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "-3") == 0);
    quantap_spectrum_db_label(-144.49, 0, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "−∞") == 0);
    quantap_spectrum_plot_axis_db_label(-90.5, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "−90.50") == 0);
    quantap_spectrum_plot_axis_db_label(-96.329, text, 32);
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "−96.33") == 0);
}

} // namespace

int runSpectrumPolicyBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSpectrumPlotPaintDecide();
    testBitFloorOverlayAndPlotFloor();
    testFanoutAndDisplayBinning();
    testBitFloorRecordingFloorPeel();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

namespace sub_SpectrumPolicyBridgePolicyTestsDisplay {
int runSpectrumPolicyBridgePolicyTestsDisplay();
}

int runSpectrumPolicyBridgePolicyTestsMore() {
    if (more_section::runSpectrumPolicyBridgePolicyTestsMore() != 0) return 1;
    return sub_SpectrumPolicyBridgePolicyTestsDisplay::runSpectrumPolicyBridgePolicyTestsDisplay();
}
