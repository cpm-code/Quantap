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
        {16, kPCMRate48000 + 1.0},
        {16, kPCMRate96000},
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

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPQuantizerPsychoacousticTests) {
    testPsychoacoustic16Bit4410048000IsFiniteAndQuietInBand();
    testSafetyGateFallsBackBitIdenticallyToHPTPDFShaped();
}
