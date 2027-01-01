#include "DSPBlockInternal.hpp"
#include "DSPParameterPresentationBridge.h"
#include "DSPOverlapTestSupport.hpp"
#include "HPSSDSP.hpp"
#include "HPSSOverlap.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <vector>

extern "C" void quantap_hpss_overlap_set_test_serial(int on);
extern "C" int quantap_hpss_overlap_worker_live_for_test(void);
extern "C" int quantap_hpss_overlap_posts_for_test(void);

namespace {

constexpr int kBlock = 64;

void expectMedians(const HPSSDSP& serial, const HPSSDSP& over) {
    const int n = serial.bins();
    QUANTAP_NATIVE_EXPECT_EQ(over.bins(), n);
    if (n <= 0) return;
    QUANTAP_NATIVE_EXPECT(std::memcmp(serial.lastHarmonicMedians(), over.lastHarmonicMedians(), (size_t)n * sizeof(double)) == 0);
}

void expectFill(int frames) {
    HPSSDSP sL(kBlock), sR(kBlock), oL(kBlock), oR(kBlock);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    std::vector<double> smL((size_t)frames), smR((size_t)frames), omL((size_t)frames), omR((size_t)frames);
    for (int pass = 0; pass < 10; ++pass) {
        quantap::native_test::fillOverlapInput(inL, inR, pass);
        sL.fillMix(inL.data(), frames, smL.data());
        sR.fillMix(inR.data(), frames, smR.data());
        for (int i = 0; i < frames; ++i) {
            const double m = std::max(smL[(size_t)i], smR[(size_t)i]);
            smL[(size_t)i] = m;
            smR[(size_t)i] = m;
        }
        quantap_hpss_fill_mix_pair(&oL, &oR, inL.data(), inR.data(), frames, omL.data(), omR.data());
        QUANTAP_NATIVE_EXPECT(std::memcmp(smL.data(), omL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(smR.data(), omR.data(), (size_t)frames * sizeof(double)) == 0);
    }
    expectMedians(sL, oL);
    expectMedians(sR, oR);
}

void expectSplit(int frames) {
    HPSSDSP sL(kBlock), sR(kBlock), oL(kBlock), oR(kBlock);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    std::vector<double> shL((size_t)frames), spL((size_t)frames), shR((size_t)frames), spR((size_t)frames);
    std::vector<double> ohL((size_t)frames), opL((size_t)frames), ohR((size_t)frames), opR((size_t)frames);
    for (int pass = 0; pass < 10; ++pass) {
        quantap::native_test::fillOverlapInput(inL, inR, pass);
        sL.split(inL.data(), frames, shL.data(), spL.data(), nullptr);
        sR.split(inR.data(), frames, shR.data(), spR.data(), nullptr);
        quantap_hpss_split_pair(
            &oL, &oR, inL.data(), inR.data(), frames, ohL.data(), opL.data(), ohR.data(), opR.data());
        QUANTAP_NATIVE_EXPECT(std::memcmp(shL.data(), ohL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(spL.data(), opL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(shR.data(), ohR.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(spR.data(), opR.data(), (size_t)frames * sizeof(double)) == 0);
    }
    expectMedians(sL, oL);
    expectMedians(sR, oR);
}

void expectSharedInput() {
    constexpr int frames = 8;
    HPSSDSP sL(kBlock), sR(kBlock), oL(kBlock), oR(kBlock);
    std::vector<double> in((size_t)frames), smL((size_t)frames), smR((size_t)frames), omL((size_t)frames), omR((size_t)frames);
    for (int i = 0; i < frames; ++i) in[(size_t)i] = 0.3 * std::sin(0.2 * i);
    sL.fillMix(in.data(), frames, smL.data());
    sR.fillMix(in.data(), frames, smR.data());
    const int posts = quantap_hpss_overlap_posts_for_test();
    quantap_hpss_fill_mix_pair(&oL, &oR, in.data(), in.data(), frames, omL.data(), omR.data());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_overlap_posts_for_test(), posts);
    QUANTAP_NATIVE_EXPECT(std::memcmp(smL.data(), omL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(smR.data(), omR.data(), (size_t)frames * sizeof(double)) == 0);
    expectMedians(sL, oL);
    expectMedians(sR, oR);
}

void expectSameEngine() {
    constexpr int frames = 8;
    HPSSDSP serial(kBlock), over(kBlock);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    quantap::native_test::fillOverlapInput(inL, inR, 1);
    std::vector<double> smL((size_t)frames), smR((size_t)frames), omL((size_t)frames), omR((size_t)frames);
    serial.fillMix(inL.data(), frames, smL.data());
    serial.fillMix(inR.data(), frames, smR.data());
    for (int i = 0; i < frames; ++i) {
        const double m = std::max(smL[(size_t)i], smR[(size_t)i]);
        smL[(size_t)i] = m;
        smR[(size_t)i] = m;
    }
    const int posts = quantap_hpss_overlap_posts_for_test();
    quantap_hpss_fill_mix_pair(&over, &over, inL.data(), inR.data(), frames, omL.data(), omR.data());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_overlap_posts_for_test(), posts);
    QUANTAP_NATIVE_EXPECT(std::memcmp(smL.data(), omL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(smR.data(), omR.data(), (size_t)frames * sizeof(double)) == 0);
    expectMedians(serial, over);
}

void testOverlapMatchesSerial() {
    quantap_hpss_overlap_prepare();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_overlap_worker_live_for_test(), 1);
    const int lengths[] = {1, 32, 33, 64};
    quantap::native_test::expectOverlapMatchesSerialWithFTZ(
        nullptr,
        quantap_hpss_overlap_set_test_serial,
        quantap_hpss_overlap_posts_for_test,
        [&]() {
            for (int n : lengths) {
                expectFill(n);
                expectSplit(n);
            }
        });
    expectSharedInput();
    expectSameEngine();

    {
        constexpr int frames = 32;
        HPSSDSP sL(kBlock), sR(kBlock), oL(kBlock), oR(kBlock);
        std::vector<double> inL((size_t)frames), inR((size_t)frames);
        quantap::native_test::fillOverlapInput(inL, inR, 3);
        std::vector<double> smL((size_t)frames), smR((size_t)frames), omL((size_t)frames), omR((size_t)frames);
        sL.fillMix(inL.data(), frames, smL.data());
        sR.fillMix(inR.data(), frames, smR.data());
        const int posts = quantap_hpss_overlap_posts_for_test();
        const int posted = quantap_hpss_fill_mix_post(
            &oL, &oR, inL.data(), inR.data(), frames, omL.data(), omR.data());
        QUANTAP_NATIVE_EXPECT_EQ(posted, 1);
        std::vector<double> scratch((size_t)frames);
        for (int i = 0; i < frames; ++i) scratch[(size_t)i] = inL[(size_t)i] + inR[(size_t)i];
        oL.fillMix(inL.data(), frames, omL.data());
        quantap_hpss_fill_wait();
        QUANTAP_NATIVE_EXPECT(quantap_hpss_overlap_posts_for_test() > posts);
        QUANTAP_NATIVE_EXPECT(std::memcmp(smL.data(), omL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(smR.data(), omR.data(), (size_t)frames * sizeof(double)) == 0);
        quantap_hpss_overlap_set_test_serial(1);
        const int held = quantap_hpss_overlap_posts_for_test();
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_hpss_fill_mix_post(&oL, &oR, inL.data(), inR.data(), frames, omL.data(), omR.data()), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_overlap_posts_for_test(), held);
        quantap_hpss_overlap_set_test_serial(0);
    }

    double y = 1.25;
    double z = 2.5;
    quantap_hpss_fill_mix_pair(nullptr, nullptr, &y, &z, 4, &y, &z);
    quantap_hpss_split_pair(nullptr, nullptr, &y, &z, 0, &y, &z, &y, &z);
    HPSSDSP one(kBlock);
    quantap_hpss_fill_mix_pair(&one, &one, &y, &z, 0, &y, &z);
    QUANTAP_NATIVE_EXPECT(y == 1.25);
    QUANTAP_NATIVE_EXPECT(z == 2.5);
}

void testDualWindowOverlapAndMultiResolutionMQT() {
    constexpr int kDualBlock = 1024;
    // 1) Window geometry: dual-window active at >=256, inactive at 64.
    HPSSDSP small(64, 44100.0);
    QUANTAP_NATIVE_EXPECT(!small.dualWindowActive());
    QUANTAP_NATIVE_EXPECT_EQ(small.shortFFTN(), 0);

    HPSSDSP dual(kDualBlock, 44100.0);
    QUANTAP_NATIVE_EXPECT(dual.dualWindowActive());
    QUANTAP_NATIVE_EXPECT_EQ(dual.fftN(), 1024);
    QUANTAP_NATIVE_EXPECT_EQ(dual.hop(), 256);
    QUANTAP_NATIVE_EXPECT_EQ(dual.shortFFTN(), 256);
    QUANTAP_NATIVE_EXPECT_EQ(dual.shortHop(), 64);
    QUANTAP_NATIVE_EXPECT_EQ(dual.shortBins(), 129);
    // High rates (>=176.4 kHz) already have primary 1024-pt windows <=5.8 ms; dual-window disables cleanly on live rate switches.
    dual.setSampleRate(96000.0);
    QUANTAP_NATIVE_EXPECT(dual.dualWindowActive());
    dual.setSampleRate(176400.0);
    QUANTAP_NATIVE_EXPECT(!dual.dualWindowActive());
    dual.setSampleRate(768000.0);
    QUANTAP_NATIVE_EXPECT(!dual.dualWindowActive());
    dual.setSampleRate(48000.0);
    QUANTAP_NATIVE_EXPECT(dual.dualWindowActive());

    // 2) Parallel overlap feeder matches serial bit-for-bit when dual-window is active (1024-pt + 256-pt).
    {
        HPSSDSP sL(kDualBlock, 48000.0), sR(kDualBlock, 48000.0);
        HPSSDSP oL(kDualBlock, 48000.0), oR(kDualBlock, 48000.0);
        std::vector<double> inL(kDualBlock), inR(kDualBlock);
        std::vector<double> smL(kDualBlock), smR(kDualBlock), omL(kDualBlock), omR(kDualBlock);
        std::vector<double> shL(kDualBlock), spL(kDualBlock), shR(kDualBlock), spR(kDualBlock);
        std::vector<double> ohL(kDualBlock), opL(kDualBlock), ohR(kDualBlock), opR(kDualBlock);
        for (int pass = 0; pass < 6; ++pass) {
            quantap::native_test::fillOverlapInput(inL, inR, pass + 10);
            sL.fillMix(inL.data(), kDualBlock, smL.data());
            sR.fillMix(inR.data(), kDualBlock, smR.data());
            for (int i = 0; i < kDualBlock; ++i) {
                const double m = std::max(smL[static_cast<size_t>(i)], smR[static_cast<size_t>(i)]);
                smL[static_cast<size_t>(i)] = m;
                smR[static_cast<size_t>(i)] = m;
            }
            quantap_hpss_fill_mix_pair(&oL, &oR, inL.data(), inR.data(), kDualBlock, omL.data(), omR.data());
            QUANTAP_NATIVE_EXPECT(std::memcmp(smL.data(), omL.data(), kDualBlock * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(smR.data(), omR.data(), kDualBlock * sizeof(double)) == 0);
        }
        sL.reset();
        sR.reset();
        oL.reset();
        oR.reset();
        for (int pass = 0; pass < 4; ++pass) {
            quantap::native_test::fillOverlapInput(inL, inR, pass + 20);
            sL.split(inL.data(), kDualBlock, shL.data(), spL.data(), nullptr);
            sR.split(inR.data(), kDualBlock, shR.data(), spR.data(), nullptr);
            quantap_hpss_split_pair(
                &oL, &oR, inL.data(), inR.data(), kDualBlock, ohL.data(), opL.data(), ohR.data(), opR.data());
            QUANTAP_NATIVE_EXPECT(std::memcmp(shL.data(), ohL.data(), kDualBlock * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(spL.data(), opL.data(), kDualBlock * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(shR.data(), ohR.data(), kDualBlock * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(spR.data(), opR.data(), kDualBlock * sizeof(double)) == 0);
        }
    }

    // 3) HF transient on sustained bass locks on within <=128 samples (<=2 short hops), faster than 256-sample long hop.
    {
        constexpr double sr = 44100.0;
        HPSSDSP hpss(kDualBlock, sr);
        std::vector<double> x(kDualBlock, 0.0), mix(kDualBlock, 0.0);
        int64_t idx = 0;
        double startupMaxMix = 0.0;
        double bassMaxMix = 0.0;
        for (int b = 0; b < 12; ++b) {
            for (int i = 0; i < kDualBlock; ++i) {
                const double t = static_cast<double>(idx++) / sr;
                x[static_cast<size_t>(i)] =
                    0.25 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                    0.15 * std::sin(2.0 * std::numbers::pi * 220.0 * t);
            }
            hpss.fillMix(x.data(), kDualBlock, mix.data());
            if (b == 0) {
                for (int i = 0; i < 256; ++i) startupMaxMix = std::max(startupMaxMix, mix[static_cast<size_t>(i)]);
            }
            if (b >= 8) {
                for (double m : mix) bassMaxMix = std::max(bassMaxMix, m);
            }
        }
        QUANTAP_NATIVE_EXPECT(startupMaxMix < 0.05);
        QUANTAP_NATIVE_EXPECT(bassMaxMix < 0.05);

        // Inject a 2 ms HF cymbal/pluck burst (6-12 kHz) at sample 32; short window (hop=64) catches it by sample 128.
        uint64_t rng = 0x9E3779B97F4A7C15ULL;
        auto nextNoise = [&]() -> double {
            rng ^= rng >> 12;
            rng ^= rng << 25;
            rng ^= rng >> 27;
            return static_cast<double>((rng * 0x2545F4914F6CDD1DULL) >> 11) / 4503599627370496.0 - 1.0;
        };
        double prevNoise = 0.0;
        for (int i = 0; i < kDualBlock; ++i) {
            const double t = static_cast<double>(idx++) / sr;
            double s = 0.25 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                       0.15 * std::sin(2.0 * std::numbers::pi * 220.0 * t);
            if (i >= 32 && i < 120) {
                const double env = 1.0 - static_cast<double>(i - 32) / 88.0;
                const double n = nextNoise();
                const double hp = n - prevNoise; // high-pass emphasizes HF transient
                prevNoise = n;
                s += 0.65 * env * hp;
            }
            x[static_cast<size_t>(i)] = s;
        }
        hpss.fillMix(x.data(), kDualBlock, mix.data());
        double earlyPeak = 0.0;
        for (int i = 0; i < 128; ++i) {
            earlyPeak = std::max(earlyPeak, mix[static_cast<size_t>(i)]);
        }
        QUANTAP_NATIVE_EXPECT(earlyPeak > 0.25);
    }

    // 3b) High rates (192 kHz & 768 kHz) preserve clean steady-tone rejection and band-limited HF transient response.
    for (double sr : {192000.0, 768000.0}) {
        HPSSDSP hpss(kDualBlock, sr);
        QUANTAP_NATIVE_EXPECT(!hpss.dualWindowActive());
        std::vector<double> x(kDualBlock, 0.0), mix(kDualBlock, 0.0);
        int64_t idx = 0;
        const int warmBlocks = static_cast<int>(std::ceil(16.0 * sr / 44100.0));
        double steadyMax = 0.0;
        for (int b = 0; b < warmBlocks; ++b) {
            for (int i = 0; i < kDualBlock; ++i) {
                const double t = static_cast<double>(idx++) / sr;
                x[static_cast<size_t>(i)] =
                    0.25 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                    0.15 * std::sin(2.0 * std::numbers::pi * 220.0 * t) +
                    0.05 * std::sin(2.0 * std::numbers::pi * 3000.0 * t) +
                    0.04 * std::sin(2.0 * std::numbers::pi * 6000.0 * t) +
                    0.03 * std::sin(2.0 * std::numbers::pi * 9000.0 * t);
            }
            hpss.fillMix(x.data(), kDualBlock, mix.data());
            if (b >= warmBlocks - 4) {
                for (double m : mix) steadyMax = std::max(steadyMax, m);
            }
        }
        if (sr <= 192000.0) {
            QUANTAP_NATIVE_EXPECT(steadyMax < 0.01);
        }
        const int burstLen = std::max(64, static_cast<int>(std::llround(0.003 * sr)));
        int burstPos = 0;
        double burstPeak = 0.0;
        const int burstBlocks = std::max(2, (burstLen + kDualBlock) / kDualBlock + 1);
        for (int b = 0; b < burstBlocks; ++b) {
            for (int i = 0; i < kDualBlock; ++i) {
                const double t = static_cast<double>(idx++) / sr;
                double s = 0.25 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                           0.15 * std::sin(2.0 * std::numbers::pi * 220.0 * t) +
                           0.05 * std::sin(2.0 * std::numbers::pi * 3000.0 * t) +
                           0.04 * std::sin(2.0 * std::numbers::pi * 6000.0 * t) +
                           0.03 * std::sin(2.0 * std::numbers::pi * 9000.0 * t);
                if ((b > 0 || i >= 32) && burstPos < burstLen) {
                    const double env = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * burstPos / burstLen));
                    double hf = 0.0;
                    for (int h = 0; h < 12; ++h) {
                        hf += std::sin(2.0 * std::numbers::pi * (4000.0 + h * 1200.0) * t + h * 1.13);
                    }
                    s += 0.15 * env * hf;
                    burstPos += 1;
                }
                x[static_cast<size_t>(i)] = s;
            }
            hpss.fillMix(x.data(), kDualBlock, mix.data());
            for (double m : mix) burstPeak = std::max(burstPeak, m);
        }
        QUANTAP_NATIVE_EXPECT(burstPeak > 0.60);
    }

    // 4) Odd sub-hop chunk sizes + NaN/Inf + reset replay stay finite and deterministic in dual-window mode.
    {
        HPSSDSP a(kDualBlock, 44100.0), b(kDualBlock, 44100.0);
        std::vector<double> chunk(37, 0.2), mA(37, 0.0), mB(37, 0.0);
        chunk[5] = std::numeric_limits<double>::quiet_NaN();
        chunk[11] = std::numeric_limits<double>::infinity();
        for (int k = 0; k < 12; ++k) {
            a.fillMix(chunk.data(), 37, mA.data());
            for (double v : mA) QUANTAP_NATIVE_EXPECT(std::isfinite(v) && v >= 0.0 && v <= 1.0);
        }
        a.reset();
        chunk[5] = 0.3;
        chunk[11] = -0.4;
        for (int k = 0; k < 10; ++k) {
            a.fillMix(chunk.data(), 37, mA.data());
            b.fillMix(chunk.data(), 37, mB.data());
            QUANTAP_NATIVE_EXPECT(std::memcmp(mA.data(), mB.data(), 37 * sizeof(double)) == 0);
        }
    }

    // 5) End-to-end MQT QuantapHybrid activates dual-window HPSS on both ears and renders finite output.
    {
        QuantapHybridInfo info{};
        QuantapHybrid* hyb = quantap_hybrid_assemble(
            1, kDualBlock, 4, 44100.0, 63, quantapDSPPassbandBrickWall, 0, quantapDSPPrototypeKaiser, 1, 1, &info);
        QUANTAP_NATIVE_EXPECT(hyb != nullptr);
        if (hyb != nullptr) {
            QUANTAP_NATIVE_EXPECT(hyb->hpssL.dualWindowActive());
            QUANTAP_NATIVE_EXPECT(hyb->hpssR.dualWindowActive());
            std::vector<double> inL(kDualBlock, 0.0), inR(kDualBlock, 0.0);
            std::vector<double> outL(kDualBlock * 4, 0.0), outR(kDualBlock * 4, 0.0);
            for (int i = 0; i < kDualBlock; ++i) {
                inL[static_cast<size_t>(i)] = 0.25 * std::sin(2.0 * std::numbers::pi * 440.0 * i / 44100.0);
                inR[static_cast<size_t>(i)] = 0.25 * std::cos(2.0 * std::numbers::pi * 440.0 * i / 44100.0);
            }
            inL[40] += 0.7;
            inR[40] -= 0.7;
            const float peak = quantap_hybrid_render(hyb, inL.data(), inR.data(), outL.data(), outR.data(), 0, nullptr);
            QUANTAP_NATIVE_EXPECT(std::isfinite(peak));
            for (double v : outL) QUANTAP_NATIVE_EXPECT(std::isfinite(v));
            for (double v : outR) QUANTAP_NATIVE_EXPECT(std::isfinite(v));
            quantap_hybrid_destroy(hyb);
        }
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HPSSOverlapTests) {
    testOverlapMatchesSerial();
    testDualWindowOverlapAndMultiResolutionMQT();
}
