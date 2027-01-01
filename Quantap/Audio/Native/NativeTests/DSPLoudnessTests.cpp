#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPLoudness.hpp"
#include "DSPParameterPresentationBridge.h"
#include "InterpolatorDSP.h"
#include "NativeTestAssert.hpp"
#include "UpsamplerDSP.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

double measureSineGainDb(uint64_t code, double freqHz, double fs) {
    QuantapLoudness ld;
    quantap_loudness_prepare(&ld, fs);
    quantap_loudness_request(&ld, code);

    const int n = std::max(4096, (int)(fs * 0.25));
    std::vector<double> l((size_t)n), r((size_t)n);
    for (int i = 0; i < n; ++i) {
        const double s = std::sin(2.0 * M_PI * freqHz * (double)i / fs);
        l[(size_t)i] = s;
        r[(size_t)i] = s;
    }
    quantap_loudness_process(&ld, l.data(), r.data(), n);

    double peak = 0.0;
    for (int i = n / 2; i < n; ++i) {
        peak = std::max(peak, std::abs(l[(size_t)i]));
    }
    return 20.0 * std::log10(std::max(peak, 1e-18));
}

void testCodePackAndClamp() {
    const uint64_t c = quantap_loudness_code_make(1, 22.5, 75);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_code_enabled(c), 1);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_loudness_code_atten_db(c), 22.5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_code_strength_pct(c), 75);

    const uint64_t clamped = quantap_loudness_code_make(1, 99.0, 150);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_code_enabled(clamped), 1);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_loudness_code_atten_db(clamped), 40.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_code_strength_pct(clamped), 100);
}

void testOffAndFlatAreBitExact() {
    QuantapLoudness ld;
    quantap_loudness_prepare(&ld, kPCMRate48000);
    const uint64_t cases[] = {
        0ULL,
        quantap_loudness_code_make(0, 25.0, 100),
        quantap_loudness_code_make(1, 0.0, 100),
        quantap_loudness_code_make(1, 25.0, 0),
    };
    for (uint64_t code : cases) {
        quantap_loudness_request(&ld, code);
        std::vector<double> l(512), r(512), refL(512), refR(512);
        for (int i = 0; i < 512; ++i) {
            l[(size_t)i] = refL[(size_t)i] = std::sin(0.05 * i);
            r[(size_t)i] = refR[(size_t)i] = std::cos(0.07 * i);
        }
        quantap_loudness_process(&ld, l.data(), r.data(), 512);
        QUANTAP_NATIVE_EXPECT(l == refL);
        QUANTAP_NATIVE_EXPECT(r == refR);
    }
}

void testISO226ResponseAndHeadroomAcrossRates() {
    const double rates[] = {44100.0, 48000.0, 96000.0, 192000.0, 768000.0};
    for (double fs : rates) {
        QuantapLoudnessDesign d10{}, d20{}, d30{};
        quantap_loudness_design(quantap_loudness_code_make(1, 10.0, 100), fs, &d10);
        quantap_loudness_design(quantap_loudness_code_make(1, 20.0, 100), fs, &d20);
        quantap_loudness_design(quantap_loudness_code_make(1, 30.0, 100), fs, &d30);

        QUANTAP_NATIVE_EXPECT_EQ(d20.active, 1);
        QUANTAP_NATIVE_EXPECT(d20.bassBoostDb > d10.bassBoostDb);
        QUANTAP_NATIVE_EXPECT(d30.bassBoostDb > d20.bassBoostDb);
        QUANTAP_NATIVE_EXPECT(d20.trebleBoostDb > 0.0);
        QUANTAP_NATIVE_EXPECT(d20.headroomDb <= 0.0);
        QUANTAP_NATIVE_EXPECT(d20.headroomGain <= 1.0);

        const double g40 = measureSineGainDb(quantap_loudness_code_make(1, 20.0, 100), 40.0, fs);
        const double g1k = measureSineGainDb(quantap_loudness_code_make(1, 20.0, 100), 1000.0, fs);
        const double g10k = measureSineGainDb(quantap_loudness_code_make(1, 20.0, 100), 10000.0, fs);
        QUANTAP_NATIVE_EXPECT(g40 <= 0.05);
        QUANTAP_NATIVE_EXPECT(g1k <= 0.05);
        QUANTAP_NATIVE_EXPECT(g10k <= 0.05);
        QUANTAP_NATIVE_EXPECT(g40 - g1k > 3.0);
        QUANTAP_NATIVE_EXPECT(g10k - g1k > 0.3);
    }
}

void testClickFreeFadeAndSlew() {
    QuantapLoudness ld;
    quantap_loudness_prepare(&ld, kPCMRate48000);
    quantap_loudness_request(&ld, 0);

    constexpr int kBlock = 512;
    std::vector<double> l(kBlock), r(kBlock);
    auto fillDC = [&](double v) {
        std::fill(l.begin(), l.end(), v);
        std::fill(r.begin(), r.end(), v);
    };

    fillDC(0.25);
    quantap_loudness_process(&ld, l.data(), r.data(), kBlock);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_is_active(&ld), 0);

    quantap_loudness_request(&ld, quantap_loudness_code_make(1, 30.0, 100));
    double prev = 0.25;
    double maxStep = 0.0;
    for (int b = 0; b < 8; ++b) {
        fillDC(0.25);
        quantap_loudness_process(&ld, l.data(), r.data(), kBlock);
        for (int i = 0; i < kBlock; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(l[(size_t)i]));
            QUANTAP_NATIVE_EXPECT(std::isfinite(r[(size_t)i]));
            maxStep = std::max(maxStep, std::abs(l[(size_t)i] - prev));
            prev = l[(size_t)i];
        }
    }
    QUANTAP_NATIVE_EXPECT(maxStep < 0.01);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_is_active(&ld), 1);

    quantap_loudness_request(&ld, 0);
    for (int b = 0; b < 8; ++b) {
        fillDC(0.25);
        quantap_loudness_process(&ld, l.data(), r.data(), kBlock);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_is_active(&ld), 0);
}

void testMidActiveSlew() {
    QuantapLoudness ld;
    quantap_loudness_prepare(&ld, kPCMRate48000);
    quantap_loudness_request(&ld, quantap_loudness_code_make(1, 10.0, 100));

    constexpr int kBlock = 512;
    std::vector<double> l(kBlock), r(kBlock);
    int sampleIdx = 0;
    auto fillSine = [&]() {
        for (int i = 0; i < kBlock; ++i) {
            const double s = 0.25 * std::sin(2.0 * M_PI * 1000.0 * (double)(sampleIdx++) / kPCMRate48000);
            l[(size_t)i] = s;
            r[(size_t)i] = s;
        }
    };
    auto blockPeak = [&]() {
        double p = 0.0;
        for (double v : l) p = std::max(p, std::abs(v));
        return p;
    };

    for (int b = 0; b < 8; ++b) {
        fillSine();
        quantap_loudness_process(&ld, l.data(), r.data(), kBlock);
    }
    const double peak10 = blockPeak();

    quantap_loudness_request(&ld, quantap_loudness_code_make(1, 30.0, 100));
    for (int b = 0; b < 12; ++b) {
        fillSine();
        quantap_loudness_process(&ld, l.data(), r.data(), kBlock);
        for (int i = 0; i < kBlock; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(l[(size_t)i]));
            QUANTAP_NATIVE_EXPECT(std::abs(l[(size_t)i]) <= 0.30);
        }
    }
    QUANTAP_NATIVE_EXPECT(blockPeak() < peak10);
}

void testHeadroomCoversDCAndUltrasonic192kHz() {
    const uint64_t code = quantap_loudness_code_make(1, 40.0, 100);
    QuantapLoudnessDesign d{};
    quantap_loudness_design(code, 192000.0, &d);
    QUANTAP_NATIVE_EXPECT_EQ(d.active, 1);

    QuantapLoudness ld{};
    quantap_loudness_prepare(&ld, 192000.0);
    quantap_loudness_request(&ld, code);

    constexpr int kSettle = 8192;
    std::vector<double> l(kSettle, 1.0);
    std::vector<double> r(kSettle, 1.0);
    quantap_loudness_process(&ld, l.data(), r.data(), kSettle);
    const double dcGainDb = 20.0 * std::log10(std::max(std::abs(l.back()), 1e-12));
    QUANTAP_NATIVE_EXPECT(dcGainDb <= 0.01);

    for (double f : {10.0, 15.0, 0.45 * 192000.0}) {
        quantap_loudness_reset(&ld);
        quantap_loudness_request(&ld, code);
        double steadyPeak = 0.0;
        for (int i = 0; i < kSettle; ++i) {
            const double s = std::sin(2.0 * M_PI * f * static_cast<double>(i) / 192000.0);
            l[static_cast<size_t>(i)] = s;
            r[static_cast<size_t>(i)] = s;
        }
        quantap_loudness_process(&ld, l.data(), r.data(), kSettle);
        for (int i = kSettle - 1024; i < kSettle; ++i) {
            steadyPeak = std::max(steadyPeak, std::abs(l[static_cast<size_t>(i)]));
        }
        const double gainDb = 20.0 * std::log10(std::max(steadyPeak, 1e-12));
        QUANTAP_NATIVE_EXPECT(gainDb <= 0.01);
    }
}

void testFourBandPresenceAndHighShelfActiveAcrossRates() {
    const uint64_t code = quantap_loudness_code_make(1, 25.0, 100);
    for (double rate : {44100.0, 48000.0, 96000.0, 192000.0}) {
        QuantapLoudnessDesign d{};
        quantap_loudness_design(code, rate, &d);
        QUANTAP_NATIVE_EXPECT_EQ(d.active, 1);
        // Band 3 (3.15 kHz presence peak) and Band 4 (7.5 kHz high shelf) must be active (non-identity).
        const bool presenceActive = std::abs(d.coeffs[10] - 1.0) > 1e-5 || std::abs(d.coeffs[11]) > 1e-5;
        const bool shelfActive = std::abs(d.coeffs[15] - 1.0) > 1e-5 || std::abs(d.coeffs[16]) > 1e-5;
        QUANTAP_NATIVE_EXPECT(presenceActive);
        QUANTAP_NATIVE_EXPECT(shelfActive);
        for (int i = 0; i < QuantapLoudness::kCoeffs; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(d.coeffs[i]));
        }
    }
}

void testDSP64BitGainAndBalanceUpperBitsIgnoredByLoudness() {
    const uint64_t base = quantap_loudness_code_make(1, 20.0, 50);
    const uint64_t balEncoded = static_cast<uint64_t>(50 + 128);
    const uint64_t gainEncoded = 32768ULL;
    const uint64_t packed = base | (balEncoded << 20) | (gainEncoded << 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_loudness_code_clamp(packed & 0x7FFFFULL), base);
    QuantapLoudnessDesign dBase{}, dPacked{};
    quantap_loudness_design(base, 48000.0, &dBase);
    quantap_loudness_design(packed, 48000.0, &dPacked);
    QUANTAP_NATIVE_EXPECT_EQ(dBase.active, dPacked.active);
    QUANTAP_NATIVE_EXPECT_EQ(dBase.strength, dPacked.strength);
}

void testDSPBlockGainBalancePrimeLinearRampAndDCBlocker() {
    // 1. quantap_dsp_run_set_loudness preserves upper bits (20..28, 32..47, and 48 ISP headroom).
    QuantapDSPRun run{};
    const uint64_t base = quantap_loudness_code_make(0, 0.0, 0);
    const uint64_t balNeg50 = static_cast<uint64_t>(-50 + 128) & quantapLoudnessCodeBalanceMask;
    const uint64_t gainMinus20dB = static_cast<uint64_t>(65535 - 10000); // 20 dB * 500 = 10000
    const uint64_t packedRun = base | (balNeg50 << quantapLoudnessCodeBalanceShift) |
                               (gainMinus20dB << quantapLoudnessCodeSoftGainShift) |
                               quantapLoudnessCodeISPHeadroomBit;
    quantap_dsp_run_set_loudness(&run, packedRun);
    const uint64_t stored = run.loudness.load(std::memory_order_acquire);
    QUANTAP_NATIVE_EXPECT_EQ((stored >> quantapLoudnessCodeBalanceShift) & quantapLoudnessCodeBalanceMask, balNeg50);
    QUANTAP_NATIVE_EXPECT_EQ((stored >> quantapLoudnessCodeSoftGainShift) & quantapLoudnessCodeSoftGainMask, gainMinus20dB);
    QUANTAP_NATIVE_EXPECT_EQ(stored & quantapLoudnessCodeISPHeadroomBit, quantapLoudnessCodeISPHeadroomBit);

    // 2. QuantapDSPBlock priming, fixed-point dB, true silence, and full-range balance (-50..+50).
    QuantapDSPBlock blk;
    blk.sampleRate = 48000.0;
    blk.multiplier = 1;
    quantap_dsp_block_set_loudness(&blk, base | (1ULL << 32)); // true silence
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainPrimed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainL, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainR, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainRampLeft, 0);

    // Reset clears outGainPrimed so next set snaps immediately (no 0 dBFS transient).
    dspBlockResetRT(&blk);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainPrimed, 0);
    quantap_dsp_block_set_loudness(&blk, stored);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(blk.ispHeadroomTarget, 0.7079457843841379, 1e-9);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainPrimed, 1);
    QUANTAP_NATIVE_EXPECT(std::abs(blk.outGainL - 0.1) < 1e-6);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainR, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainRampLeft, 0);

    // Subsequent change ramps linearly over exact 20 ms (960 frames at 48 kHz).
    const uint64_t balPos50 = static_cast<uint64_t>(50 + 128) & 0x1FFULL;
    quantap_dsp_block_set_loudness(&blk, base | (balPos50 << 20) | (65535ULL << 32));
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainRampLeft, 960);
    std::vector<double> pL(480, 1.0), pR(480, 1.0);
    dspBlockApplyOutGainRT(&blk, pL.data(), pR.data(), 480);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainRampLeft, 480);
    QUANTAP_NATIVE_EXPECT(std::abs(blk.outGainL - 0.05) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(blk.outGainR - 0.5) < 1e-6);
    std::fill(pL.begin(), pL.end(), 1.0);
    std::fill(pR.begin(), pR.end(), 1.0);
    dspBlockApplyOutGainRT(&blk, pL.data(), pR.data(), 480);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainRampLeft, 0);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainL, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(blk.outGainR, 1.0);

    // 3. 3 Hz DC blocker passband unity gain at 1 kHz (< 0.001 dB error).
    QuantapDSPBlock dcBlk;
    dcBlk.sampleRate = 48000.0;
    dcBlk.multiplier = 1;
    constexpr int kN = 48000;
    std::vector<double> dcL(kN), dcR(kN);
    for (int i = 0; i < kN; ++i) {
        const double s = std::sin(2.0 * M_PI * 1000.0 * static_cast<double>(i) / 48000.0);
        dcL[static_cast<size_t>(i)] = s;
        dcR[static_cast<size_t>(i)] = s;
    }
    dspBlockApplyDCBlockerRT(&dcBlk, dcL.data(), dcR.data(), kN);
    double peak = 0.0;
    for (int i = kN - 4800; i < kN; ++i) {
        peak = std::max(peak, std::abs(dcL[static_cast<size_t>(i)]));
    }
    const double errDb = std::abs(20.0 * std::log10(std::max(peak, 1e-12)));
    QUANTAP_NATIVE_EXPECT(errDb < 0.001);
}

void testDSPBlockPreOutGainPeaksPreserved() {
    QuantapDSPBlock blk;
    blk.sampleRate = 48000.0;
    blk.multiplier = 1;
    blk.outFrames = 256;
    blk.outL.assign(256, 0.8);
    blk.outR.assign(256, -0.4);
    blk.outGainPrimed = 1;
    blk.outGainL = 0.025;
    blk.outGainR = 0.025;
    blk.outGainTargetL = 0.025;
    blk.outGainTargetR = 0.025;
    blk.outGainRampLeft = 0;

    float preL = 0.0f;
    float preR = 0.0f;
    dspBlockPreOutGainPeaksRT(&blk, 256, &preL, &preR);
    QUANTAP_NATIVE_EXPECT(std::abs(preL - 0.8f) < 1e-6f);
    QUANTAP_NATIVE_EXPECT(std::abs(preR - 0.4f) < 1e-6f);

    dspBlockApplyOutGainRT(&blk, blk.outL.data(), blk.outR.data(), 256);
    QUANTAP_NATIVE_EXPECT(std::abs(blk.outL[0] - 0.02) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(blk.outR[0] + 0.01) < 1e-6);
}

void testISPHeadroomPassesInterSamplePeaksWithoutLimiting() {
    constexpr int kBlockFrames = 256;
    constexpr int kMult = 4;
    constexpr double kSR = 44100.0;
    constexpr int kTaps = 127;

    auto runWithISP = [&](bool ispOn) -> float {
        auto* upL = quantap_interpolator_create(kTaps, kBlockFrames, kMult);
        auto* upR = quantap_interpolator_create(kTaps, kBlockFrames, kMult);
        QUANTAP_NATIVE_EXPECT(upL != nullptr && upR != nullptr);
        std::vector<double> kernel(static_cast<size_t>(kTaps), 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dsp_kernel_fill(kernel.data(), kTaps, kMult, quantapDSPPhaseLinear, 0, 0, 1, 0),
            kTaps);
        QUANTAP_NATIVE_EXPECT(quantap_interpolator_load_kernel(upL, kernel.data(), kTaps) != 0);
        QUANTAP_NATIVE_EXPECT(quantap_interpolator_load_kernel(upR, kernel.data(), kTaps) != 0);
        auto* limiter = quantap_dsp_true_peak_limiter_create();
        auto* quantizer = quantap_dsp_quantizer_create(12345u);
        auto* blk = quantap_dsp_block_create(
            kBlockFrames, kMult, kSR, 24, /*truePeak*/ 1, /*ceilingDb*/ -0.1,
            /*ditherMode*/ 0, upL, upR, quantizer, limiter, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(blk != nullptr);
        const uint64_t code = quantap_loudness_code_make(0, 0.0, 0) | (ispOn ? (1ULL << 48) : 0ULL);
        quantap_dsp_block_set_loudness(blk, code);

        // +2.56 dBTP inter-sample peak pattern: 0.95 * [+1, +1, -1, -1] at fs/4 reconstructs to ~1.343.
        std::vector<float> src(static_cast<size_t>(kBlockFrames * 2), 0.0f);
        for (int i = 0; i < kBlockFrames; ++i) {
            const float s = ((i & 2) == 0) ? 0.95f : -0.95f;
            src[static_cast<size_t>(i * 2)] = s;
            src[static_cast<size_t>(i * 2 + 1)] = s;
        }
        std::vector<uint8_t> packed(static_cast<size_t>(kBlockFrames * kMult * 6), 0);
        float minGain = 1.0f;
        for (int b = 0; b < 6; ++b) {
            quantap_dsp_block_process(blk, src.data(), packed.data(), nullptr, 0, 0, nullptr, nullptr, nullptr);
            minGain = std::min(minGain, quantap_dsp_block_limiter_gain(blk));
        }
        quantap_dsp_block_destroy(blk);
        quantap_dsp_true_peak_limiter_state_destroy(limiter);
        quantap_dsp_quantizer_state_destroy(quantizer);
        quantap_interpolator_destroy(upL);
        quantap_interpolator_destroy(upR);
        return minGain;
    };

    const float gainWithoutISP = runWithISP(false);
    const float gainWithISP = runWithISP(true);
    QUANTAP_NATIVE_EXPECT(gainWithoutISP < 0.85f); // limiter engages on +2.56 dBTP ISP
    QUANTAP_NATIVE_EXPECT(gainWithISP >= 0.9999f); // -3 dB pre-upsample trim keeps limiter completely untouched

    // Live toggle ramps smoothly over 20 ms (882 frames at 44.1 kHz) and converges on/off.
    {
        auto* upL = quantap_interpolator_create(kTaps, kBlockFrames, kMult);
        auto* upR = quantap_interpolator_create(kTaps, kBlockFrames, kMult);
        std::vector<double> kernel(static_cast<size_t>(kTaps), 0.0);
        quantap_dsp_kernel_fill(kernel.data(), kTaps, kMult, quantapDSPPhaseLinear, 0, 0, 1, 0);
        quantap_interpolator_load_kernel(upL, kernel.data(), kTaps);
        quantap_interpolator_load_kernel(upR, kernel.data(), kTaps);
        auto* quantizer = quantap_dsp_quantizer_create(12345u);
        auto* blk = quantap_dsp_block_create(
            kBlockFrames, kMult, kSR, 24, 0, -0.1, 0, upL, upR, quantizer, nullptr, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(blk != nullptr);
        quantap_dsp_block_set_loudness(blk, 0ULL);
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomPrimed, 1);
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomGain, 1.0);
        quantap_dsp_block_set_loudness(blk, 1ULL << 48);
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomRampLeft, 882);

        std::vector<float> src(static_cast<size_t>(kBlockFrames * 2), 0.25f);
        std::vector<uint8_t> packed(static_cast<size_t>(kBlockFrames * kMult * 6), 0);
        for (int b = 0; b < 4; ++b) {
            quantap_dsp_block_process(blk, src.data(), packed.data(), nullptr, 0, 0, nullptr, nullptr, nullptr);
        }
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomRampLeft, 0);
        QUANTAP_NATIVE_EXPECT(std::abs(blk->ispHeadroomGain - 0.7079457843841379) < 1e-12);

        quantap_dsp_block_set_loudness(blk, 0ULL);
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomRampLeft, 882);
        for (int b = 0; b < 4; ++b) {
            quantap_dsp_block_process(blk, src.data(), packed.data(), nullptr, 0, 0, nullptr, nullptr, nullptr);
        }
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomRampLeft, 0);
        QUANTAP_NATIVE_EXPECT_EQ(blk->ispHeadroomGain, 1.0);

        quantap_dsp_block_destroy(blk);
        quantap_dsp_quantizer_state_destroy(quantizer);
        quantap_interpolator_destroy(upL);
        quantap_interpolator_destroy(upR);
    }

    // 1x transparent path and ZOH hold must leave output bit-identical when bit 48 is set.
    auto runPacked = [&](int mult, int zohHold, bool ispOn) -> std::vector<uint8_t> {
        auto* upL = quantap_interpolator_create(kTaps, kBlockFrames, mult);
        auto* upR = quantap_interpolator_create(kTaps, kBlockFrames, mult);
        auto* quantizer = quantap_dsp_quantizer_create(12345u);
        auto* blk = quantap_dsp_block_create(
            kBlockFrames, mult, kSR, 24, 0, -0.1, 0, upL, upR, quantizer, nullptr, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(blk != nullptr);
        blk->zohHold = zohHold;
        quantap_dsp_block_set_loudness(blk, ispOn ? (1ULL << 48) : 0ULL);
        std::vector<float> src(static_cast<size_t>(kBlockFrames * 2), 0.0f);
        for (int i = 0; i < kBlockFrames; ++i) {
            const float s = 0.5f * std::sin(2.0f * 3.14159265f * 1000.0f * static_cast<float>(i) / static_cast<float>(kSR));
            src[static_cast<size_t>(i * 2)] = s;
            src[static_cast<size_t>(i * 2 + 1)] = -s;
        }
        std::vector<uint8_t> packed(static_cast<size_t>(kBlockFrames * mult * 6), 0);
        quantap_dsp_block_process(blk, src.data(), packed.data(), nullptr, 0, 0, nullptr, nullptr, nullptr);
        quantap_dsp_block_destroy(blk);
        quantap_dsp_quantizer_state_destroy(quantizer);
        quantap_interpolator_destroy(upL);
        quantap_interpolator_destroy(upR);
        return packed;
    };
    QUANTAP_NATIVE_EXPECT(runPacked(1, 0, false) == runPacked(1, 0, true));
    QUANTAP_NATIVE_EXPECT(runPacked(kMult, 1, false) == runPacked(kMult, 1, true));
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPLoudnessTests) {
    testCodePackAndClamp();
    testOffAndFlatAreBitExact();
    testISO226ResponseAndHeadroomAcrossRates();
    testClickFreeFadeAndSlew();
    testMidActiveSlew();
    testHeadroomCoversDCAndUltrasonic192kHz();
    testFourBandPresenceAndHighShelfActiveAcrossRates();
    testDSP64BitGainAndBalanceUpperBitsIgnoredByLoudness();
    testDSPBlockGainBalancePrimeLinearRampAndDCBlocker();
    testDSPBlockPreOutGainPeaksPreserved();
    testISPHeadroomPassesInterSamplePeaksWithoutLimiting();
}
