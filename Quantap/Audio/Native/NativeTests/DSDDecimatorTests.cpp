#include "NativeTestAssert.hpp"

#include "File/AudioDecoder.hpp"
#include "File/DSDDecimator.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

using namespace quantap::file;

constexpr double kPi = 3.14159265358979323846;

std::vector<uint8_t> generateSDM2Sine(uint32_t dsdRate, double freqHz, double amp, size_t numBytes) {
    std::vector<uint8_t> out(numBytes, 0);
    double int1 = 0.0;
    double int2 = 0.0;
    double prev = -1.0;
    size_t sampleIdx = 0;
    for (size_t b = 0; b < numBytes; ++b) {
        uint8_t byte = 0;
        for (uint32_t bit = 0; bit < 8u; ++bit) {
            const double t = static_cast<double>(sampleIdx++) / static_cast<double>(dsdRate);
            const double x = amp * std::sin(2.0 * kPi * freqHz * t);
            int1 += 0.5 * (x - prev);
            int2 += 0.5 * (int1 - prev);
            const bool one = int2 >= 0.0;
            prev = one ? 1.0 : -1.0;
            if (one) {
                byte |= static_cast<uint8_t>(1u << (7u - bit));
            }
        }
        out[b] = byte;
    }
    return out;
}

void testBesselI0AndUnityDCGain() {
    QUANTAP_NATIVE_EXPECT(std::abs(besselI0(0.0) - 1.0) < 1e-15);
    QUANTAP_NATIVE_EXPECT(std::abs(besselI0(1.0) - 1.2660658777520084) < 1e-14);

    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    DSDDecimator dec(kDSDRate, kRatio, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(dec.byteTaps(), 128u);
    QUANTAP_NATIVE_EXPECT_EQ(dec.halfTaps(), 64u);

    const std::vector<uint8_t> allOnes(512u, 0xFFu);
    double outPos = 0.0;
    for (size_t i = 0; i < 256u; ++i) {
        outPos = dec.stepChannel(0u, allOnes.data() + i * 2u, 2u);
    }
    QUANTAP_NATIVE_EXPECT(std::abs(outPos - 1.0) < 1e-12);

    dec.reset();
    const std::vector<uint8_t> allZeros(512u, 0x00u);
    double outNeg = 0.0;
    for (size_t i = 0; i < 256u; ++i) {
        outNeg = dec.stepChannel(0u, allZeros.data() + i * 2u, 2u);
    }
    QUANTAP_NATIVE_EXPECT(std::abs(outNeg + 1.0) < 1e-12);
}

void testReverseDSDBitsBlockMatchesScalar() {
    std::vector<uint8_t> src(257u);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    const size_t lengths[] = {0u, 1u, 2u, 15u, 16u, 17u, 31u, 32u, 33u, 255u, 256u, 257u};
    for (size_t len : lengths) {
        std::vector<uint8_t> dst(len, 0xCCu);
        reverseDSDBitsBlock(dst.data(), src.data(), len);
        for (size_t i = 0; i < len; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(dst[i], reverseDSDBits(src[i]));
        }
        // Verify in-place reversal for odd and vector lengths.
        std::vector<uint8_t> inplace(src.begin(), src.begin() + static_cast<ptrdiff_t>(len));
        reverseDSDBitsBlock(inplace.data(), inplace.data(), len);
        for (size_t i = 0; i < len; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(inplace[i], reverseDSDBits(src[i]));
        }
    }
}

void testKaiser15SineSNRAnd100kHzStopband() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    constexpr uint32_t kPCMRate = kDSDRate / kRatio;
    // 1764 PCM frames = exactly 10 cycles of 1000 Hz at 176400 Hz (zero window leakage).
    constexpr size_t kStart = 256u;
    constexpr size_t kWindow = 1764u * 2u; // 20 exact cycles.
    constexpr uint64_t kFrames = kStart + kWindow + 64u;
    constexpr size_t kNumBytes = kFrames * 2u;

    const auto sine1k = generateSDM2Sine(kDSDRate, 1000.0, 0.5, kNumBytes);
    DSDDecimator dec(kDSDRate, kRatio, 2u);
    std::vector<int32_t> pcm(kFrames * 2u, 0);
    dec.processStereoBlock(sine1k.data(), sine1k.data(), kFrames, pcm.data());

    const size_t end = kStart + kWindow;
    double sum = 0.0;
    double sumCos = 0.0;
    double sumSin = 0.0;
    for (size_t i = kStart; i < end; ++i) {
        const double s = static_cast<double>(pcm[i * 2u] >> 8) / 8388607.0;
        const double ph = 2.0 * kPi * 1000.0 * static_cast<double>(i) / static_cast<double>(kPCMRate);
        sum += s;
        sumCos += s * std::cos(ph);
        sumSin += s * std::sin(ph);
    }
    const double dc = sum / static_cast<double>(kWindow);
    const double a = (2.0 * sumCos) / static_cast<double>(kWindow);
    const double b = (2.0 * sumSin) / static_cast<double>(kWindow);
    const double amp = std::hypot(a, b);
    double sigPow = 0.0;
    double errPow = 0.0;
    for (size_t i = kStart; i < end; ++i) {
        const double s = static_cast<double>(pcm[i * 2u] >> 8) / 8388607.0;
        const double ph = 2.0 * kPi * 1000.0 * static_cast<double>(i) / static_cast<double>(kPCMRate);
        const double fit = a * std::cos(ph) + b * std::sin(ph);
        const double err = s - fit - dc;
        sigPow += fit * fit;
        errPow += err * err;
    }
    const double snrDb = errPow > 0.0 ? 10.0 * std::log10(sigPow / errPow) : 140.0;
    std::printf("DSDDecimatorTests: 1kHz SDM amp=%.6f dc=%.6g SNR=%.2f dB\n", amp, dc, snrDb);
    QUANTAP_NATIVE_EXPECT(std::abs(dc) < 0.002);
    QUANTAP_NATIVE_EXPECT(std::abs(amp - 0.5) < 0.02);
    QUANTAP_NATIVE_EXPECT(snrDb > 55.0);

    // Measure exact FIR stopband rejection at 100 kHz via impulse response DFT (single-bit step).
    dec.reset();
    const uint32_t byteTaps = dec.byteTaps();
    const size_t totalBits = static_cast<size_t>(byteTaps) * 8u;
    std::vector<double> coeffs(totalBits, 0.0);
    // Recover per-bit weights directly from stepChannel by flipping one bit against all-zeros.
    std::vector<uint8_t> zeros(byteTaps, 0x00u);
    const double baseZero = dec.stepChannel(0u, zeros.data(), byteTaps);
    for (uint32_t tap = 0u; tap < byteTaps; ++tap) {
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            zeros[tap] = static_cast<uint8_t>(1u << (7u - bit));
            const double val = dec.stepChannel(0u, zeros.data(), byteTaps);
            zeros[tap] = 0x00u;
            coeffs[static_cast<size_t>(tap) * 8u + bit] = 0.5 * (val - baseZero);
        }
    }
    double re100k = 0.0;
    double im100k = 0.0;
    double re50k = 0.0;
    double im50k = 0.0;
    for (size_t n = 0u; n < totalBits; ++n) {
        const double w100 = 2.0 * kPi * 100000.0 * static_cast<double>(n) / static_cast<double>(kDSDRate);
        const double w50 = 2.0 * kPi * 50000.0 * static_cast<double>(n) / static_cast<double>(kDSDRate);
        re100k += coeffs[n] * std::cos(w100);
        im100k += coeffs[n] * std::sin(w100);
        re50k += coeffs[n] * std::cos(w50);
        im50k += coeffs[n] * std::sin(w50);
    }
    const double mag100k = std::hypot(re100k, im100k);
    const double mag50k = std::hypot(re50k, im50k);
    const double db100k = 20.0 * std::log10(std::max(mag100k, 1e-12));
    const double db50k = 20.0 * std::log10(std::max(mag50k, 1e-12));
    std::printf("DSDDecimatorTests: FIR stopband 50kHz=%.2f dB, 100kHz=%.2f dB\n", db50k, db100k);
    QUANTAP_NATIVE_EXPECT(db50k < -140.0);
    QUANTAP_NATIVE_EXPECT(db100k < -140.0);

    // Also run an exact integer-period 100.8 kHz (2822400/28) 1-bit square wave through stepChannel.
    dec.reset();
    std::vector<uint8_t> sqExact(kNumBytes, 0u);
    size_t bitIdx = 0u;
    for (size_t b = 0u; b < kNumBytes; ++b) {
        uint8_t byte = 0u;
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            if ((bitIdx % 28u) < 14u) {
                byte |= static_cast<uint8_t>(1u << (7u - bit));
            }
            ++bitIdx;
        }
        sqExact[b] = byte;
    }
    double maxAbs = 0.0;
    for (uint64_t f = 0u; f < kFrames; ++f) {
        const double y = dec.stepChannel(0u, sqExact.data() + f * 2u, 2u);
        if (f >= kStart && f < end) {
            maxAbs = std::max(maxAbs, std::abs(y));
        }
    }
    const double sqStopDb = maxAbs > 0.0 ? 20.0 * std::log10(maxAbs) : -200.0;
    std::printf("DSDDecimatorTests: 100.8kHz exact square max=%.3e stopband=%.2f dB\n", maxAbs, sqStopDb);
    QUANTAP_NATIVE_EXPECT(sqStopDb < -140.0);

    // Also verify DSD256/DSD512 tap lengths construct cleanly.
    DSDDecimator dec256(11289600u, 32u, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(dec256.byteTaps(), 256u);
    QUANTAP_NATIVE_EXPECT_EQ(dec256.halfTaps(), 128u);
    DSDDecimator dec512(22579200u, 64u, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(dec512.byteTaps(), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(dec512.halfTaps(), 256u);
}

void testStereoAndMonoBlocksMatchScalarWithinTPDF() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    constexpr uint64_t kFrames = 600u; // Crosses kBlockChunkFrames (256) boundary twice.
    constexpr size_t kNumBytes = kFrames * 2u;

    const auto ch0 = generateSDM2Sine(kDSDRate, 1000.0, 0.45, kNumBytes);
    const auto ch1 = generateSDM2Sine(kDSDRate, 3000.0, 0.35, kNumBytes);

    DSDDecimator scalarDec(kDSDRate, kRatio, 2u);
    std::vector<int32_t> scalarPCM(kFrames * 2u, 0);
    for (uint64_t f = 0u; f < kFrames; ++f) {
        const double l = scalarDec.stepChannel(0u, ch0.data() + f * 2u, 2u);
        const double r = scalarDec.stepChannel(1u, ch1.data() + f * 2u, 2u);
        scalarPCM[f * 2u] = floatToLeftJustifiedS24(l);
        scalarPCM[f * 2u + 1u] = floatToLeftJustifiedS24(r);
    }

    DSDDecimator batchDec(kDSDRate, kRatio, 2u);
    std::vector<int32_t> batchPCM(kFrames * 2u, 0);
    batchDec.processStereoBlock(ch0.data(), ch1.data(), kFrames, batchPCM.data());

    for (size_t i = 0; i < scalarPCM.size(); ++i) {
        const int32_t sVal = scalarPCM[i] >> 8;
        const int32_t bVal = batchPCM[i] >> 8;
        const int32_t diff = std::abs(sVal - bVal);
        QUANTAP_NATIVE_EXPECT(diff <= 2); // ±1 LSB TPDF + rounding tie.
    }

    // Reset must reproduce identical dithered output deterministically.
    batchDec.reset();
    std::vector<int32_t> repeatPCM(kFrames * 2u, 0);
    batchDec.processStereoBlock(ch0.data(), ch1.data(), kFrames, repeatPCM.data());
    QUANTAP_NATIVE_EXPECT(batchPCM == repeatPCM);

    DSDDecimator monoDec(kDSDRate, kRatio, 1u);
    std::vector<int32_t> monoPCM(kFrames, 0);
    monoDec.processMonoBlock(ch0.data(), kFrames, monoPCM.data());
    for (uint64_t f = 0u; f < kFrames; ++f) {
        const int32_t diff = std::abs((scalarPCM[f * 2u] >> 8) - (monoPCM[f] >> 8));
        QUANTAP_NATIVE_EXPECT(diff <= 2);
    }
}

void testCutoffOptionsShapeUltrasonicStopband() {
    constexpr uint32_t kDSD64Rate = 2822400u;
    constexpr uint32_t kDSD128Rate = 5644800u;
    constexpr uint32_t kRatio = 16u;
    constexpr size_t kOutFrames = 512u;
    constexpr size_t kSkipFrames = 128u;
    constexpr size_t kBytesPerStep = kRatio / 8u;

    DSDDecimator auto64(kDSD64Rate, kRatio, 1u, 0, 0);
    DSDDecimator auto128(kDSD128Rate, kRatio, 1u, 0, 0);
    QUANTAP_NATIVE_EXPECT(std::abs(auto64.cutoffHz() - 32000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(auto128.cutoffHz() - 45000.0) < 1e-6);

    DSDDecimator lp30(kDSD64Rate, kRatio, 1u, 30000, 0);
    DSDDecimator lp50(kDSD64Rate, kRatio, 1u, 50000, 0);
    DSDDecimator lp70(kDSD64Rate, kRatio, 1u, 70000, 0);
    QUANTAP_NATIVE_EXPECT(std::abs(lp30.cutoffHz() - 30000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(lp50.cutoffHz() - 50000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(lp70.cutoffHz() - 70000.0) < 1e-6);

    // Negative encodes minimum-phase (-1 = Auto, -freq = cutoff Hz); out-of-range cutoffs clamp to [20k, 0.42*pcmRate].
    DSDDecimator lpNeg(kDSD64Rate, kRatio, 1u, -5000, 0);
    DSDDecimator lpNegAuto(kDSD64Rate, kRatio, 1u, -1, 0);
    DSDDecimator lpLow(kDSD64Rate, kRatio, 1u, 5000, 0);
    DSDDecimator lpHigh88k(kDSD64Rate, 32u, 1u, 70000, 0);
    QUANTAP_NATIVE_EXPECT(lpNeg.minimumPhase());
    QUANTAP_NATIVE_EXPECT(std::abs(lpNeg.cutoffHz() - 20000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(lpNegAuto.minimumPhase());
    QUANTAP_NATIVE_EXPECT(std::abs(lpNegAuto.cutoffHz() - 32000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(lpLow.cutoffHz() - 20000.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::abs(lpHigh88k.cutoffHz() - (88200.0 * 0.42)) < 1e-6);

    // 1 kHz passband must stay at unity for both 30 kHz and 70 kHz cutoffs.
    const auto sine1k = generateSDM2Sine(kDSD64Rate, 1000.0, 0.5, kOutFrames * kBytesPerStep);
    double rms1k30 = 0.0;
    double rms1k70 = 0.0;
    for (size_t f = 0; f < kOutFrames; ++f) {
        const double y30 = lp30.stepChannel(0u, sine1k.data() + f * kBytesPerStep, kBytesPerStep);
        const double y70 = lp70.stepChannel(0u, sine1k.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            rms1k30 += y30 * y30;
            rms1k70 += y70 * y70;
        }
    }
    const double n = static_cast<double>(kOutFrames - kSkipFrames);
    rms1k30 = std::sqrt(rms1k30 / n);
    rms1k70 = std::sqrt(rms1k70 / n);
    QUANTAP_NATIVE_EXPECT(std::abs(20.0 * std::log10(rms1k30 / rms1k70)) < 0.2);

    // 40 kHz ultrasonic tone must be attenuated significantly more by 30 kHz than by 70 kHz.
    lp30.reset();
    lp70.reset();
    const auto sine40k = generateSDM2Sine(kDSD64Rate, 40000.0, 0.4, kOutFrames * kBytesPerStep);
    double rms40k30 = 0.0;
    double rms40k70 = 0.0;
    for (size_t f = 0; f < kOutFrames; ++f) {
        const double y30 = lp30.stepChannel(0u, sine40k.data() + f * kBytesPerStep, kBytesPerStep);
        const double y70 = lp70.stepChannel(0u, sine40k.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            rms40k30 += y30 * y30;
            rms40k70 += y70 * y70;
        }
    }
    rms40k30 = std::sqrt(rms40k30 / n);
    rms40k70 = std::sqrt(rms40k70 / n);
    const double attenDiffDb = 20.0 * std::log10(std::max(rms40k70, 1e-12) / std::max(rms40k30, 1e-12));
    QUANTAP_NATIVE_EXPECT(attenDiffDb > 10.0);
}

void testGainBoostScalesOutputAndClampsSafely() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    constexpr size_t kOutFrames = 512u;
    constexpr size_t kSkipFrames = 128u;
    constexpr size_t kBytesPerStep = kRatio / 8u;

    const auto quietSine = generateSDM2Sine(kDSDRate, 1000.0, 0.25, kOutFrames * kBytesPerStep);
    DSDDecimator dec0(kDSDRate, kRatio, 1u, 0, 0);
    DSDDecimator dec3(kDSDRate, kRatio, 1u, 0, 3);
    DSDDecimator dec6(kDSDRate, kRatio, 1u, 0, 6);
    QUANTAP_NATIVE_EXPECT_EQ(dec0.gainDb(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(dec3.gainDb(), 3);
    QUANTAP_NATIVE_EXPECT_EQ(dec6.gainDb(), 6);

    double rms0 = 0.0;
    double rms3 = 0.0;
    double rms6 = 0.0;
    for (size_t f = 0; f < kOutFrames; ++f) {
        const double y0 = dec0.stepChannel(0u, quietSine.data() + f * kBytesPerStep, kBytesPerStep);
        const double y3 = dec3.stepChannel(0u, quietSine.data() + f * kBytesPerStep, kBytesPerStep);
        const double y6 = dec6.stepChannel(0u, quietSine.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            rms0 += y0 * y0;
            rms3 += y3 * y3;
            rms6 += y6 * y6;
        }
    }
    const double n = static_cast<double>(kOutFrames - kSkipFrames);
    const double db3 = 20.0 * std::log10(std::sqrt(rms3 / n) / std::sqrt(rms0 / n));
    const double db6 = 20.0 * std::log10(std::sqrt(rms6 / n) / std::sqrt(rms0 / n));
    QUANTAP_NATIVE_EXPECT(std::abs(db3 - 3.0) < 0.2);
    QUANTAP_NATIVE_EXPECT(std::abs(db6 - 6.0) < 0.2);

    // Full-scale DC with +6 dB gain must clamp cleanly in S24 without wrap-around.
    const std::vector<uint8_t> allOnes(kOutFrames * kBytesPerStep, 0xFFu);
    std::vector<int32_t> outPos(kOutFrames, 0);
    dec6.reset();
    dec6.processMonoBlock(allOnes.data(), kOutFrames, outPos.data());
    QUANTAP_NATIVE_EXPECT(outPos.back() > 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPos.back(), 0x7FFFFF00);

    const std::vector<uint8_t> allZeros(kOutFrames * kBytesPerStep, 0x00u);
    std::vector<int32_t> outNeg(kOutFrames, 0);
    dec6.reset();
    dec6.processMonoBlock(allZeros.data(), kOutFrames, outNeg.data());
    QUANTAP_NATIVE_EXPECT(outNeg.back() < 0);

    // Out-of-range gains clamp to [0, 6] dB.
    DSDDecimator decNeg(kDSDRate, kRatio, 1u, 0, -6);
    DSDDecimator decOver(kDSDRate, kRatio, 1u, 0, 12);
    QUANTAP_NATIVE_EXPECT_EQ(decNeg.gainDb(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(decOver.gainDb(), 6);

    // Global DSD->PCM decoder config clamps cleanly and round-trips (negative = minimum-phase).
    setDSDPCMConfig(-1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), -1);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 0);
    setDSDPCMConfig(-100, -3);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), -20000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 0);
    setDSDPCMConfig(-150000, 3);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), -100000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 3);
    setDSDPCMConfig(std::numeric_limits<int32_t>::min(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), -100000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 0);
    setDSDPCMConfig(10000, 12);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), 20000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 6);
    setDSDPCMConfig(150000, 3);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), 100000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 3);
    setDSDPCMConfig(50000, 6);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMLowPassHz(), 50000);
    QUANTAP_NATIVE_EXPECT_EQ(dsdPCMGainDb(), 6);
    setDSDPCMConfig(0, 0);
}

void testMinimumPhaseAndFullPrecision32() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    constexpr uint32_t kBytesPerStep = kRatio / 8u;
    constexpr uint64_t kOutFrames = 512u;

    DSDDecimator decLin(kDSDRate, kRatio, 2u, 0, 0);
    DSDDecimator decMin(kDSDRate, kRatio, 2u, -1, 0);
    QUANTAP_NATIVE_EXPECT(!decLin.minimumPhase());
    QUANTAP_NATIVE_EXPECT(decMin.minimumPhase());
    QUANTAP_NATIVE_EXPECT(std::abs(decMin.cutoffHz() - decLin.cutoffHz()) < 1e-6);

    // Minimum-phase DC unity gain check on all-ones stream.
    const std::vector<uint8_t> allOnes(kOutFrames * kBytesPerStep, 0xFFu);
    std::vector<int32_t> outMin(kOutFrames * 2u, 0);
    decMin.setFullPrecision32(true);
    QUANTAP_NATIVE_EXPECT(decMin.fullPrecision32());
    decMin.processStereoBlock(allOnes.data(), allOnes.data(), kOutFrames, outMin.data());
    const int32_t settledL = outMin[(kOutFrames - 1u) * 2u];
    const int32_t settledR = outMin[(kOutFrames - 1u) * 2u + 1u];
    QUANTAP_NATIVE_EXPECT_EQ(settledL, settledR);
    QUANTAP_NATIVE_EXPECT(settledL > 2147000000);

    // Full-precision 32-bit quantizer preserves >160 dB dynamic range without dither floor.
    const double small = 1e-8; // -160 dBFS
    const int32_t q32 = quantizeToS32(small);
    const double recovered = static_cast<double>(q32) / 2147483647.0;
    const double err = std::abs(recovered - small);
    QUANTAP_NATIVE_EXPECT(q32 > 0);
    QUANTAP_NATIVE_EXPECT(err < 1e-9);
}

void testMinimumPhaseEnergySNRAndParity() {
    constexpr uint32_t kDSDRate = 2822400u;
    constexpr uint32_t kRatio = 16u;
    constexpr uint32_t kBytesPerStep = kRatio / 8u;
    constexpr uint64_t kOutFrames = 512u;
    constexpr uint64_t kSkipFrames = 128u;

    // 1. Step-response energy localization: min-phase rises faster than linear-phase (less pre-ringing).
    DSDDecimator decLinStep(kDSDRate, kRatio, 1u, 0, 0);
    DSDDecimator decMinStep(kDSDRate, kRatio, 1u, -1, 0);
    const std::vector<uint8_t> step(64u * kBytesPerStep, 0xFFu);
    int64_t linRiseFrame = -1;
    int64_t minRiseFrame = -1;
    for (uint64_t f = 0u; f < 64u; ++f) {
        const double yLin = decLinStep.stepChannel(0u, step.data() + f * kBytesPerStep, kBytesPerStep);
        const double yMin = decMinStep.stepChannel(0u, step.data() + f * kBytesPerStep, kBytesPerStep);
        if (linRiseFrame < 0 && yLin > 0.5) linRiseFrame = static_cast<int64_t>(f);
        if (minRiseFrame < 0 && yMin > 0.5) minRiseFrame = static_cast<int64_t>(f);
    }
    QUANTAP_NATIVE_EXPECT(minRiseFrame >= 0 && linRiseFrame >= 0);
    QUANTAP_NATIVE_EXPECT(minRiseFrame < linRiseFrame);

    // 2. Minimum-phase preserves 1 kHz SDM sine SNR (>55 dB) and 100 kHz stopband rejection (<-120 dB).
    DSDDecimator decMinSNR(kDSDRate, kRatio, 1u, -1, 0);
    const auto sine1k = generateSDM2Sine(kDSDRate, 1000.0, 0.5, kOutFrames * kBytesPerStep);
    double sigSq = 0.0;
    double errSq = 0.0;
    for (uint64_t f = 0u; f < kOutFrames; ++f) {
        const double y = decMinSNR.stepChannel(0u, sine1k.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            sigSq += y * y;
        }
    }
    const double pcmRate = static_cast<double>(kDSDRate) / static_cast<double>(kRatio);
    const size_t nFit = static_cast<size_t>(kOutFrames - kSkipFrames);
    std::vector<double> ys(nFit, 0.0);
    decMinSNR.reset();
    for (uint64_t f = 0u; f < kOutFrames; ++f) {
        const double y = decMinSNR.stepChannel(0u, sine1k.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            ys[static_cast<size_t>(f - kSkipFrames)] = y;
        }
    }
    double sumC = 0.0, sumS = 0.0, sumCC = 0.0, sumSS = 0.0, sumCS = 0.0;
    constexpr double kTwoPi = 6.28318530717958647692;
    for (size_t i = 0; i < nFit; ++i) {
        const double ph = kTwoPi * 1000.0 * static_cast<double>(i) / pcmRate;
        const double c = std::cos(ph);
        const double s = std::sin(ph);
        sumC += ys[i] * c;
        sumS += ys[i] * s;
        sumCC += c * c;
        sumSS += s * s;
        sumCS += c * s;
    }
    const double det = sumCC * sumSS - sumCS * sumCS;
    const double aC = (sumC * sumSS - sumS * sumCS) / det;
    const double aS = (sumS * sumCC - sumC * sumCS) / det;
    sigSq = 0.0;
    for (size_t i = 0; i < nFit; ++i) {
        const double ph = kTwoPi * 1000.0 * static_cast<double>(i) / pcmRate;
        const double fit = aC * std::cos(ph) + aS * std::sin(ph);
        const double e = ys[i] - fit;
        sigSq += fit * fit;
        errSq += e * e;
    }
    const double snrDb = 10.0 * std::log10(sigSq / std::max(errSq, 1e-30));
    QUANTAP_NATIVE_EXPECT(snrDb > 55.0);

    // 100.8 kHz exact square wave (14 ones, 14 zeros) must stay strongly attenuated.
    std::vector<uint8_t> sq100k(kOutFrames * kBytesPerStep, 0u);
    for (size_t bit = 0; bit < sq100k.size() * 8u; ++bit) {
        if ((bit % 28u) < 14u) {
            sq100k[bit / 8u] |= static_cast<uint8_t>(1u << (7u - (bit & 7u)));
        }
    }
    decMinSNR.reset();
    double maxSq = 0.0;
    for (uint64_t f = 0u; f < kOutFrames; ++f) {
        const double y = decMinSNR.stepChannel(0u, sq100k.data() + f * kBytesPerStep, kBytesPerStep);
        if (f >= kSkipFrames) {
            maxSq = std::max(maxSq, std::abs(y));
        }
    }
    QUANTAP_NATIVE_EXPECT(maxSq < 1e-6);

    // 3. Minimum-phase stereo NEON block matches scalar stepChannel bit-for-bit in 32-bit mode
    //    and mono block matches left channel.
    const auto left = generateSDM2Sine(kDSDRate, 1000.0, 0.5, kOutFrames * kBytesPerStep);
    const auto right = generateSDM2Sine(kDSDRate, 2500.0, 0.4, kOutFrames * kBytesPerStep);
    DSDDecimator decScalarL(kDSDRate, kRatio, 1u, -1, 0);
    DSDDecimator decScalarR(kDSDRate, kRatio, 1u, -1, 0);
    DSDDecimator decStereo(kDSDRate, kRatio, 2u, -1, 0);
    DSDDecimator decMono(kDSDRate, kRatio, 1u, -1, 0);
    decStereo.setFullPrecision32(true);
    decMono.setFullPrecision32(true);
    std::vector<int32_t> outStereo(kOutFrames * 2u, 0);
    std::vector<int32_t> outMono(kOutFrames, 0);
    decStereo.processStereoBlock(left.data(), right.data(), kOutFrames, outStereo.data());
    decMono.processMonoBlock(left.data(), kOutFrames, outMono.data());
    for (uint64_t f = 0u; f < kOutFrames; ++f) {
        const int32_t expL = quantizeToS32(decScalarL.stepChannel(0u, left.data() + f * kBytesPerStep, kBytesPerStep));
        const int32_t expR = quantizeToS32(decScalarR.stepChannel(0u, right.data() + f * kBytesPerStep, kBytesPerStep));
        QUANTAP_NATIVE_EXPECT_EQ(outStereo[f * 2u], expL);
        QUANTAP_NATIVE_EXPECT_EQ(outStereo[f * 2u + 1u], expR);
        QUANTAP_NATIVE_EXPECT_EQ(outMono[f], expL);
    }

    // 4. Minimum-phase 24-bit dithered stereo block stays within ±2 LSB of scalar reference.
    decStereo.reset();
    decStereo.setFullPrecision32(false);
    decScalarL.reset();
    decScalarR.reset();
    decStereo.processStereoBlock(left.data(), right.data(), kOutFrames, outStereo.data());
    for (uint64_t f = 0u; f < kOutFrames; ++f) {
        const double refL = decScalarL.stepChannel(0u, left.data() + f * kBytesPerStep, kBytesPerStep);
        const double refR = decScalarR.stepChannel(0u, right.data() + f * kBytesPerStep, kBytesPerStep);
        const double gotL = static_cast<double>(outStereo[f * 2u] >> 8) / 8388607.0;
        const double gotR = static_cast<double>(outStereo[f * 2u + 1u] >> 8) / 8388607.0;
        QUANTAP_NATIVE_EXPECT(std::abs(gotL - refL) < (3.0 / 8388607.0));
        QUANTAP_NATIVE_EXPECT(std::abs(gotR - refR) < (3.0 / 8388607.0));
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSDDecimatorTests) {
    testBesselI0AndUnityDCGain();
    testReverseDSDBitsBlockMatchesScalar();
    testKaiser15SineSNRAnd100kHzStopband();
    testStereoAndMonoBlocksMatchScalarWithinTPDF();
    testCutoffOptionsShapeUltrasonicStopband();
    testGainBoostScalesOutputAndClampsSafely();
    testMinimumPhaseAndFullPrecision32();
    testMinimumPhaseEnergySNRAndParity();
}
