#include "NativeTestAssert.hpp"
#include "QuantapTestHooks.h"
#include "DSPNativeQuantizerHelpers.hpp"
#include "DSPQuantizerInternal.hpp"
#include "DACDeadline.h"
#include <cmath>
#include <cstring>
#include <vector>
#include "DSPRestoreSession.h"
#include "DSPKernelBridge.h"
#include "DSPParameterPresentationBridge.h"
#include "DSPPersistedSettingsBridge.h"

namespace sub_0 {
namespace {

const char* kSilence24[] = {
    "000000010000000000feffff000000020000000000ffffff000000000000ffffff000000010000000000000000000000",
    "000000010000000000ffffff000000010000000000000000000000000000ffffff000000000000000000000000000000",
    "000000000000000000000000000000000000000000000000ffffff000000000000000000000000000000ffffff000000",
    "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
    "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
};

const char* kSilence32[] = {
    "000000000100000000000000feffffff000000000200000000000000ffffffff0000000000000000ffffffff0000000001000000000000000000000000000000",
    "000000000100000000000000ffffffff000000000100000000000000000000000000000000000000ffffffff0000000000000000000000000000000000000000",
    "0000000000000000000000000000000000000000000000000000000000000000ffffffff0000000000000000000000000000000000000000ffffffff00000000",
    "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
    "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
};

const char* kSignal24[] = {
    "000000010000000020feff1f0000e00200e0000060ffff5f",
    "000000010000000020ffff1f0000e00100e0000060000060",
    "0000000000000000200000200000e00000e0000060000060",
    "0000000000000000200000200000e00000e0000060000060",
    "0000000000000000200000200000e00000e0000060000060",
};

void testQuantizerConstants() {
    QUANTAP_NATIVE_EXPECT_DBL9(dsp_native_test::kScale24, 8388608.0);
    QUANTAP_NATIVE_EXPECT_DBL9(dsp_native_test::kScale32, 2147483648.0);
    QUANTAP_NATIVE_EXPECT_EQ((int)dsp_native_test::kQuantizerSeed, 0x12345678);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_dither_lcg_mul(), 1664525);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_dither_lcg_inc(), 1013904223);
}

void testSilenceAndSignalVectorsEveryMode() {
    const int modes[] = {
        quantapDitherModeHPTPDFShaped,
        quantapDitherModeHPTPDF,
        quantapDitherModeTPDF,
        quantapDitherModeRPDF,
        quantapDitherModeTruncate,
    };
    const std::vector<double> zeros(8, 0.0);
    const std::vector<double> signal = {0.0, 0.25, -0.25, 0.75};
    for (int i = 0; i < 5; ++i) {
        std::vector<uint8_t> narrow;
        std::vector<uint8_t> wide;
        float pL = 0;
        float pR = 0;
        dsp_native_test::packStereo(modes[i], false, zeros, zeros, narrow, &pL, &pR);
        dsp_native_test::expectPackedBytesEqual(narrow, dsp_native_test::bytesFromHex(kSilence24[i]));
        dsp_native_test::packStereo(modes[i], true, zeros, zeros, wide, &pL, &pR);
        dsp_native_test::expectPackedBytesEqual(wide, dsp_native_test::bytesFromHex(kSilence32[i]));
        dsp_native_test::packStereo(modes[i], false, signal, signal, narrow, &pL, &pR);
        dsp_native_test::expectPackedBytesEqual(narrow, dsp_native_test::bytesFromHex(kSignal24[i]));
        QUANTAP_NATIVE_EXPECT_FLOAT6(pL, 0.75f);
    }
}

void testGridWordsRoundTripTruncate() {
    const int32_t words24[] = {0, 1, -1, 4194304, 4194305, 6291456, 8388606, 8388607, -8388607, -8388608};
    std::vector<double> left;
    std::vector<double> right;
    for (int32_t n : words24) {
        left.push_back((double)n / dsp_native_test::kScale24);
        right.push_back((double)(-n == -8388608 ? 8388607 : -n) / dsp_native_test::kScale24);
    }
    std::vector<uint8_t> packed;
    float pL = 0;
    float pR = 0;
    dsp_native_test::packStereo(quantapDitherModeTruncate, false, left, right, packed, &pL, &pR);
    for (size_t i = 0; i < sizeof(words24) / sizeof(words24[0]); ++i) {
        dsp_native_test::assertStoredCode(packed.data(), (int)i, 0, words24[i], 24);
        const int32_t mirrored = words24[i] == -8388608 ? 8388607 : -words24[i];
        dsp_native_test::assertStoredCode(packed.data(), (int)i, 1, mirrored, 24);
    }
    QUANTAP_NATIVE_EXPECT_FLOAT6(pL, 1.0f);
}

void testNonPositiveFrameCountWritesNothing() {
    QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(dsp_native_test::kQuantizerSeed);
    quantap_dsp_quantizer_state_set_dither(q, quantapDitherModeHPTPDFShaped);
    uint8_t dest[16];
    std::memset(dest, 0xEE, sizeof(dest));
    const double samples[] = {0.25, -0.5};
    float peakL = 4.f;
    float peakR = 5.f;
    quantap_dsp_quantizer_state_pack_stereo24(q, samples, samples, 0, dest, &peakL, &peakR);
    for (size_t i = 0; i < sizeof(dest); ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(dest[i], 0xEE);
    }
    QUANTAP_NATIVE_EXPECT_EQ(peakL, 0.f);
    quantap_dsp_quantizer_state_destroy(q);
}

void testFastPackMatchesSampleBySampleOracleAcrossModesAndNonFinites() {
    constexpr int frames = 13; // odd count exercises both NEON pairs and scalar tail
    std::vector<double> left = {
        0.0, 0.125, -0.375, 0.9999999, -1.0, 1.25, -1.25,
        1.0 / 8388608.0, -3.0 / 8388608.0, 0.5, -0.5, 0.0012345, -0.0098765};
    std::vector<double> right = {
        -0.0, -0.25, 0.625, -0.875, 1.0, -1.5, 1.5,
        -7.0 / 8388608.0, 5.0 / 8388608.0, -0.125, 0.25, -0.004321, 0.007654};
    const QuantapDitherMode modes[] = {
        quantapDitherModeHPTPDFShaped,
        quantapDitherModeHPTPDF,
        quantapDitherModeTPDF,
        quantapDitherModeRPDF,
        quantapDitherModeTruncate,
    };
    for (int dirtyPass = 0; dirtyPass < 2; ++dirtyPass) {
        std::vector<double> lIn = left;
        std::vector<double> rIn = right;
        if (dirtyPass == 1) {
            lIn[2] = NAN;
            rIn[5] = INFINITY;
            lIn[11] = -INFINITY;
        }
        for (QuantapDitherMode mode : modes) {
            for (int layout = 0; layout < 3; ++layout) {
                const bool bits32 = layout == 2;
                const int bpf = layout == 0 ? 6 : 8;
                QuantapDSPQuantizerState* fast = quantap_dsp_quantizer_create(dsp_native_test::kQuantizerSeed);
                quantap_dsp_quantizer_state_set_dither(fast, mode);
                std::vector<uint8_t> got((size_t)frames * (size_t)bpf, 0);
                float pL = -1.f;
                float pR = -1.f;
                if (layout == 0) {
                    quantap_dsp_quantizer_state_pack_stereo24(
                        fast, lIn.data(), rIn.data(), frames, got.data(), dirtyPass == 0 ? &pL : nullptr, dirtyPass == 0 ? &pR : nullptr);
                } else if (layout == 1) {
                    packStereo24In32(fast, lIn.data(), rIn.data(), frames, got.data(), &pL, &pR);
                } else {
                    quantap_dsp_quantizer_state_pack_stereo32(
                        fast, lIn.data(), rIn.data(), frames, got.data(), &pL, &pR);
                }
                uint32_t rng = dsp_native_test::kQuantizerSeed;
                double prevL = 0.0;
                double prevR = 0.0;
                double errL = 0.0;
                double errR = 0.0;
                std::vector<uint8_t> exp((size_t)frames * (size_t)bpf, 0);
                for (int i = 0; i < frames; ++i) {
                    const double ol = std::isfinite(lIn[(size_t)i]) ? lIn[(size_t)i] : 0.0;
                    const double orv = std::isfinite(rIn[(size_t)i]) ? rIn[(size_t)i] : 0.0;
                    const int32_t wl = quantap_dsp_quantizer_quantize_sample(
                        &rng, &prevL, &errL, mode, ol, bits32 ? 1 : 0);
                    const int32_t wr = quantap_dsp_quantizer_quantize_sample(
                        &rng, &prevR, &errR, mode, orv, bits32 ? 1 : 0);
                    if (layout == 0) {
                        packInt24LE(wl, exp.data() + i * 6);
                        packInt24LE(wr, exp.data() + i * 6 + 3);
                    } else if (layout == 1) {
                        packInt32LE((int32_t)((uint32_t)wl << 8), exp.data() + i * 8);
                        packInt32LE((int32_t)((uint32_t)wr << 8), exp.data() + i * 8 + 4);
                    } else {
                        packInt32LE(wl, exp.data() + i * 8);
                        packInt32LE(wr, exp.data() + i * 8 + 4);
                    }
                }
                QUANTAP_NATIVE_EXPECT(got == exp);
                quantap_dsp_quantizer_state_destroy(fast);
            }
        }
    }
    // Verify 24-bit 6-byte NEON decode + scalar tail on odd frame count.
    std::vector<uint8_t> raw24((size_t)frames * 6, 0);
    for (int i = 0; i < frames; ++i) {
        packInt24LE((i - 6) * 65536, raw24.data() + i * 6);
        packInt24LE((6 - i) * 65536, raw24.data() + i * 6 + 3);
    }
    std::vector<float> dec((size_t)frames * 2, 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_shaped_pcm_decode(raw24.data(), frames, 24, dec.data()), frames);
    QUANTAP_NATIVE_EXPECT_FLOAT6(dec[0], -6.0f * 65536.0f / 8388608.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(dec[(frames - 1) * 2], 6.0f * 65536.0f / 8388608.0f);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPQuantizerGoldenPolicyTests) {
    testQuantizerConstants();
    testSilenceAndSignalVectorsEveryMode();
    testGridWordsRoundTripTruncate();
    testNonPositiveFrameCountWritesNothing();
    testFastPackMatchesSampleBySampleOracleAcrossModesAndNonFinites();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testNullIsNoop() {
    quantap_dsp_restore_decide(nullptr, nullptr);
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);
}

void testDSPOnArmsOversampledAndRestoresParameters() {
    QuantapDSPRestoreSamplePolicyIn in{};
    in.hasEnabled = 1;
    in.enabled = 1;
    in.usesLocalDAC = 1;
    in.hasUIDEnabled = 1;
    in.uidEnabled = 1;
    in.hasTaps = 1;
    in.taps = 1'000'000;
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.restoredParameters.isUpsamplingEnabledFlag, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.userChoseOff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeDSPOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.allowOversampled, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteTaps, 1);
    QUANTAP_NATIVE_EXPECT(plan.ditherPersistBuf[0] != '\0');
    QUANTAP_NATIVE_EXPECT(plan.convolvePersistBuf[0] != '\0');
}

void testDSPOffHealsUIDExceptPreviewOrMissingUID() {
    QuantapDSPRestoreSamplePolicyIn in{};
    in.hasEnabled = 1;
    in.enabled = 0;
    in.usesLocalDAC = 1;
    in.hasUIDEnabled = 1;
    in.uidEnabled = 1;
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.userChoseOff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.pipeDSPOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.allowOversampled, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 1);

    in.isPreview = 1;
    quantap_dsp_restore_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.isPreview, 1);

    in.isPreview = 0;
    in.hasUIDEnabled = 0;
    in.uidEnabled = 0;
    quantap_dsp_restore_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.healPersist, 0);
}

void testRewriteFlagsNullsAreSafe() {
    quantap_dsp_restore_rewrite_flags_fill(
        nullptr, 1, 1, 1, 1, "x", "y", 1, 1, 1, 0.1, nullptr);
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_rewrite_flags_fill(
        nullptr, 1, 1, 1, 1, "x", "y", 1, 1, 1, 0.1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteDither, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteTaps, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteMode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteConvolve, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteSolo, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteCeiling, 0);
}

void testRewriteFlagsMissingStoredRewritesExceptMode() {
    QuantapDSPPersistedParameters parameters{};
    quantap_dsp_persisted_settings_restore(
        1, 1, 0, 0, 0, 0, nullptr, nullptr, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr,
        &parameters);
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_rewrite_flags_fill(
        &parameters, 0, 0, 0, 0, nullptr, nullptr, 0, 0, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteDither, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteTaps, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteMode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteConvolve, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteSolo, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteCeiling, 1);
}

void testRewriteFlagsMatchingStoredClearsAndMismatchSets() {
    QuantapDSPPersistedParameters parameters{};
    quantap_dsp_persisted_settings_restore(
        1, 1, 1, quantapDSPMultiplierModeAuto, 0, 0, nullptr, nullptr, 0, 0, 1, 0, nullptr,
        nullptr, nullptr, nullptr, &parameters);
    QuantapDSPParameterPresentation ditherPaint{};
    quantap_dsp_dither_presentation(quantapDSPDitherHPTPDFShaped, &ditherPaint);
    QuantapDSPParameterPresentation convolvePaint{};
    quantap_dsp_convolve_presentation(parameters.convolveValue, &convolvePaint);
    const double ceiling = quantap_dsp_limit_ceiling_db(quantapDSPLimitCeilingStandard);
    QuantapDSPRestorePlanOut plan{};
    quantap_dsp_restore_rewrite_flags_fill(
        &parameters,
        1,
        parameters.upsampleFilterLengthValue,
        1,
        quantapDSPMultiplierModeAuto,
        ditherPaint.persistBuf,
        convolvePaint.persistBuf,
        1,
        parameters.dspSoloDeltaFlag,
        1,
        ceiling,
        &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteDither, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteTaps, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteMode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteConvolve, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteSolo, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteCeiling, 0);

    const double offCeiling = ceiling - 0.023;
    quantap_dsp_restore_rewrite_flags_fill(
        &parameters, 1, parameters.upsampleFilterLengthValue + 1, 1, 99, "otherDither", "otherConv", 1, 1, 1,
        offCeiling, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteTaps, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteMode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteDither, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteConvolve, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rewriteCeiling, 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPRestoreSessionPolicyTests) {
    testNullIsNoop();
    testDSPOnArmsOversampledAndRestoresParameters();
    testDSPOffHealsUIDExceptPreviewOrMissingUID();
    testRewriteFlagsNullsAreSafe();
    testRewriteFlagsMissingStoredRewritesExceptMode();
    testRewriteFlagsMatchingStoredClearsAndMismatchSets();
}

} // namespace sub_1
