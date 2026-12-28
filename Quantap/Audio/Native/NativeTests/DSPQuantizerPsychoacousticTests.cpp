#include "DSPQuantizer.h"
#include "DSPQuantizerInternal.hpp"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

void testPsychoacoustic16Bit4410048000IsFiniteAndQuietInBand() {
    for (double rate : {kPCMRate44100, kPCMRate48000}) {
        QuantapDSPQuantizerState* qPsycho = quantap_dsp_quantizer_create(0x12345678u);
        QuantapDSPQuantizerState* qTPDF = quantap_dsp_quantizer_create(0x12345678u);
        quantap_dsp_quantizer_state_set_dither(qPsycho, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_format(qPsycho, 16, rate);
        quantap_dsp_quantizer_state_set_dither(qTPDF, quantapDitherModeTPDF);
        quantap_dsp_quantizer_state_set_format(qTPDF, 16, rate);

        // Quiet 1 kHz sine (-70 dBFS) + 3rd-order low-pass probe of error in audible low band.
        constexpr int kFrames = 2048;
        double errPowerPsycho = 0.0;
        double errPowerTPDF = 0.0;
        double lpPsycho[3] = {};
        double lpTPDF[3] = {};
        for (int i = 0; i < kFrames; ++i) {
            const double x = 0.0003 * std::sin(2.0 * 3.14159265358979323846 * 1000.0 * i / rate);
            const int16_t sP = quantap_dsp_quantizer_state_quantize16(qPsycho, x, 0);
            const int16_t sT = quantap_dsp_quantizer_state_quantize16(qTPDF, x, 0);
            const double eP = (static_cast<double>(sP) / 32768.0) - x;
            const double eT = (static_cast<double>(sT) / 32768.0) - x;
            lpPsycho[0] = 0.85 * lpPsycho[0] + 0.15 * eP;
            lpPsycho[1] = 0.85 * lpPsycho[1] + 0.15 * lpPsycho[0];
            lpPsycho[2] = 0.85 * lpPsycho[2] + 0.15 * lpPsycho[1];
            lpTPDF[0] = 0.85 * lpTPDF[0] + 0.15 * eT;
            lpTPDF[1] = 0.85 * lpTPDF[1] + 0.15 * lpTPDF[0];
            lpTPDF[2] = 0.85 * lpTPDF[2] + 0.15 * lpTPDF[1];
            if (i >= 256) {
                errPowerPsycho += lpPsycho[2] * lpPsycho[2];
                errPowerTPDF += lpTPDF[2] * lpTPDF[2];
            }
        }
        QUANTAP_NATIVE_EXPECT(errPowerPsycho < errPowerTPDF * 0.25);

        // Full-scale and non-finite inputs never poison state.
        for (double bad : {1.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
            (void)quantap_dsp_quantizer_state_quantize16(qPsycho, bad, 0);
        }
        const int16_t afterBad = quantap_dsp_quantizer_state_quantize16(qPsycho, 0.25, 0);
        QUANTAP_NATIVE_EXPECT(afterBad > 4000 && afterBad < 12000);

        quantap_dsp_quantizer_state_destroy(qPsycho);
        quantap_dsp_quantizer_state_destroy(qTPDF);
    }
}

void testSafetyGateFallsBackBitIdenticallyToHPTPDFShaped() {
    struct GateCase {
        int bits;
        double rate;
    };
    const GateCase kFallbackCases[] = {
        {24, kPCMRate48000},
        {32, kPCMRate48000},
        {16, kPCMRate96000 + 1.0},
        {16, kPCMRate768000},
    };
    constexpr int kFrames = 64;
    std::vector<double> left(kFrames, 0.0);
    std::vector<double> right(kFrames, 0.0);
    for (int i = 0; i < kFrames; ++i) {
        left[static_cast<size_t>(i)] = 0.25 * std::sin(0.1 * i);
        right[static_cast<size_t>(i)] = -0.25 * std::cos(0.1 * i);
    }

    for (const auto& c : kFallbackCases) {
        QuantapDSPQuantizerState* qPsycho = quantap_dsp_quantizer_create(0x5EEDA11Du);
        QuantapDSPQuantizerState* qHP = quantap_dsp_quantizer_create(0x5EEDA11Du);
        quantap_dsp_quantizer_state_set_dither(qPsycho, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_format(qPsycho, c.bits, c.rate);
        quantap_dsp_quantizer_state_set_dither(qHP, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_format(qHP, c.bits, c.rate);

        if (c.bits <= 16) {
            for (int i = 0; i < kFrames; ++i) {
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_dsp_quantizer_state_quantize16(qPsycho, left[static_cast<size_t>(i)], 0),
                    quantap_dsp_quantizer_state_quantize16(qHP, left[static_cast<size_t>(i)], 0));
            }
        } else if (c.bits == 24) {
            std::vector<uint8_t> outA(kFrames * 6, 0);
            std::vector<uint8_t> outB(kFrames * 6, 0);
            float pL = 0, pR = 0;
            quantap_dsp_quantizer_state_pack_stereo24(qPsycho, left.data(), right.data(), kFrames, outA.data(), &pL, &pR);
            quantap_dsp_quantizer_state_pack_stereo24(qHP, left.data(), right.data(), kFrames, outB.data(), &pL, &pR);
            QUANTAP_NATIVE_EXPECT(std::memcmp(outA.data(), outB.data(), outA.size()) == 0);
        } else {
            std::vector<uint8_t> outA(kFrames * 8, 0);
            std::vector<uint8_t> outB(kFrames * 8, 0);
            float pL = 0, pR = 0;
            quantap_dsp_quantizer_state_pack_stereo32(qPsycho, left.data(), right.data(), kFrames, outA.data(), &pL, &pR);
            quantap_dsp_quantizer_state_pack_stereo32(qHP, left.data(), right.data(), kFrames, outB.data(), &pL, &pR);
            QUANTAP_NATIVE_EXPECT(std::memcmp(outA.data(), outB.data(), outA.size()) == 0);
        }
        quantap_dsp_quantizer_state_destroy(qPsycho);
        quantap_dsp_quantizer_state_destroy(qHP);
    }
}

void testPackStereo16MatchesScalarAllModesAndContainers() {
    constexpr int kFrames = 11;
    std::vector<double> left(kFrames, 0.0);
    std::vector<double> right(kFrames, 0.0);
    for (int i = 0; i < kFrames; ++i) {
        left[static_cast<size_t>(i)] = 0.4 * std::sin(0.37 * i + 0.1);
        right[static_cast<size_t>(i)] = -0.35 * std::cos(0.29 * i + 0.2);
    }
    const QuantapDitherMode kModes[] = {
        quantapDitherModeTruncate,
        quantapDitherModeRPDF,
        quantapDitherModeTPDF,
        quantapDitherModeHPTPDF,
        quantapDitherModeHPTPDFShaped,
        quantapDitherModePsychoacoustic,
    };
    for (const QuantapDitherMode mode : kModes) {
        for (const bool pack32 : {false, true}) {
            QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0x5EEDA11Du);
            QuantapDSPQuantizerState* qRef = quantap_dsp_quantizer_create(0x5EEDA11Du);
            quantap_dsp_quantizer_state_set_dither(qVec, mode);
            quantap_dsp_quantizer_state_set_format(qVec, 16, 48000.0);
            quantap_dsp_quantizer_state_set_dither(qRef, mode);
            quantap_dsp_quantizer_state_set_format(qRef, 16, 48000.0);

            const size_t stride = pack32 ? 8u : 6u;
            std::vector<uint8_t> vecOut(static_cast<size_t>(kFrames) * stride, 0);
            std::vector<uint8_t> refOut(static_cast<size_t>(kFrames) * stride, 0);
            float pL = 0, pR = 0;
            packStereo16(qVec, left.data(), right.data(), kFrames, pack32, vecOut.data(), &pL, &pR);

            for (int i = 0; i < kFrames; ++i) {
                const int16_t sL = quantap_dsp_quantizer_state_quantize16(qRef, left[static_cast<size_t>(i)], 0);
                const int16_t sR = quantap_dsp_quantizer_state_quantize16(qRef, right[static_cast<size_t>(i)], 1);
                uint8_t* dst = refOut.data() + static_cast<size_t>(i) * stride;
                if (pack32) {
                    quantap::pcm::storeBytes(dst, static_cast<int32_t>(sL) << 16, 4);
                    quantap::pcm::storeBytes(dst + 4, static_cast<int32_t>(sR) << 16, 4);
                } else {
                    quantap::pcm::storeBytes(dst, static_cast<int32_t>(sL) << 8, 3);
                    quantap::pcm::storeBytes(dst + 3, static_cast<int32_t>(sR) << 8, 3);
                }
            }
            QUANTAP_NATIVE_EXPECT(std::memcmp(vecOut.data(), refOut.data(), vecOut.size()) == 0);
            quantap_dsp_quantizer_state_destroy(qVec);
            quantap_dsp_quantizer_state_destroy(qRef);
        }
    }
}

} // namespace

void testBadSampleRateKeepsPreviousFormat() {
    const double bad[] = {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity()};
    for (double rate : kPCMRates) {
        QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(0x12345678u);
        QUANTAP_NATIVE_EXPECT(q != nullptr);
        if (q == nullptr) return;
        quantap_dsp_quantizer_state_set_format(q, 16, rate);
        QUANTAP_NATIVE_EXPECT_NEAR(q->sampleRate, rate);
        for (double miss : bad) {
            quantap_dsp_quantizer_state_set_format(q, 24, miss);
            QUANTAP_NATIVE_EXPECT_NEAR(q->sampleRate, rate);
            QUANTAP_NATIVE_EXPECT_EQ(q->outputBits, 24);
        }
        quantap_dsp_quantizer_state_destroy(q);
    }
}

void testUltrasonic96kShaperFormatResetAndStability() {
    constexpr int kFrames = 256;
    std::vector<double> left(kFrames, 0.0);
    std::vector<double> right(kFrames, 0.0);
    for (int i = 0; i < kFrames; ++i) {
        left[static_cast<size_t>(i)] = 0.25 * std::sin(2.0 * M_PI * 1000.0 * static_cast<double>(i) / 96000.0);
        right[static_cast<size_t>(i)] = 0.25 * std::cos(2.0 * M_PI * 2000.0 * static_cast<double>(i) / 96000.0);
    }

    // 88.2 / 96 kHz 16-bit 3rd-order ultrasonic shaper: NEON packStereo16 matches scalar bit-for-bit.
    for (double rate : {88200.0, 96000.0}) {
        QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0xCAFEBABEu);
        QuantapDSPQuantizerState* qRef = quantap_dsp_quantizer_create(0xCAFEBABEu);
        QUANTAP_NATIVE_EXPECT(qVec != nullptr && qRef != nullptr);
        if (qVec == nullptr || qRef == nullptr) return;
        quantap_dsp_quantizer_state_set_dither(qVec, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_dither(qRef, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_format(qVec, 16, rate);
        quantap_dsp_quantizer_state_set_format(qRef, 16, rate);

        std::vector<uint8_t> vecOut(static_cast<size_t>(kFrames) * 8u, 0);
        std::vector<uint8_t> refOut(static_cast<size_t>(kFrames) * 8u, 0);
        float pL = 0, pR = 0;
        packStereo16(qVec, left.data(), right.data(), kFrames, true, vecOut.data(), &pL, &pR);
        for (int i = 0; i < kFrames; ++i) {
            const int16_t sL = quantap_dsp_quantizer_state_quantize16(qRef, left[static_cast<size_t>(i)], 0);
            const int16_t sR = quantap_dsp_quantizer_state_quantize16(qRef, right[static_cast<size_t>(i)], 1);
            uint8_t* dst = refOut.data() + static_cast<size_t>(i) * 8u;
            quantap::pcm::storeBytes(dst, static_cast<int32_t>(sL) << 16, 4);
            quantap::pcm::storeBytes(dst + 4, static_cast<int32_t>(sR) << 16, 4);
        }
        QUANTAP_NATIVE_EXPECT(std::memcmp(vecOut.data(), refOut.data(), vecOut.size()) == 0);
        quantap_dsp_quantizer_state_destroy(qVec);
        quantap_dsp_quantizer_state_destroy(qRef);
    }

    // Regime transition (48 kHz -> 96 kHz) clears psychoErrL/R so stale 9th-order state cannot leak.
    QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(0x13579BDFu);
    QUANTAP_NATIVE_EXPECT(q != nullptr);
    if (q == nullptr) return;
    quantap_dsp_quantizer_state_set_dither(q, quantapDitherModePsychoacoustic);
    quantap_dsp_quantizer_state_set_format(q, 16, 48000.0);
    for (int i = 0; i < 64; ++i) {
        (void)quantap_dsp_quantizer_state_quantize16(q, 0.999, 0);
        (void)quantap_dsp_quantizer_state_quantize16(q, -0.999, 1);
    }
    quantap_dsp_quantizer_state_set_format(q, 16, 96000.0);
    for (int i = 0; i < 9; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR(q->psychoErrL[i], 0.0);
        QUANTAP_NATIVE_EXPECT_NEAR(q->psychoErrR[i], 0.0);
    }

    // 9th-order stability under sustained near-0 dBFS and clipped input.
    quantap_dsp_quantizer_state_set_format(q, 16, 48000.0);
    for (int i = 0; i < 2048; ++i) {
        const double x = (i & 1) == 0 ? 1.5 : -1.5;
        (void)quantap_dsp_quantizer_state_quantize16(q, x, 0);
    }
    for (int i = 0; i < 9; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(q->psychoErrL[i]));
        QUANTAP_NATIVE_EXPECT(std::abs(q->psychoErrL[i]) < 4.0);
    }
    quantap_dsp_quantizer_state_destroy(q);
}

void test48kWannamakerDistinctAndMatchesNEON() {
    constexpr int kFrames = 256;
    std::vector<double> left(kFrames, 0.0);
    std::vector<double> right(kFrames, 0.0);
    for (int i = 0; i < kFrames; ++i) {
        left[static_cast<size_t>(i)] = 0.25 * std::sin(2.0 * M_PI * 1000.0 * static_cast<double>(i) / 48000.0);
        right[static_cast<size_t>(i)] = 0.25 * std::cos(2.0 * M_PI * 1000.0 * static_cast<double>(i) / 48000.0);
    }

    // 48 kHz NEON packStereo16 matches scalar quantize16 bit-for-bit.
    QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0xA1B2C3D4u);
    QuantapDSPQuantizerState* qRef = quantap_dsp_quantizer_create(0xA1B2C3D4u);
    QuantapDSPQuantizerState* q44 = quantap_dsp_quantizer_create(0xA1B2C3D4u);
    QUANTAP_NATIVE_EXPECT(qVec != nullptr && qRef != nullptr && q44 != nullptr);
    if (qVec == nullptr || qRef == nullptr || q44 == nullptr) return;
    quantap_dsp_quantizer_state_set_dither(qVec, quantapDitherModePsychoacoustic);
    quantap_dsp_quantizer_state_set_dither(qRef, quantapDitherModePsychoacoustic);
    quantap_dsp_quantizer_state_set_dither(q44, quantapDitherModePsychoacoustic);
    quantap_dsp_quantizer_state_set_format(qVec, 16, 48000.0);
    quantap_dsp_quantizer_state_set_format(qRef, 16, 48000.0);
    quantap_dsp_quantizer_state_set_format(q44, 16, 44100.0);

    std::vector<uint8_t> vecOut(static_cast<size_t>(kFrames) * 8u, 0);
    std::vector<uint8_t> refOut(static_cast<size_t>(kFrames) * 8u, 0);
    std::vector<uint8_t> out44(static_cast<size_t>(kFrames) * 8u, 0);
    float pL = 0, pR = 0;
    packStereo16(qVec, left.data(), right.data(), kFrames, true, vecOut.data(), &pL, &pR);
    packStereo16(q44, left.data(), right.data(), kFrames, true, out44.data(), &pL, &pR);
    for (int i = 0; i < kFrames; ++i) {
        const int16_t sL = quantap_dsp_quantizer_state_quantize16(qRef, left[static_cast<size_t>(i)], 0);
        const int16_t sR = quantap_dsp_quantizer_state_quantize16(qRef, right[static_cast<size_t>(i)], 1);
        uint8_t* dst = refOut.data() + static_cast<size_t>(i) * 8u;
        quantap::pcm::storeBytes(dst, static_cast<int32_t>(sL) << 16, 4);
        quantap::pcm::storeBytes(dst + 4, static_cast<int32_t>(sR) << 16, 4);
    }
    QUANTAP_NATIVE_EXPECT(std::memcmp(vecOut.data(), refOut.data(), vecOut.size()) == 0);
    // 48 kHz and 44.1 kHz use distinct 9th-order Wannamaker coefficient sets.
    QUANTAP_NATIVE_EXPECT(std::memcmp(vecOut.data(), out44.data(), vecOut.size()) != 0);

    // 44.1 -> 48 kHz regime switch clears psychoErrL/R.
    quantap_dsp_quantizer_state_set_format(q44, 16, 48000.0);
    for (int i = 0; i < 9; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR(q44->psychoErrL[i], 0.0);
        QUANTAP_NATIVE_EXPECT_NEAR(q44->psychoErrR[i], 0.0);
    }
    // Stability under sustained clipping at 48 kHz.
    for (int i = 0; i < 2048; ++i) {
        (void)quantap_dsp_quantizer_state_quantize16(qVec, (i & 1) == 0 ? 1.5 : -1.5, 0);
    }
    for (int i = 0; i < 9; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(qVec->psychoErrL[i]));
        QUANTAP_NATIVE_EXPECT(std::abs(qVec->psychoErrL[i]) < 4.0);
    }
    quantap_dsp_quantizer_state_destroy(qVec);
    quantap_dsp_quantizer_state_destroy(qRef);
    quantap_dsp_quantizer_state_destroy(q44);
}

QUANTAP_NATIVE_TEST_VOID(DSPQuantizerPsychoacousticTests) {
    testPsychoacoustic16Bit4410048000IsFiniteAndQuietInBand();
    testSafetyGateFallsBackBitIdenticallyToHPTPDFShaped();
    testPackStereo16MatchesScalarAllModesAndContainers();
    testBadSampleRateKeepsPreviousFormat();
    testUltrasonic96kShaperFormatResetAndStability();
    test48kWannamakerDistinctAndMatchesNEON();
}
