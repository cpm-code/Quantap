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
        {24, kPCMRate768000},
        {16, kPCMRate768000 + 1.0},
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

void testHighRateUltrasonicShapers192And768() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(176400.0), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(192000.0), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(352800.0), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(384000.0), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(705600.0), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(768000.0), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(768001.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::Psycho16Shaper::regimeFor(std::numeric_limits<double>::quiet_NaN()), 0);

    const double highRates[] = {176400.0, 192000.0, 352800.0, 384000.0, 705600.0, 768000.0};
    for (double rate : highRates) {
        // 1) Measure in-band (0..20 kHz) quantization noise power via direct DFT of error on a quiet 1 kHz sine.
        constexpr int kWarm = 512;
        constexpr int kN = 1024;
        QuantapDSPQuantizerState* qUltra = quantap_dsp_quantizer_create(0x2468ACE0u);
        QuantapDSPQuantizerState* qHP = quantap_dsp_quantizer_create(0x2468ACE0u);
        QuantapDSPQuantizerState* q1st = quantap_dsp_quantizer_create(0x2468ACE0u);
        QuantapDSPQuantizerState* qTPDF = quantap_dsp_quantizer_create(0x2468ACE0u);
        quantap_dsp_quantizer_state_set_dither(qUltra, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_dither(qHP, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_dither(q1st, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_dither(qTPDF, quantapDitherModeTPDF);
        quantap_dsp_quantizer_state_set_format(qUltra, 16, rate);
        quantap_dsp_quantizer_state_set_format(qHP, 16, rate);
        quantap_dsp_quantizer_state_set_format(q1st, 16, 96000.0);
        quantap_dsp_quantizer_state_set_format(qTPDF, 16, rate);

        std::vector<double> errUltra(kN), err1st(kN), errTPDF(kN);
        for (int i = 0; i < kWarm + kN; ++i) {
            const double x = 0.0003 * std::sin(2.0 * M_PI * 1000.0 * static_cast<double>(i) / rate);
            const int16_t sU = quantap_dsp_quantizer_state_quantize16(qUltra, x, 0);
            const int16_t sHP = quantap_dsp_quantizer_state_quantize16(qHP, x, 0);
            QUANTAP_NATIVE_EXPECT_EQ(sU, sHP);
            const double eU = static_cast<double>(sU) / 32768.0 - x;
            const double e1 = static_cast<double>(quantap_dsp_quantizer_state_quantize16(q1st, x, 0)) / 32768.0 - x;
            const double eT = static_cast<double>(quantap_dsp_quantizer_state_quantize16(qTPDF, x, 0)) / 32768.0 - x;
            if (i >= kWarm) {
                errUltra[static_cast<size_t>(i - kWarm)] = eU;
                err1st[static_cast<size_t>(i - kWarm)] = e1;
                errTPDF[static_cast<size_t>(i - kWarm)] = eT;
            }
        }
        const int maxBin = std::max(2, static_cast<int>(std::floor(20000.0 * kN / rate)));
        auto inBandPower = [&](const std::vector<double>& e) {
            double p = 0.0;
            for (int k = 1; k <= maxBin; ++k) {
                double re = 0.0, im = 0.0;
                const double w = 2.0 * M_PI * static_cast<double>(k) / static_cast<double>(kN);
                for (int n = 0; n < kN; ++n) {
                    const double win = 0.5 * (1.0 - std::cos(2.0 * M_PI * n / kN));
                    const double v = e[static_cast<size_t>(n)] * win;
                    re += v * std::cos(w * n);
                    im -= v * std::sin(w * n);
                }
                p += re * re + im * im;
            }
            return p;
        };
        const double pUltra = inBandPower(errUltra);
        const double p1st = inBandPower(err1st);
        const double pTPDF = inBandPower(errTPDF);
        if (rate <= 192000.0) {
            QUANTAP_NATIVE_EXPECT(pUltra < pTPDF * 0.05);
            QUANTAP_NATIVE_EXPECT(pUltra < p1st * 0.25);
        } else {
            QUANTAP_NATIVE_EXPECT(pUltra < pTPDF * 0.005);
            QUANTAP_NATIVE_EXPECT(pUltra < p1st * 0.15);
        }

        // 2) NEON packStereo16 matches scalar quantize16 bit-for-bit on odd frame count.
        constexpr int kFrames = 131;
        std::vector<double> left(kFrames), right(kFrames);
        for (int i = 0; i < kFrames; ++i) {
            left[static_cast<size_t>(i)] = 0.35 * std::sin(2.0 * M_PI * 1000.0 * i / rate);
            right[static_cast<size_t>(i)] = -0.30 * std::cos(2.0 * M_PI * 3000.0 * i / rate);
        }
        QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0xBEEF1234u);
        QuantapDSPQuantizerState* qRef = quantap_dsp_quantizer_create(0xBEEF1234u);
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

        // 3) Stability under sustained rail-to-rail clipping and non-finites.
        for (int i = 0; i < 1024; ++i) {
            (void)quantap_dsp_quantizer_state_quantize16(qVec, (i & 1) == 0 ? 1.5 : -1.5, 0);
        }
        (void)quantap_dsp_quantizer_state_quantize16(qVec, std::numeric_limits<double>::quiet_NaN(), 0);
        (void)quantap_dsp_quantizer_state_quantize16(qVec, std::numeric_limits<double>::infinity(), 0);
        for (int k = 0; k < 9; ++k) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(qVec->psychoErrL[k]));
            QUANTAP_NATIVE_EXPECT(std::abs(qVec->psychoErrL[k]) < 4.0);
        }
        const int16_t recovered = quantap_dsp_quantizer_state_quantize16(qVec, 0.25, 0);
        QUANTAP_NATIVE_EXPECT(recovered > 4000 && recovered < 12000);

        quantap_dsp_quantizer_state_destroy(qUltra);
        quantap_dsp_quantizer_state_destroy(qHP);
        quantap_dsp_quantizer_state_destroy(q1st);
        quantap_dsp_quantizer_state_destroy(qTPDF);
        quantap_dsp_quantizer_state_destroy(qVec);
        quantap_dsp_quantizer_state_destroy(qRef);
    }

    // Regime transitions across 96 -> 192 -> 384 -> 768 -> 48 kHz clear error history cleanly.
    QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(0x13579BDFu);
    quantap_dsp_quantizer_state_set_dither(q, quantapDitherModePsychoacoustic);
    for (double nextRate : {96000.0, 192000.0, 384000.0, 48000.0}) {
        for (int i = 0; i < 32; ++i) {
            (void)quantap_dsp_quantizer_state_quantize16(q, 0.7, 0);
            (void)quantap_dsp_quantizer_state_quantize16(q, -0.7, 1);
        }
        quantap_dsp_quantizer_state_set_format(q, 16, nextRate);
        for (int k = 0; k < 9; ++k) {
            QUANTAP_NATIVE_EXPECT_NEAR(q->psychoErrL[k], 0.0);
            QUANTAP_NATIVE_EXPECT_NEAR(q->psychoErrR[k], 0.0);
        }
    }
    quantap_dsp_quantizer_state_destroy(q);
}

void testHighRateHPTPDFShaped24BitAnd16BitLivePath() {
    auto inBandNoisePower = [](const std::vector<double>& e, double rate) {
        const int n = static_cast<int>(e.size());
        const int maxBin = std::max(2, static_cast<int>(std::floor(20000.0 * n / rate)));
        double p = 0.0;
        for (int k = 1; k <= maxBin; ++k) {
            double re = 0.0, im = 0.0;
            const double w = 2.0 * M_PI * static_cast<double>(k) / static_cast<double>(n);
            for (int i = 0; i < n; ++i) {
                const double win = 0.5 * (1.0 - std::cos(2.0 * M_PI * i / n));
                const double v = e[static_cast<size_t>(i)] * win;
                re += v * std::cos(w * i);
                im -= v * std::sin(w * i);
            }
            p += re * re + im * im;
        }
        return p;
    };

    const double highRates[] = {176400.0, 192000.0, 352800.0, 384000.0, 705600.0, 768000.0};
    for (double rate : highRates) {
        // 1) 24-bit in-band (0..20 kHz) noise floor is lower than 1st-order HP-TPDF.
        constexpr int kWarm = 512;
        constexpr int kN = 1024;
        constexpr int kTotal = kWarm + kN;
        std::vector<double> left(kTotal), right(kTotal);
        for (int i = 0; i < kTotal; ++i) {
            left[static_cast<size_t>(i)] = 1e-4 * std::sin(2.0 * M_PI * 1000.0 * i / rate);
            right[static_cast<size_t>(i)] = -1e-4 * std::cos(2.0 * M_PI * 1500.0 * i / rate);
        }
        QuantapDSPQuantizerState* qHP = quantap_dsp_quantizer_create(0x42424242u);
        QuantapDSPQuantizerState* qPsycho = quantap_dsp_quantizer_create(0x42424242u);
        quantap_dsp_quantizer_state_set_dither(qHP, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_dither(qPsycho, quantapDitherModePsychoacoustic);
        quantap_dsp_quantizer_state_set_format(qHP, 24, rate);
        quantap_dsp_quantizer_state_set_format(qPsycho, 24, rate);

        std::vector<uint8_t> out24(static_cast<size_t>(kTotal) * 6u, 0);
        std::vector<uint8_t> outPsycho24(static_cast<size_t>(kTotal) * 6u, 0);
        float pL = 0, pR = 0;
        quantap_dsp_quantizer_state_pack_stereo24(qHP, left.data(), right.data(), kTotal, out24.data(), &pL, &pR);
        quantap_dsp_quantizer_state_pack_stereo24(qPsycho, left.data(), right.data(), kTotal, outPsycho24.data(), &pL, &pR);
        QUANTAP_NATIVE_EXPECT(out24 == outPsycho24);

        uint32_t rng1st = 0x42424242u;
        double prevL1 = 0.0, prevR1 = 0.0, errL1 = 0.0, errR1 = 0.0;
        std::vector<double> errUltra(kN), err1st(kN);
        for (int i = 0; i < kTotal; ++i) {
            const int32_t wU = quantap::pcm::loadNative(out24.data() + static_cast<size_t>(i) * 6u, 3);
            const int32_t w1 = quantap_dsp_quantizer_quantize_sample(
                &rng1st, &prevL1, &errL1, quantapDitherModeHPTPDFShaped, left[static_cast<size_t>(i)], 0);
            (void)quantap_dsp_quantizer_quantize_sample(
                &rng1st, &prevR1, &errR1, quantapDitherModeHPTPDFShaped, right[static_cast<size_t>(i)], 0);
            if (i >= kWarm) {
                errUltra[static_cast<size_t>(i - kWarm)] = static_cast<double>(wU) / kScale24 - left[static_cast<size_t>(i)];
                err1st[static_cast<size_t>(i - kWarm)] = static_cast<double>(w1) / kScale24 - left[static_cast<size_t>(i)];
            }
        }
        const double pUltra = inBandNoisePower(errUltra, rate);
        const double p1st = inBandNoisePower(err1st, rate);
        QUANTAP_NATIVE_EXPECT(pUltra < p1st * (rate <= 192000.0 ? 0.25 : 0.15));

        // 2) NEON vs scalar bit-exact parity for 24-bit (pack24 & pack24In32) and 16-bit (pack24 & pack32),
        //    on odd frame count, both clean and with injected NaN/Inf.
        constexpr int kOdd = 131;
        for (int dirty = 0; dirty < 2; ++dirty) {
            std::vector<double> sL(kOdd), sR(kOdd);
            for (int i = 0; i < kOdd; ++i) {
                sL[static_cast<size_t>(i)] = 0.45 * std::sin(2.0 * M_PI * 1000.0 * i / rate);
                sR[static_cast<size_t>(i)] = -0.35 * std::cos(2.0 * M_PI * 2500.0 * i / rate);
            }
            if (dirty == 1) {
                sL[3] = std::numeric_limits<double>::quiet_NaN();
                sR[67] = std::numeric_limits<double>::infinity();
                sL[130] = -std::numeric_limits<double>::infinity();
            }

            // 24-bit packed & 24-in-32
            for (bool in32 : {false, true}) {
                QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0xC0FFEE11u);
                quantap_dsp_quantizer_state_set_dither(qVec, quantapDitherModeHPTPDFShaped);
                quantap_dsp_quantizer_state_set_format(qVec, 24, rate);
                const size_t stride = in32 ? 8u : 6u;
                std::vector<uint8_t> vecOut(static_cast<size_t>(kOdd) * stride, 0);
                std::vector<uint8_t> refOut(static_cast<size_t>(kOdd) * stride, 0);
                float pkL = -1.f, pkR = -1.f;
                if (in32) {
                    packStereo24In32(qVec, sL.data(), sR.data(), kOdd, vecOut.data(), &pkL, &pkR);
                } else {
                    quantap_dsp_quantizer_state_pack_stereo24(qVec, sL.data(), sR.data(), kOdd, vecOut.data(), &pkL, &pkR);
                }
                QUANTAP_NATIVE_EXPECT(std::isfinite(pkL) && pkL <= 0.5f && pkL > 0.0f);
                QUANTAP_NATIVE_EXPECT(std::isfinite(pkR) && pkR <= 0.4f && pkR > 0.0f);

                quantap::Psycho16Shaper refShaper;
                uint32_t refRng = 0xC0FFEE11u;
                for (int i = 0; i < kOdd; ++i) {
                    const double xl = std::isfinite(sL[static_cast<size_t>(i)]) ? sL[static_cast<size_t>(i)] : 0.0;
                    const double xr = std::isfinite(sR[static_cast<size_t>(i)]) ? sR[static_cast<size_t>(i)] : 0.0;
                    const int32_t wL = refShaper.step(xl * kScale24, 0, rate, refRng, kMin24, kMax24, in32 ? 8 : 0);
                    const int32_t wR = refShaper.step(xr * kScale24, 1, rate, refRng, kMin24, kMax24, in32 ? 8 : 0);
                    uint8_t* dst = refOut.data() + static_cast<size_t>(i) * stride;
                    quantap::pcm::storeBytes(dst, wL, in32 ? 4 : 3);
                    quantap::pcm::storeBytes(dst + (in32 ? 4 : 3), wR, in32 ? 4 : 3);
                }
                QUANTAP_NATIVE_EXPECT(vecOut == refOut);
                quantap_dsp_quantizer_state_destroy(qVec);
            }

            // 16-bit packStereo16 (24-bit and 32-bit containers) vs scalar quantize16
            for (bool pack32 : {false, true}) {
                QuantapDSPQuantizerState* qVec = quantap_dsp_quantizer_create(0xC0FFEE22u);
                QuantapDSPQuantizerState* qRef = quantap_dsp_quantizer_create(0xC0FFEE22u);
                quantap_dsp_quantizer_state_set_dither(qVec, quantapDitherModeHPTPDFShaped);
                quantap_dsp_quantizer_state_set_dither(qRef, quantapDitherModeHPTPDFShaped);
                quantap_dsp_quantizer_state_set_format(qVec, 16, rate);
                quantap_dsp_quantizer_state_set_format(qRef, 16, rate);
                const size_t stride = pack32 ? 8u : 6u;
                std::vector<uint8_t> vecOut(static_cast<size_t>(kOdd) * stride, 0);
                std::vector<uint8_t> refOut(static_cast<size_t>(kOdd) * stride, 0);
                float pkL = -1.f, pkR = -1.f;
                packStereo16(qVec, sL.data(), sR.data(), kOdd, pack32, vecOut.data(), &pkL, &pkR);
                for (int i = 0; i < kOdd; ++i) {
                    const int16_t wL = quantap_dsp_quantizer_state_quantize16(qRef, sL[static_cast<size_t>(i)], 0);
                    const int16_t wR = quantap_dsp_quantizer_state_quantize16(qRef, sR[static_cast<size_t>(i)], 1);
                    uint8_t* dst = refOut.data() + static_cast<size_t>(i) * stride;
                    if (pack32) {
                        quantap::pcm::storeBytes(dst, static_cast<int32_t>(wL) << 16, 4);
                        quantap::pcm::storeBytes(dst + 4, static_cast<int32_t>(wR) << 16, 4);
                    } else {
                        quantap::pcm::storeBytes(dst, static_cast<int32_t>(wL) << 8, 3);
                        quantap::pcm::storeBytes(dst + 3, static_cast<int32_t>(wR) << 8, 3);
                    }
                }
                QUANTAP_NATIVE_EXPECT(vecOut == refOut);
                quantap_dsp_quantizer_state_destroy(qVec);
                quantap_dsp_quantizer_state_destroy(qRef);
            }
        }

        // 3) 24-bit stability under sustained rail-to-rail clipping + NaN/Inf.
        std::vector<double> clipL(1024), clipR(1024);
        for (int i = 0; i < 1024; ++i) {
            clipL[static_cast<size_t>(i)] = (i & 1) == 0 ? 1.5 : -1.5;
            clipR[static_cast<size_t>(i)] = (i & 1) == 0 ? -1.5 : 1.5;
        }
        clipL[500] = std::numeric_limits<double>::quiet_NaN();
        clipR[501] = std::numeric_limits<double>::infinity();
        std::vector<uint8_t> clipOut(1024u * 6u, 0);
        quantap_dsp_quantizer_state_pack_stereo24(qHP, clipL.data(), clipR.data(), 1024, clipOut.data(), &pL, &pR);
        for (int k = 0; k < 9; ++k) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(qHP->psychoErrL[k]) && std::abs(qHP->psychoErrL[k]) < 4.0);
            QUANTAP_NATIVE_EXPECT(std::isfinite(qHP->psychoErrR[k]) && std::abs(qHP->psychoErrR[k]) < 4.0);
        }
        const double recL = 0.25, recR = -0.25;
        uint8_t recOut[6]{};
        quantap_dsp_quantizer_state_pack_stereo24(qHP, &recL, &recR, 1, recOut, &pL, &pR);
        const int32_t recWL = quantap::pcm::loadNative(recOut, 3);
        const int32_t recWR = quantap::pcm::loadNative(recOut + 3, 3);
        QUANTAP_NATIVE_EXPECT(std::abs(recWL - 2097152) < 64);
        QUANTAP_NATIVE_EXPECT(std::abs(recWR + 2097152) < 64);

        quantap_dsp_quantizer_state_destroy(qHP);
        quantap_dsp_quantizer_state_destroy(qPsycho);
    }

    // 4) <= 96 kHz and > 768 kHz HPTPDFShaped stay bit-identically on 1st-order error feedback;
    //    32-bit pack_stereo32 stays untouched even at 768 kHz.
    constexpr int kCheckFrames = 67;
    std::vector<double> chkL(kCheckFrames), chkR(kCheckFrames);
    for (int i = 0; i < kCheckFrames; ++i) {
        chkL[static_cast<size_t>(i)] = 0.3 * std::sin(0.19 * i);
        chkR[static_cast<size_t>(i)] = -0.25 * std::cos(0.23 * i);
    }
    for (double lowRate : {44100.0, 48000.0, 88200.0, 96000.0, 768001.0}) {
        QuantapDSPQuantizerState* q24 = quantap_dsp_quantizer_create(0x77778888u);
        quantap_dsp_quantizer_state_set_dither(q24, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_format(q24, 24, lowRate);
        std::vector<uint8_t> got24(static_cast<size_t>(kCheckFrames) * 6u, 0);
        std::vector<uint8_t> exp24(static_cast<size_t>(kCheckFrames) * 6u, 0);
        float pL = 0, pR = 0;
        quantap_dsp_quantizer_state_pack_stereo24(q24, chkL.data(), chkR.data(), kCheckFrames, got24.data(), &pL, &pR);
        uint32_t rng = 0x77778888u;
        double prevL = 0.0, prevR = 0.0, errL = 0.0, errR = 0.0;
        for (int i = 0; i < kCheckFrames; ++i) {
            const int32_t wL = quantap_dsp_quantizer_quantize_sample(
                &rng, &prevL, &errL, quantapDitherModeHPTPDFShaped, chkL[static_cast<size_t>(i)], 0);
            const int32_t wR = quantap_dsp_quantizer_quantize_sample(
                &rng, &prevR, &errR, quantapDitherModeHPTPDFShaped, chkR[static_cast<size_t>(i)], 0);
            packInt24LE(wL, exp24.data() + static_cast<size_t>(i) * 6u);
            packInt24LE(wR, exp24.data() + static_cast<size_t>(i) * 6u + 3u);
        }
        QUANTAP_NATIVE_EXPECT(got24 == exp24);
        quantap_dsp_quantizer_state_destroy(q24);
    }
    {
        QuantapDSPQuantizerState* q32 = quantap_dsp_quantizer_create(0x9999AAAAu);
        quantap_dsp_quantizer_state_set_dither(q32, quantapDitherModeHPTPDFShaped);
        quantap_dsp_quantizer_state_set_format(q32, 32, 768000.0);
        std::vector<uint8_t> got32(static_cast<size_t>(kCheckFrames) * 8u, 0);
        std::vector<uint8_t> exp32(static_cast<size_t>(kCheckFrames) * 8u, 0);
        float pL = 0, pR = 0;
        quantap_dsp_quantizer_state_pack_stereo32(q32, chkL.data(), chkR.data(), kCheckFrames, got32.data(), &pL, &pR);
        uint32_t rng = 0x9999AAAAu;
        double prevL = 0.0, prevR = 0.0, errL = 0.0, errR = 0.0;
        for (int i = 0; i < kCheckFrames; ++i) {
            const int32_t wL = quantap_dsp_quantizer_quantize_sample(
                &rng, &prevL, &errL, quantapDitherModeHPTPDFShaped, chkL[static_cast<size_t>(i)], 1);
            const int32_t wR = quantap_dsp_quantizer_quantize_sample(
                &rng, &prevR, &errR, quantapDitherModeHPTPDFShaped, chkR[static_cast<size_t>(i)], 1);
            packInt32LE(wL, exp32.data() + static_cast<size_t>(i) * 8u);
            packInt32LE(wR, exp32.data() + static_cast<size_t>(i) * 8u + 4u);
        }
        QUANTAP_NATIVE_EXPECT(got32 == exp32);
        quantap_dsp_quantizer_state_destroy(q32);
    }

    // 5) Rate and bit-depth transitions clear both psychoErrL/R and 1st-order errorHistoryL/R.
    QuantapDSPQuantizerState* qTrans = quantap_dsp_quantizer_create(0x55AA55AAu);
    quantap_dsp_quantizer_state_set_dither(qTrans, quantapDitherModeHPTPDFShaped);
    const std::pair<int, double> transitions[] = {
        {24, 48000.0}, {24, 192000.0}, {24, 384000.0}, {16, 384000.0}, {24, 768000.0}, {24, 48000.0}, {32, 48000.0}};
    std::vector<uint8_t> scratch(static_cast<size_t>(kCheckFrames) * 8u, 0);
    float pL = 0, pR = 0;
    for (const auto& [bits, rate] : transitions) {
        quantap_dsp_quantizer_state_set_format(qTrans, bits, rate);
        for (int k = 0; k < 9; ++k) {
            QUANTAP_NATIVE_EXPECT_NEAR(qTrans->psychoErrL[k], 0.0);
            QUANTAP_NATIVE_EXPECT_NEAR(qTrans->psychoErrR[k], 0.0);
        }
        QUANTAP_NATIVE_EXPECT_NEAR(qTrans->errorHistoryL, 0.0);
        QUANTAP_NATIVE_EXPECT_NEAR(qTrans->errorHistoryR, 0.0);
        if (bits <= 16) {
            packStereo16(qTrans, chkL.data(), chkR.data(), kCheckFrames, true, scratch.data(), &pL, &pR);
        } else if (bits >= 32) {
            quantap_dsp_quantizer_state_pack_stereo32(qTrans, chkL.data(), chkR.data(), kCheckFrames, scratch.data(), &pL, &pR);
        } else {
            quantap_dsp_quantizer_state_pack_stereo24(qTrans, chkL.data(), chkR.data(), kCheckFrames, scratch.data(), &pL, &pR);
        }
    }
    quantap_dsp_quantizer_state_destroy(qTrans);
}

QUANTAP_NATIVE_TEST_VOID(DSPQuantizerPsychoacousticTests) {
    testPsychoacoustic16Bit4410048000IsFiniteAndQuietInBand();
    testSafetyGateFallsBackBitIdenticallyToHPTPDFShaped();
    testPackStereo16MatchesScalarAllModesAndContainers();
    testBadSampleRateKeepsPreviousFormat();
    testUltrasonic96kShaperFormatResetAndStability();
    test48kWannamakerDistinctAndMatchesNEON();
    testHighRateUltrasonicShapers192And768();
    testHighRateHPTPDFShaped24BitAnd16BitLivePath();
}
