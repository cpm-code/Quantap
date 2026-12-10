#include "DSPOverlapTestSupport.hpp"
#include "HPSSDSP.hpp"
#include "HPSSInverseOverlap.hpp"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
#include <vector>

extern "C" void quantap_hpss_inverse_set_test_serial(int on);
extern "C" int quantap_hpss_inverse_worker_live_for_test(void);
extern "C" int quantap_hpss_inverse_posts_for_test(void);

namespace {

constexpr int kBlock = 64;

void fillSpec(std::vector<double>& re, std::vector<double>& im, int pass, double scale) {
    const int n = (int)re.size();
    for (int i = 0; i < n; ++i) {
        re[(size_t)i] = scale * std::sin(0.11 * i + pass);
        im[(size_t)i] = scale * std::cos(0.07 * i + 0.3 * pass);
    }
    if (n > 0) {
        im[0] = 0.0;
        re[0] = 1e-320;
    }
    if (n > 1) im[(size_t)n / 2] = 0.0;
    if (n > 2) im[1] = -1e-310;
}

void fillIn(std::vector<double>& samples, int pass) {
    for (int i = 0; i < (int)samples.size(); ++i) samples[(size_t)i] = 0.2 * std::sin(0.17 * i + pass);
    if (!samples.empty()) samples[0] = 1e-320;
    if (samples.size() > 1) samples[1] = -1e-310;
}

vDSP_Length log2Of(int n) {
    vDSP_Length log = 0;
    for (int t = n; t > 1; t >>= 1) log += 1;
    return log;
}

void expectDirect(int n) {
    const vDSP_Length log = log2Of(n);
    FFTSetupD primary = vDSP_create_fftsetupD(log, kFFTRadix2);
    FFTSetupD extra = vDSP_create_fftsetupD(log, kFFTRadix2);
    QUANTAP_NATIVE_EXPECT(primary != nullptr);
    QUANTAP_NATIVE_EXPECT(extra != nullptr);
    if (primary == nullptr || extra == nullptr) {
        if (primary != nullptr) vDSP_destroy_fftsetupD(primary);
        if (extra != nullptr) vDSP_destroy_fftsetupD(extra);
        return;
    }
    std::vector<double> sHr((size_t)n), sHi((size_t)n), sPr((size_t)n), sPi((size_t)n);
    fillSpec(sHr, sHi, 1, 0.4);
    fillSpec(sPr, sPi, 2, 0.15);
    std::vector<double> pHr = sHr, pHi = sHi, pPr = sPr, pPi = sPi;
    quantap_hpss_inverse_pair(primary, nullptr, log, sHr.data(), sHi.data(), sPr.data(), sPi.data(), n);
    quantap_hpss_inverse_pair(primary, extra, log, pHr.data(), pHi.data(), pPr.data(), pPi.data(), n);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sHr.data(), pHr.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sHi.data(), pHi.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sPr.data(), pPr.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sPi.data(), pPi.data(), (size_t)n * sizeof(double)) == 0);
    vDSP_destroy_fftsetupD(primary);
    vDSP_destroy_fftsetupD(extra);
}

void expectSameSetup(int n) {
    const vDSP_Length log = log2Of(n);
    FFTSetupD primary = vDSP_create_fftsetupD(log, kFFTRadix2);
    if (primary == nullptr) return;
    std::vector<double> sHr((size_t)n), sHi((size_t)n), sPr((size_t)n), sPi((size_t)n);
    fillSpec(sHr, sHi, 3, 0.3);
    fillSpec(sPr, sPi, 4, 0.2);
    std::vector<double> pHr = sHr, pHi = sHi, pPr = sPr, pPi = sPi;
    quantap_hpss_inverse_pair(primary, nullptr, log, sHr.data(), sHi.data(), sPr.data(), sPi.data(), n);
    const int posts = quantap_hpss_inverse_posts_for_test();
    quantap_hpss_inverse_pair(primary, primary, log, pHr.data(), pHi.data(), pPr.data(), pPi.data(), n);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_inverse_posts_for_test(), posts);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sHr.data(), pHr.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sHi.data(), pHi.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sPr.data(), pPr.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sPi.data(), pPi.data(), (size_t)n * sizeof(double)) == 0);
    vDSP_destroy_fftsetupD(primary);
}

void expectSharedSpec(int n) {
    const vDSP_Length log = log2Of(n);
    FFTSetupD primary = vDSP_create_fftsetupD(log, kFFTRadix2);
    FFTSetupD extra = vDSP_create_fftsetupD(log, kFFTRadix2);
    if (primary == nullptr || extra == nullptr) {
        if (primary != nullptr) vDSP_destroy_fftsetupD(primary);
        if (extra != nullptr) vDSP_destroy_fftsetupD(extra);
        return;
    }
    std::vector<double> sRe((size_t)n), sHi((size_t)n), sPi((size_t)n);
    fillSpec(sRe, sHi, 5, 0.25);
    fillSpec(sRe, sPi, 6, 0.1);
    std::vector<double> pRe = sRe, pHi = sHi, pPi = sPi;
    quantap_hpss_inverse_pair(primary, nullptr, log, sRe.data(), sHi.data(), sRe.data(), sPi.data(), n);
    const int posts = quantap_hpss_inverse_posts_for_test();
    quantap_hpss_inverse_pair(primary, extra, log, pRe.data(), pHi.data(), pRe.data(), pPi.data(), n);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_inverse_posts_for_test(), posts);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sRe.data(), pRe.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sHi.data(), pHi.data(), (size_t)n * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sPi.data(), pPi.data(), (size_t)n * sizeof(double)) == 0);
    vDSP_destroy_fftsetupD(primary);
    vDSP_destroy_fftsetupD(extra);
}

void expectSplit(int frames) {
    // Ten passes have to cover one hop or the inverse never runs. A 64-point
    // ear hops every 32 samples, so a 1-sample pass stays on an 8-point ear.
    const int block = frames * 10 < HPSSDSP::hopLength(kBlock) ? 8 : kBlock;
    std::vector<double> in((size_t)frames);
    std::vector<std::vector<double>> harm, perc;
    std::vector<double> medians;
    quantap_hpss_inverse_set_test_serial(1);
    const int before = quantap_hpss_inverse_posts_for_test();
    {
        HPSSDSP serial(block);
        std::vector<double> h((size_t)frames), p((size_t)frames);
        for (int pass = 0; pass < 10; ++pass) {
            fillIn(in, pass);
            serial.split(in.data(), frames, h.data(), p.data(), nullptr);
            harm.push_back(h);
            perc.push_back(p);
        }
        const int bins = serial.bins();
        medians.assign(serial.lastHarmonicMedians(), serial.lastHarmonicMedians() + bins);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_inverse_posts_for_test(), before);
    quantap_hpss_inverse_set_test_serial(0);
    const int posts = quantap_hpss_inverse_posts_for_test();
    {
        HPSSDSP over(block);
        std::vector<double> h((size_t)frames), p((size_t)frames);
        for (int pass = 0; pass < 10; ++pass) {
            fillIn(in, pass);
            over.split(in.data(), frames, h.data(), p.data(), nullptr);
            QUANTAP_NATIVE_EXPECT(std::memcmp(harm[(size_t)pass].data(), h.data(), (size_t)frames * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(perc[(size_t)pass].data(), p.data(), (size_t)frames * sizeof(double)) == 0);
        }
        QUANTAP_NATIVE_EXPECT(std::memcmp(medians.data(), over.lastHarmonicMedians(), medians.size() * sizeof(double)) == 0);
    }
    QUANTAP_NATIVE_EXPECT(quantap_hpss_inverse_posts_for_test() > posts);
}

void testInverseMatchesSerial() {
    quantap_hpss_inverse_prepare();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_inverse_worker_live_for_test(), 1);
    const int lengths[] = {8, 64, 256};
    quantap::native_test::expectOverlapMatchesSerialWithFTZ(
        nullptr,
        quantap_hpss_inverse_set_test_serial,
        quantap_hpss_inverse_posts_for_test,
        [&]() {
            for (int n : lengths) expectDirect(n);
        });
    expectSameSetup(64);
    expectSharedSpec(64);

    {
        HPSSDSP ear(kBlock);
        std::vector<double> in(32), mix(32);
        fillIn(in, 1);
        const int posts = quantap_hpss_inverse_posts_for_test();
        ear.fillMix(in.data(), 32, mix.data());
        QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_inverse_posts_for_test(), posts);
    }
    for (int frames : {1, 32, 33, 64}) expectSplit(frames);

    const vDSP_Length log = 6;
    FFTSetupD primary = vDSP_create_fftsetupD(log, kFFTRadix2);
    double y = 1.25;
    double z = 2.5;
    double a = 3.5;
    double b = 4.5;
    quantap_hpss_inverse_pair(nullptr, nullptr, log, &y, &z, &a, &b, 64);
    quantap_hpss_inverse_pair(primary, nullptr, log, &y, &z, &a, &b, 0);
    quantap_hpss_inverse_pair(primary, nullptr, log, nullptr, &z, &a, &b, 64);
    QUANTAP_NATIVE_EXPECT(y == 1.25);
    QUANTAP_NATIVE_EXPECT(z == 2.5);
    QUANTAP_NATIVE_EXPECT(a == 3.5);
    QUANTAP_NATIVE_EXPECT(b == 4.5);
    if (primary != nullptr) vDSP_destroy_fftsetupD(primary);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HPSSInverseOverlapTests) {
    testInverseMatchesSerial();
}
