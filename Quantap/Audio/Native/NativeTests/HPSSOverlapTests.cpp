#include "DSPOverlapTestSupport.hpp"
#include "HPSSDSP.hpp"
#include "HPSSOverlap.hpp"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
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

} // namespace

QUANTAP_NATIVE_TEST_VOID(HPSSOverlapTests) {
    testOverlapMatchesSerial();
}
