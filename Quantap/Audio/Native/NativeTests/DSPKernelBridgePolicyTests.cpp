#include "DSPKernelBridge.h"
#include "NativeTestAssert.hpp"
#include "DSPToneEQ.h"
#include "DSPPolicyBridge.h"
#include "UpsamplerDSP.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "DSPAttachCatalogBridge.h"
#include "AudioDeadlineShared.h"
#include "TapHALBridge.h"
#include <cstdint>
#include <cstring>

extern "C" {
#include "DACAUHALBridgeVolume.h"
}

namespace sub_DSPLivePipelineAccessBridgePolicyTests {
int runDSPLivePipelineAccessBridgePolicyTests();
}

namespace {

void testLimitCeilingClamp() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.05), quantapDSPLimitCeilingTight);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.1), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.3), quantapDSPLimitCeilingDACMargin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(0.0), quantapDSPLimitCeilingTight);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-1.0), quantapDSPLimitCeilingDACMargin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.2), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.075), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.06), quantapDSPLimitCeilingTight);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-0.25), quantapDSPLimitCeilingDACMargin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(99.0), quantapDSPLimitCeilingTight);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-99.0), quantapDSPLimitCeilingDACMargin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(NAN), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(INFINITY), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_limit_ceiling_clamp(-INFINITY), quantapDSPLimitCeilingStandard);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_dsp_limit_ceiling_db(quantapDSPLimitCeilingTight), -0.05, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_dsp_limit_ceiling_db(quantapDSPLimitCeilingStandard), -0.1, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_dsp_limit_ceiling_db(quantapDSPLimitCeilingDACMargin), -0.3, 1e-12);
}

void testTapLengthClamp() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(16384), 16384);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(32768), 32768);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(65536), 65536);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(131072), 131072);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(262144), 262144);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(1048576), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(250000), 262144);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(1000000), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(2000000), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(4000000), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(0), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(-1), 1048576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_clamp(31), 16384);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_sinc_tap_length_default(), 1048576);
}

void testMakeAllStaging() {
    QuantapToneSOSCoeff out[8];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(0, 0, 0, 1000.0, 6.0, 0.707, 12, kPCMRate44100, out, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(0, 0, 1, 1000.0, 6.0, 0.707, 12, kPCMRate44100, out, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(0, 0, 1, 1000.0, 0.01, 0.707, 12, kPCMRate44100, out, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 1, 1, 8000.0, 0.0, 0.707, 12, kPCMRate44100, out, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 0, 1, 8000.0, 0.0, 0.707, 6, kPCMRate44100, out, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 0, 1, 8000.0, 0.0, 0.707, 24, kPCMRate44100, out, 8), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 0, 1, 8000.0, 0.0, 0.707, 30, kPCMRate44100, out, 8), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(3, 0, 1, 80.0, 0.0, 0.707, 18, kPCMRate44100, out, 8), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(0, 0, 1, 1000.0, 3.0, 1.0, 36, kPCMRate48000, out, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 0, 1, 8000.0, 0.0, 0.707, 24, kPCMRate44100, nullptr, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make_all(4, 0, 1, 8000.0, 0.0, 0.707, 24, kPCMRate44100, out, 0), 0);
    const int slopes[] = {6, 12, 18, 24, 30, 36};
    const int kinds[] = {3, 4};
    for (double rate : kPCMRates) {
        for (int kind : kinds) {
            for (int slope : slopes) {
                const int need = (slope / 12) + (((slope % 12) == 6) ? 1 : 0);
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_tone_sos_make_all(kind, 0, 1, 8000.0, 0.0, 0.707, slope, rate, out, 8), need);
                if (need > 1) {
                    QUANTAP_NATIVE_EXPECT_EQ(
                        quantap_tone_sos_make_all(kind, 0, 1, 8000.0, 0.0, 0.707, slope, rate, out, need - 1), 0);
                }
            }
        }
    }
}

void testDesignMagnitudeDb() {
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_design_magnitude_db(1, 0, 0, 1000.0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0),
        0.0,
        1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_design_magnitude_db(0, 0, 0, 1000.0, kPCMRate48000, 0.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0),
        -120.0,
        1e-12);
    QuantapToneSOSCoeff peak{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tone_sos_make(0, 0, 1, 1000.0, 6.0, 0.707, kPCMRate48000, &peak), 1);
    const double atPeak = 20.0 * std::log10(
                                     std::max(quantap_tone_sos_coeff_magnitude(&peak, 1000.0, kPCMRate48000), 1e-12));
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_design_magnitude_db(
            0, 0, 0, 1000.0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, &peak, 1),
        atPeak,
        1e-12);
    const double hz[] = {100.0, 1000.0};
    const double db[] = {0.0, 6.0};
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_design_magnitude_db(
            0, 0, 1, 500.0, kPCMRate48000, 0.0, nullptr, 0, hz, db, 2, nullptr, 0),
        -120.0,
        1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_q_from_bandwidth_octaves(1.0),
        1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0)),
        1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_q_min(), 0.05, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_q_max(), 40.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_band_min_hz(), 10.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_band_gain_min_db(), -24.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_band_gain_max_db(), 24.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_tone_audible_min_hz(), 20.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_tone_audible_max_hz(kPCMRate44100), 20000.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_tone_audible_max_hz(8000.0), 4000.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_tone_audible_max_hz(0.0), 20.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
        quantap_tone_audible_max_hz(std::numeric_limits<double>::quiet_NaN()), 20.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_q_from_option_drag(1.0, 0.0), 1.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_q_from_option_drag(1.0, 120.0), 0.05, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_q_from_option_drag(1.0, -120.0 * 50.0), 40.0, 1e-12);
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_dsp_tone_q_from_option_drag(std::numeric_limits<double>::quiet_NaN(), 0.0)));
}

void testDelayVisualPeakIndex() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(1000, 4, quantapDSPPhaseLinear, quantapDSPConvolvePolyphase, 0, 0),
        499);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(1000, 4, quantapDSPPhaseGaussian, quantapDSPConvolvePolyphase, 0, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(1000, 4, quantapDSPPhaseMainLobe, quantapDSPConvolvePolyphase, 0, 0),
        3);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(1000, 4, quantapDSPPhaseMinimum, quantapDSPConvolvePolyphase, 50, 0),
        50);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(1000, 4, quantapDSPPhaseMaximum, quantapDSPConvolvePolyphase, 50, 0),
        949);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_delay_visual_peak_index(
            1000, 4, quantapDSPPhaseIntermediate, quantapDSPConvolvePolyphase, 0, 127),
        500);
}

} // namespace

void testDelayPaintMultiplierPrefersLive() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_delay_presentation_multiplier(16, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_delay_presentation_multiplier(0, 8), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_delay_presentation_multiplier(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_delay_presentation_multiplier(-1, 4), 4);
}

void testMagnitudeTraceGrid() {
    double hz[8] = {};
    double db[8] = {};
    const int wrote = quantap_tone_magnitude_trace(
        1, 0, 0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0,
        100.0, 10000.0, 2, hz, db, 8);
    QUANTAP_NATIVE_EXPECT_EQ(wrote, 3);
    QUANTAP_NATIVE_EXPECT_DBL9(hz[0], 100.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(hz[1] - 1000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::fabs(hz[2] - 10000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT_EQ(db[0], 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(db[1], 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(db[2], 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tone_magnitude_trace(
            1, 0, 0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0,
            100.0, 10000.0, -4, hz, db, 8),
        3);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tone_magnitude_trace(
            1, 0, 0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0,
            100.0, 10000.0, 2, nullptr, db, 8),
        0);
    double peakHz = -1.0;
    double peakDb = -1.0;
    quantap_tone_magnitude_peak(
        1, 0, 0, kPCMRate48000, 1.0, nullptr, 0, nullptr, nullptr, 0, nullptr, 0,
        100.0, 10000.0, 2, &peakHz, &peakDb);
    QUANTAP_NATIVE_EXPECT_DBL9(peakHz, 100.0);
    QUANTAP_NATIVE_EXPECT_EQ(peakDb, 0.0);
}

void testVolumeBumpLevelMatchesBypassEnergy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_level_db(nullptr, 4), 0.0);
    const double flat0[] = {0.0, 0.0, 0.0};
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_volume_bump_level_db(flat0, 3)) < 1e-9);
    const double flat6[] = {-6.0, -6.0, -6.0};
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_volume_bump_level_db(flat6, 3) + 6.0) < 1e-6);
    const double mixed[] = {0.0, -6.0};
    const double mixedLevel = quantap_dac_volume_bump_level_db(mixed, 2);
    QUANTAP_NATIVE_EXPECT(mixedLevel < -1.5);
    QUANTAP_NATIVE_EXPECT(mixedLevel > -2.5);
    const double louder[] = {6.0, 6.0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_peq_lowers_db(quantap_dac_volume_bump_level_db(louder, 2)), 0.0);
    const double skipped[] = {std::numeric_limits<double>::quiet_NaN(), -6.0};
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_volume_bump_level_db(skipped, 2) + 6.0) < 1e-6);

    QuantapToneSOSCoeff sos{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, 1000.0, 6.0, 1.0, kPCMRate48000, &sos), 1);
    double hz[257];
    double db[257];
    const int n = quantap_tone_magnitude_trace(
        0, 0, 0, kPCMRate48000, quantap_tone_from_db(-6.0), nullptr, 0, nullptr, nullptr, 0, &sos, 1,
        20.0, 20000.0, 256, hz, db, 257);
    QUANTAP_NATIVE_EXPECT(n > 8);
    double peak = db[0];
    for (int i = 1; i < n; ++i) {
        if (db[i] > peak) peak = db[i];
    }
    const double level = quantap_dac_volume_bump_level_db(db, n);
    QUANTAP_NATIVE_EXPECT(peak > -1.0);
    QUANTAP_NATIVE_EXPECT(level < -2.0);
    const double lowers = quantap_dac_volume_bump_peq_lowers_db(level);
    QUANTAP_NATIVE_EXPECT(lowers > 2.0);
    double bump = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(1, 1, 1, level, -40.0, 0.0, &bump), quantapDACVolumeBumpBumped);
    QUANTAP_NATIVE_EXPECT(std::fabs(bump - lowers) < 1e-9);
}

void testVolumeBumpAlignsWithFIRHold() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(0, 4096, 512), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, -8, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, 4096, 0), 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, 4096, -4), 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, 0, 512), 512);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, -8, 512), 512);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, 4096, 512), 4608);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, INT32_MAX, 8), INT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_frames(1, INT32_MAX - 4, 8), INT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_hold_delay_frames(8000, 4, 64), 8000 / 4 + 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_delay_ns(0, 4410, 512, kPCMRate44100), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_delay_ns(1, 4410, 512, 0.0), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_align_delay_ns(1, 4410, 512, -kPCMRate44100), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_align_delay_ns(1, 0, 0, kPCMRate44100), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_align_delay_ns(1, 4410, 0, kPCMRate44100), 100000000ull);
    const uint64_t withIO =
        quantap_dac_volume_bump_align_delay_ns(1, 4410, 512, kPCMRate44100);
    const double expectNs = (4410.0 + 512.0) / kPCMRate44100 * 1e9;
    QUANTAP_NATIVE_EXPECT_EQ(withIO, static_cast<uint64_t>(std::llround(expectNs)));
    QUANTAP_NATIVE_EXPECT(withIO > 100000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_align_delay_ns(1, INT32_MAX, 0, 1e-9), UINT64_MAX);

    const int saved = quantap_tap_hal_buffer_double_enabled();
    quantap_tap_hal_buffer_double_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_selected_io_frames(0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_selected_io_frames(-kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_selected_io_frames(std::numeric_limits<double>::quiet_NaN()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_bump_selected_io_frames(std::numeric_limits<double>::infinity()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_selected_io_frames(kPCMRate44100), 512);
    quantap_tap_hal_buffer_double_set(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_selected_io_frames(kPCMRate44100), 1024);
    const int doubled = quantap_dac_volume_bump_align_frames(
        1, 2000, quantap_dac_volume_bump_selected_io_frames(kPCMRate44100));
    quantap_tap_hal_buffer_double_set(0);
    const int single = quantap_dac_volume_bump_align_frames(
        1, 2000, quantap_dac_volume_bump_selected_io_frames(kPCMRate44100));
    QUANTAP_NATIVE_EXPECT_EQ(doubled - single, 512);
    quantap_tap_hal_buffer_double_set(saved);
}

void testToneDesignClassify() {
    struct Row {
        int shaping;
        int convolution;
        int graphic;
        int irCount;
        int sections;
        double trim;
        int bypass;
        const char* kind;
    };
    const Row rows[] = {
        {0, 1, 0, 2048, 3, 2.0, 1, "bypass"},
        {0, 0, 1, 2048, 0, 1.0, 1, "bypass"},
        {1, 1, 0, 0, 0, 1.0, 1, "bypass"},
        {1, 0, 1, 0, 0, 1.0, 1, "bypass"},
        {1, 1, 1, 0, 0, 1.0, 1, "bypass"},
        {1, 1, 0, 2048, 0, 1.0, 0, "convolution 2048"},
        {1, 1, 0, 512, 0, 1.0, 0, "convolution 512"},
        {1, 0, 1, 2048, 1, 1.0, 0, "graphic 2048"},
        {1, 0, 1, 128, 0, 1.0, 0, "graphic 128"},
        {1, 0, 0, 2048, 1, 1.0, 0, "sos 1"},
        {1, 0, 0, 0, 0, 1.0, 0, "bypass"},
        {1, 0, 0, 0, 0, 1.0 + 1e-12, 0, "trim"},
        {1, 0, 0, 0, 0, 1.0 + 0.5e-12, 0, "bypass"},
        {1, 0, 0, 0, 3, 1.0, 0, "sos 3"},
        {1, 0, 0, 0, 1, 1.0, 0, "sos 1"},
        {0, 0, 1, 128, 1, 1.0, 1, "bypass"},
        {0, 1, 0, 512, 0, 1.0, 1, "bypass"},
        {1, 0, 1, 0, 1, 1.0, 1, "bypass"},
        {1, 1, 0, 0, 3, 1.0, 1, "bypass"},
        {1, 0, 1, 64, 0, 1.0, 0, "graphic 64"},
        {1, 1, 1, 256, 0, 1.0, 0, "convolution 256"},
        {1, 0, 0, 0, 2, 1.0, 0, "sos 2"},
        {1, 0, 0, 0, 0, 0.5, 0, "trim"},
    };
    QuantapToneDesignClass got{};
    for (const Row& row : rows) {
        quantap_tone_design_classify(
            row.shaping, row.convolution, row.graphic, row.irCount, row.sections, row.trim, &got);
        QUANTAP_NATIVE_EXPECT_EQ(got.bypass, row.bypass);
        QUANTAP_NATIVE_EXPECT(std::strcmp(got.kind, row.kind) == 0);
    }
    quantap_tone_design_classify(1, 0, 0, 0, 1, 1.0, nullptr);
}

static int runDSPKernelBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testLimitCeilingClamp();
    testToneDesignClassify();
    testTapLengthClamp();
    testMakeAllStaging();
    testDesignMagnitudeDb();
    testDelayVisualPeakIndex();
    testDelayPaintMultiplierPrefersLive();
    testMagnitudeTraceGrid();
    testVolumeBumpLevelMatchesBypassEnergy();
    testVolumeBumpAlignsWithFIRHold();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(DSPKernelBridgePolicyTests) {
    if (runDSPKernelBridgePolicyTestsBase() != 0) return 1;
    if (sub_DSPLivePipelineAccessBridgePolicyTests::runDSPLivePipelineAccessBridgePolicyTests() != 0) return 1;
    return 0;
}
