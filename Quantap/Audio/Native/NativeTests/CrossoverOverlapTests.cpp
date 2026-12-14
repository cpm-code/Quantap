#include "CrossoverOverlap.hpp"
#include "DSPBlockInternal.hpp"
#include "DSPOverlapTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapOverlapFeeder.hpp"

#include <cmath>
#include <cstring>
#include <vector>

extern "C" void quantap_crossover_overlap_set_test_serial(int on);
extern "C" int quantap_crossover_overlap_worker_live_for_test(void);
extern "C" int quantap_crossover_overlap_posts_for_test(void);

namespace {

const double kTaps[9] = {0.02, 0.06, 0.12, 0.18, 0.24, 0.18, 0.12, 0.06, 0.02};

void arm(Crossover& xo, int block) {
    xo.set(kTaps, 9, block);
}

void expectSplit(int block, int frames) {
    Crossover sL, sR, oL, oR;
    arm(sL, block);
    arm(sR, block);
    arm(oL, block);
    arm(oR, block);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    std::vector<double> slL((size_t)frames), shL((size_t)frames), slR((size_t)frames), shR((size_t)frames);
    std::vector<double> olL((size_t)frames), ohL((size_t)frames), olR((size_t)frames), ohR((size_t)frames);
    for (int pass = 0; pass < 3; ++pass) {
        quantap::native_test::fillOverlapInput(inL, inR, pass);
        sL.split(inL.data(), frames, slL.data(), shL.data());
        sR.split(inR.data(), frames, slR.data(), shR.data());
        quantap_crossover_split_pair(
            &oL, &oR, inL.data(), inR.data(), frames, olL.data(), ohL.data(), olR.data(), ohR.data());
        QUANTAP_NATIVE_EXPECT(std::memcmp(slL.data(), olL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(shL.data(), ohL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(slR.data(), olR.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(shR.data(), ohR.data(), (size_t)frames * sizeof(double)) == 0);
    }
}

void expectSharedInput() {
    constexpr int frames = 8;
    Crossover sL, sR, oL, oR;
    arm(sL, 32);
    arm(sR, 32);
    arm(oL, 32);
    arm(oR, 32);
    std::vector<double> in((size_t)frames);
    for (int i = 0; i < frames; ++i) in[(size_t)i] = 0.25 * std::sin(0.4 * i);
    std::vector<double> slL((size_t)frames), shL((size_t)frames), slR((size_t)frames), shR((size_t)frames);
    std::vector<double> olL((size_t)frames), ohL((size_t)frames), olR((size_t)frames), ohR((size_t)frames);
    sL.split(in.data(), frames, slL.data(), shL.data());
    sR.split(in.data(), frames, slR.data(), shR.data());
    const int posts = quantap_crossover_overlap_posts_for_test();
    quantap_crossover_split_pair(
        &oL, &oR, in.data(), in.data(), frames, olL.data(), ohL.data(), olR.data(), ohR.data());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossover_overlap_posts_for_test(), posts);
    QUANTAP_NATIVE_EXPECT(std::memcmp(slL.data(), olL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(shL.data(), ohL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(slR.data(), olR.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(shR.data(), ohR.data(), (size_t)frames * sizeof(double)) == 0);
}

void testOverlapMatchesSerial() {
    const int lengths[] = {1, 8, 64, 65};
    quantap::native_test::expectOverlapMatchesSerialWithFTZ(
        &quantap_crossover_overlap_prepare, &quantap_crossover_overlap_set_test_serial, [&](int) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_crossover_overlap_worker_live_for_test(), 1);
            for (int serial = 1; serial >= 0; --serial) {
                quantap_crossover_overlap_set_test_serial(serial);
                const int posts = quantap_crossover_overlap_posts_for_test();
                for (int n : lengths) expectSplit(64, n);
                const int after = quantap_crossover_overlap_posts_for_test();
                if (serial != 0)
                    QUANTAP_NATIVE_EXPECT_EQ(after, posts);
                else
                    QUANTAP_NATIVE_EXPECT(after > posts);
            }
        });
    expectSharedInput();

    Crossover one;
    arm(one, 16);
    double y = 1.25;
    double z = 2.5;
    quantap_crossover_split_pair(nullptr, nullptr, &y, &z, 4, &y, &z, &y, &z);
    quantap_crossover_split_pair(&one, &one, &y, &z, 0, &y, &z, &y, &z);
    QUANTAP_NATIVE_EXPECT(y == 1.25);
    QUANTAP_NATIVE_EXPECT(z == 2.5);
}

void testSharedFanHeterogeneousMultiplexing() {
    struct JobA {
        int ftz = 0;
        int input = 0;
        int* output = nullptr;
        static void run(const JobA& j) { *j.output = j.input * 3 + 1; }
    };
    struct JobB {
        int ftz = 0;
        double input = 0.0;
        double* output = nullptr;
        static void run(const JobB& j) { *j.output = j.input * 0.5 - 2.0; }
    };
    quantapOverlap::Feeder<JobA, true> feederA;
    quantapOverlap::Feeder<JobB, true> feederB;
    feederA.prepare(&JobA::run, "TestA");
    feederB.prepare(&JobB::run, "TestB");
    QUANTAP_NATIVE_EXPECT(feederA.workerLive() && feederB.workerLive());
    for (int i = 1; i <= 8; ++i) {
        int outA = 0;
        double outB = 0.0;
        QUANTAP_NATIVE_EXPECT(feederA.post(JobA{0, i, &outA}));
        // SharedFan is already claimed by feederA until feederA.wait() completes.
        QUANTAP_NATIVE_EXPECT(!feederB.post(JobB{0, static_cast<double>(i * 4), &outB}));
        feederA.wait();
        QUANTAP_NATIVE_EXPECT_EQ(outA, i * 3 + 1);

        QUANTAP_NATIVE_EXPECT(feederB.post(JobB{0, static_cast<double>(i * 4), &outB}));
        feederB.wait();
        QUANTAP_NATIVE_EXPECT(std::abs(outB - (static_cast<double>(i * 4) * 0.5 - 2.0)) < 1e-12);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(CrossoverOverlapTests) {
    testOverlapMatchesSerial();
    testSharedFanHeterogeneousMultiplexing();
}
