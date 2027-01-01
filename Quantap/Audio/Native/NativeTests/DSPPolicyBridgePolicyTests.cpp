#include "NativeTestAssert.hpp"
#include "DSPAttachCatalogBridge.h"
#include "DSPPolicyBridge.h"
#include "DSPPersistedSettingsBridge.h"
#include "DSPParameterPresentationBridge.h"
#include "DSPKernelBridge.h"
#include "DSPToneCurveBridge.h"
#include "UpsamplerDSP.h"
#include <cmath>
#include <cstring>
#include <vector>
#include "QuantapHannWindow.hpp"
#include "UpsamplerDSPDesignInternal.hpp"

namespace {

void testPointless() {
    const int allowed[] = {2, 4, 8, 16};
    const double rates48[] = {kPCMRate44100, kPCMRate48000};
    const int depths24[] = {16, 24};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 0, 0, 0, kPCMRate44100, allowed, 4, rates48, 2, nullptr, nullptr, 0,
            depths24, 2),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            1, 0, 0, 0, kPCMRate44100, allowed, 4, rates48, 2, nullptr, nullptr, 0,
            depths24, 2),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 0, 0, 1, kPCMRate44100, allowed, 4, rates48, 2, nullptr, nullptr, 0,
            depths24, 2),
        1);

    const double rates192[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 0, 0, 0, kPCMRate44100, allowed, 4, rates192, 6, nullptr, nullptr, 0,
            depths24, 2),
        0);

    const int depths16[] = {16};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 0, 0, 0, kPCMRate44100, allowed, 4, rates192, 6, nullptr, nullptr, 0,
            depths16, 1),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_pointless(
            0, 1, 1, 0, kPCMRate44100, allowed, 4, nullptr, 0, nullptr, nullptr, 0,
            depths16, 1),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_accepts24_any(1, 0, nullptr, 0, nullptr, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_accepts24_any(0, 1, nullptr, 0, nullptr, 0), 0);
}

void testRenderAndCompatible() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_uses_dual_interpolators(quantapDSPPhaseHybridBands), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_uses_dual_interpolators(quantapDSPPhaseMinimum), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_uses_passband(quantapDSPPhaseMinimum), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_uses_passband(quantapDSPPhaseGaussian), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_applies_spectral_mix(
            quantapDSPConvolveSpectralMix, quantapDSPPhaseHybridTransient),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_spectral_mix(quantapDSPConvolveSpectralMix, quantapDSPPhaseMinimum), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_halfband(quantapDSPConvolveHalfband, quantapDSPPhaseMinimum, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_halfband(quantapDSPConvolveHalfband, quantapDSPPhaseHybridBands, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_halfband(quantapDSPConvolveHalfband, quantapDSPPhaseMinimum, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_applies_bandwidth_mix(quantapDSPConvolveBandwidthMix, quantapDSPPhaseMinimum, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_shows_solo_delta(quantapDSPConvolvePolyphase, quantapDSPPhaseHybridBands, 4), 1);

    QuantapDSPRenderMode mode;
    quantap_dsp_render_mode(
        quantapDSPPhaseHybridTransient, quantapDSPConvolveSpectralMix, 4, &mode);
    QUANTAP_NATIVE_EXPECT_EQ(mode.mode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(mode.phaseTransient, 1);
    QUANTAP_NATIVE_EXPECT_EQ(mode.spectralMix, 1);

    quantap_dsp_render_mode(
        quantapDSPPhaseMinimum, quantapDSPConvolveBandwidthMix, 4, &mode);
    QUANTAP_NATIVE_EXPECT_EQ(mode.mode, 2);

    quantap_dsp_render_mode(
        quantapDSPPhaseMinimum, quantapDSPConvolveHalfband, 4, &mode);
    QUANTAP_NATIVE_EXPECT_EQ(mode.mode, 3);

    quantap_dsp_render_mode(
        quantapDSPPhaseMinimum, quantapDSPConvolvePolyphase, 4, &mode);
    QUANTAP_NATIVE_EXPECT_EQ(mode.mode, 0);

    int out[4] = {};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_allowed_convolves(quantapDSPPhaseHybridBands, out, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], quantapDSPConvolvePolyphase);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_allowed_convolves(quantapDSPPhaseHybridTransient, out, 4), 2);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], quantapDSPConvolveSpectralMix);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_allowed_convolves(quantapDSPPhaseMinimum, out, 4), 3);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], quantapDSPConvolveBandwidthMix);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_clamp_convolve(
            quantapDSPConvolveHalfband, quantapDSPPhaseHybridBands),
        quantapDSPConvolvePolyphase);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_applies(quantapDSPConvolvePolyphase, quantapDSPPhaseMinimum, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_applies(quantapDSPConvolveHalfband, quantapDSPPhaseMinimum, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_passband_applies(quantapDSPPhaseMinimum, quantapDSPConvolveHalfband, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_passband_applies(quantapDSPPhaseMinimum, quantapDSPConvolveBandwidthMix, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_phase_math_applies(quantapDSPPhaseIntermediate, quantapDSPConvolvePolyphase, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_clamp_solo_delta(1, quantapDSPPhaseHybridBands, quantapDSPConvolvePolyphase, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_clamp_solo_delta(1, quantapDSPPhaseMinimum, quantapDSPConvolvePolyphase, 4), 0);

    quantap_dsp_compatible_snapshot(quantapDSPPhaseLinear, quantapDSPConvolvePolyphase, 4, 1, nullptr);
    const int phases[] = {
        quantapDSPPhaseLinear,
        quantapDSPPhaseMinimum,
        quantapDSPPhaseIntermediate,
        quantapDSPPhaseGaussian,
        quantapDSPPhaseHybridBands,
        quantapDSPPhaseHybridTransient,
    };
    const int convolves[] = {
        quantapDSPConvolvePolyphase,
        quantapDSPConvolveHalfband,
        quantapDSPConvolveBandwidthMix,
        quantapDSPConvolveSpectralMix,
    };
    for (int phase : phases) {
        for (int convolve : convolves) {
            for (int mult : {1, 2, 4, 16}) {
                for (int solo : {0, 1}) {
                    QuantapDSPCompatibleSnapshot snap{};
                    quantap_dsp_compatible_snapshot(phase, convolve, mult, solo, &snap);
                    int codes[4] = {};
                    const int n = quantap_dsp_allowed_convolves(phase, codes, 4);
                    QUANTAP_NATIVE_EXPECT_EQ(snap.allowedConvolveCount, n);
                    for (int i = 0; i < n; ++i) {
                        QUANTAP_NATIVE_EXPECT_EQ(snap.allowedConvolves[i], codes[i]);
                    }
                    QUANTAP_NATIVE_EXPECT_EQ(snap.allowsConvolve, quantap_dsp_allows_convolve(convolve, phase));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.clampedConvolve, quantap_dsp_clamp_convolve(convolve, phase));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.usesDualInterpolators, quantap_dsp_uses_dual_interpolators(phase));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.usesPassband, quantap_dsp_uses_passband(phase));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.appliesSpectralMix, quantap_dsp_applies_spectral_mix(convolve, phase));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.appliesHalfband, quantap_dsp_applies_halfband(convolve, phase, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.appliesBandwidthMix, quantap_dsp_applies_bandwidth_mix(convolve, phase, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.showsSoloDelta, quantap_dsp_shows_solo_delta(convolve, phase, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.kernelApplies, quantap_dsp_kernel_applies(convolve, phase, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.passbandApplies, quantap_dsp_passband_applies(phase, convolve, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.prototypeApplies, quantap_dsp_prototype_applies(phase, convolve, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.phaseMathApplies, quantap_dsp_phase_math_applies(phase, convolve, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.splitApplies, quantap_dsp_split_applies(phase, convolve, mult));
                    QUANTAP_NATIVE_EXPECT_EQ(snap.clampedSoloDelta, quantap_dsp_clamp_solo_delta(solo, phase, convolve, mult));
                }
            }
        }
    }
}

void testOPRAAndKernelCache() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("peak_dip"), quantapDSPTonePeak);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("low_shelf"), quantapDSPToneLowShelf);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("high_shelf"), quantapDSPToneHighShelf);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("high_pass"), quantapDSPToneLowCut);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("low_pass"), quantapDSPToneHighCut);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("band_pass"), quantapDSPToneBandPass);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("band_stop"), quantapDSPToneBandStop);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind("mystery"), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind(nullptr), -1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_slope_legal(12), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_slope_legal(7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_max_band_count(), 256);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_default_slot_count(), 10);
    QuantapDSPParameterPresentation slope{};
    quantap_dsp_tone_kind_presentation(quantapDSPToneLowCut, &slope);
    QUANTAP_NATIVE_EXPECT_EQ(slope.usesSlope, 1);
    quantap_dsp_tone_kind_presentation(quantapDSPTonePeak, &slope);
    QUANTAP_NATIVE_EXPECT_EQ(slope.usesSlope, 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_cache_cap(), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_cache_put_evict(7, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_cache_put_evict(8, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_cache_put_evict(8, 1), 0);
}

void testKernelFill() {
    const int n = 31;
    const int multiplier = 2;
    std::vector<double> hann(static_cast<size_t>(n));
    std::vector<double> filled(static_cast<size_t>(n));
    quantap_dsp_make_hann_sinc(hann.data(), n, multiplier, 1.0 / multiplier);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_kernel_fill(filled.data(), n, multiplier, quantapDSPPhaseLinear, 0, 0, 0, 0), n);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(filled[static_cast<size_t>(i)], hann[static_cast<size_t>(i)], 1e-12);
    }
    std::vector<double> again(static_cast<size_t>(n));
    quantap_dsp_kernel_fill(again.data(), n, multiplier, quantapDSPPhaseLinear, 0, 0, 0, 0);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(again[static_cast<size_t>(i)], filled[static_cast<size_t>(i)], 1e-12);
    }

    std::vector<double> apodizing(static_cast<size_t>(n));
    std::vector<double> apodizingOtherArgs(static_cast<size_t>(n));
    quantap_dsp_kernel_fill(
        apodizing.data(), n, multiplier, quantapDSPPhaseApodizing, 2, 1, 1, 0);
    quantap_dsp_kernel_fill(
        apodizingOtherArgs.data(), n, multiplier, quantapDSPPhaseApodizing, 0, 0, 0, 1);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
            apodizing[static_cast<size_t>(i)], apodizingOtherArgs[static_cast<size_t>(i)], 1e-12);
    }

    std::vector<double> minimum(static_cast<size_t>(n));
    std::vector<double> maximum(static_cast<size_t>(n));
    quantap_dsp_kernel_fill(
        minimum.data(), n, multiplier, quantapDSPPhaseMinimum, 0, 0, 0, 0);
    quantap_dsp_kernel_fill(
        maximum.data(), n, multiplier, quantapDSPPhaseMaximum, 0, 0, 0, 0);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
            minimum[static_cast<size_t>(i)], maximum[static_cast<size_t>(n - 1 - i)], 1e-12);
    }

    std::vector<double> gaussianBrick(static_cast<size_t>(n));
    std::vector<double> gaussianSox(static_cast<size_t>(n));
    quantap_dsp_kernel_fill(
        gaussianBrick.data(), n, multiplier, quantapDSPPhaseGaussian, 0, 0, 0, 0);
    quantap_dsp_kernel_fill(
        gaussianSox.data(), n, multiplier, quantapDSPPhaseGaussian, 2, 1, 2, 1);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(
            gaussianBrick[static_cast<size_t>(i)], gaussianSox[static_cast<size_t>(i)], 1e-12);
    }

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_kernel_fill(nullptr, n, multiplier, 0, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_kernel_fill(filled.data(), 2, multiplier, 0, 0, 0, 0, 0), 0);
}

void testPersistedSettingsRestore() {
    QuantapDSPPersistedParameters parameters{};
    quantap_dsp_persisted_settings_restore(
        0, 0, 0, 0, 0, 0, nullptr, nullptr, 0, 0, 0, 0,
        nullptr, nullptr, nullptr, nullptr, &parameters);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.isUpsamplingEnabledFlag, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.upsampleMultiplierModeValue, quantapDSPMultiplierModeAuto);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.upsampleFilterLengthValue, quantap_dsp_sinc_tap_length_default());
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspPhaseValue, quantapDSPPhaseHybridTransient);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspPassbandValue, quantapDSPPassbandBrickWall);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspAllowImagingFlag, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspDitherValue, quantapDSPDitherHPTPDFShaped);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.prototypeValue, quantapDSPPrototypeKaiser);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.phaseMathValue, quantapDSPPhaseMathSoxLerp);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.hybridSplitValue, quantapDSPHybridSplitHPSS);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.convolveValue, quantapDSPConvolveSpectralMix);
    quantap_dsp_persisted_settings_restore(
        1, 1, 1, 99, 1, 16384, "nope", nullptr, 1, 1, 0, 0,
        nullptr, nullptr, nullptr, nullptr, &parameters);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.isUpsamplingEnabledFlag, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.upsampleMultiplierModeValue, quantapDSPMultiplierModeAuto);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.upsampleFilterLengthValue, 16384);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspPhaseValue, quantapDSPPhaseHybridTransient);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.dspAllowImagingFlag, 1);
    quantap_dsp_persisted_settings_restore(
        1, 1, 1, 1, 1, 16384, nullptr, nullptr, 1, 1, 0, 0,
        nullptr, nullptr, nullptr, nullptr, &parameters);
    QUANTAP_NATIVE_EXPECT_EQ(parameters.upsampleMultiplierModeValue, quantapDSPMultiplierModeTimes1);
}

} // namespace

void testColdLaunch() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_cold_should_reconfigure_after_reconcile(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_cold_should_reconfigure_after_reconcile(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_cold_should_reconfigure_after_reconcile(0, 1), 0);
}

void testHannWeightMatchesOpenCode() {
    using quantap::dsp::hannWeight;
    const double denom = 16.0;
    for (int i = 0; i <= 16; ++i) {
        const double idx = static_cast<double>(i);
        const double openM = 0.5 * (1.0 - std::cos(2.0 * M_PI * idx / denom));
        const double openK = 0.5 * (1.0 - std::cos(2.0 * kDSPPi * idx / denom));
        QUANTAP_NATIVE_EXPECT_EQ(hannWeight(idx, denom, M_PI), openM);
        QUANTAP_NATIVE_EXPECT_EQ(hannWeight(idx, denom, kDSPPi), openK);
    }
    QUANTAP_NATIVE_EXPECT_EQ(hannWeight(0.0, 0.0, M_PI), 1.0);
}

void testMustAdoptTapClock() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 88200.0, 44100.0, 4, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 96000.0, 44100.0, 4, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 44100.0, 0.0, 0, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 44100.0, 44100.0, 0, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 88200.0, 88200.0, 2, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(0, 88200.0, 44100.0, 4, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_loop_attach_must_adopt_tap_clock(1, 8000.0, 0.0, 0, 4), 0);
}

QUANTAP_NATIVE_TEST_VOID(DSPPolicyBridgePolicyTests) {
    testPointless();
    testRenderAndCompatible();
    testOPRAAndKernelCache();
    testKernelFill();
    testColdLaunch();
    testPersistedSettingsRestore();
    testHannWeightMatchesOpenCode();
    testMustAdoptTapClock();
}
