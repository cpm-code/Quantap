#include "DSPCrossfeedTestSupport.hpp"
#include "NativeTestAssert.hpp"

#include <cstdio>
#include <limits>

namespace {

using namespace xfeedtest;

int fadeFrames(double fs) { return (int)std::llround(quantap_crossfeed_fade_seconds() * fs); }

void testOffIsBitExactPassThrough() {
    for (double fs : kRates) {
        auto xf = make(fs, quantapCrossfeedOff);
        const Stereo in = noise(4096, 3);
        Stereo out = in;
        run(xf.get(), out, 700);
        QUANTAP_NATIVE_EXPECT(sameBits(in, out));
        QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_is_active(xf.get()), 0);
    }
}

void testOffWithBassBitIsStillOff() {
    auto xf = make(kPCMRate48000, quantapCrossfeedBassCentre);
    const Stereo in = noise(2048, 4);
    Stereo out = in;
    run(xf.get(), out, 512);
    QUANTAP_NATIVE_EXPECT(sameBits(in, out));
}

void testOffAgainIsBitExactAfterFadeOut() {
    const double fs = kPCMRate48000;
    auto xf = make(fs, 2);
    Stereo warm = noise(8192, 5);
    run(xf.get(), warm, 256);
    quantap_crossfeed_request(xf.get(), quantapCrossfeedOff);
    Stereo fading = noise(fadeFrames(fs) + 10, 6);
    run(xf.get(), fading, 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_is_active(xf.get()), 0);
    const Stereo in = noise(4096, 7);
    Stereo out = in;
    run(xf.get(), out, 100);
    QUANTAP_NATIVE_EXPECT(sameBits(in, out));
    QUANTAP_NATIVE_EXPECT_DBL(xf->y, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(xf->bassY, 0.0);
    double ringAbs = 0;
    for (double x : xf->ring) ringAbs += std::fabs(x);
    QUANTAP_NATIVE_EXPECT_DBL(ringAbs, 0.0);
}

void testSilenceInSilenceOut() {
    for (int32_t code : {1, 2, 3, 7}) {
        auto xf = make(kPCMRate44100, code);
        Stereo s{std::vector<double>(4096, 0.0), std::vector<double>(4096, 0.0)};
        const Stereo zero = s;
        run(xf.get(), s, 128);
        QUANTAP_NATIVE_EXPECT(sameBits(s, zero));
    }
}

void testNegativeZeroMonoKeepsItsSign() {
    auto xf = make(kPCMRate48000, 7);
    Stereo s{std::vector<double>(64, -0.0), std::vector<double>(64, -0.0)};
    const Stereo before = s;
    run(xf.get(), s, 64);
    QUANTAP_NATIVE_EXPECT(sameBits(s, before));
}

void testChannelSwapIsExact() {
    for (int32_t code : {1, 2, 3, 6}) {
        auto a = make(96000, code);
        auto b = make(96000, code);
        Stereo x = noise(8192, 9);
        Stereo y{x.r, x.l};
        run(a.get(), x, 333);
        run(b.get(), y, 333);
        QUANTAP_NATIVE_EXPECT(sameBits(x.l, y.r));
        QUANTAP_NATIVE_EXPECT(sameBits(x.r, y.l));
    }
}

void testPolarityInversionIsExact() {
    auto a = make(kPCMRate48000, 7);
    auto b = make(kPCMRate48000, 7);
    Stereo x = noise(8192, 10);
    Stereo y = x;
    for (size_t i = 0; i < y.l.size(); ++i) {
        y.l[i] = -y.l[i];
        y.r[i] = -y.r[i];
    }
    run(a.get(), x, 512);
    run(b.get(), y, 512);
    bool exact = true;
    for (size_t i = 0; i < x.l.size(); ++i) exact = exact && x.l[i] == -y.l[i] && x.r[i] == -y.r[i];
    QUANTAP_NATIVE_EXPECT(exact);
}

void expectRecoversAfter(double bad) {
    const double fs = kPCMRate48000;
    auto xf = make(fs, 3);
    Stereo poisoned = noise(512, 12);
    poisoned.l[100] = bad;
    run(xf.get(), poisoned, 512);
    QUANTAP_NATIVE_EXPECT(std::isfinite(xf->y) && std::isfinite(xf->y1) && std::isfinite(xf->y1Prev) &&
                          std::isfinite(xf->bassY) && std::isfinite(xf->crossPrev));
    auto fresh = make(fs, 3);
    Stereo next = noise(512, 13);
    Stereo want = next;
    run(xf.get(), next, 512);
    run(fresh.get(), want, 512);
    QUANTAP_NATIVE_EXPECT(sameBits(next, want));
}

void testNaNInputRecoversNextBlock() { expectRecoversAfter(std::numeric_limits<double>::quiet_NaN()); }

void testInfInputRecoversNextBlock() { expectRecoversAfter(std::numeric_limits<double>::infinity()); }

void testDenormalInputLeavesNoDenormalState() {
    auto xf = make(kPCMRate44100, 7);
    Stereo s{std::vector<double>(8192, 4e-310), std::vector<double>(8192, -4e-310)};
    run(xf.get(), s, 1024);
    for (double v : {xf->y, xf->bassY}) QUANTAP_NATIVE_EXPECT(std::fpclassify(v) != FP_SUBNORMAL);
    for (size_t i = 0; i < s.l.size(); ++i) QUANTAP_NATIVE_EXPECT(std::isfinite(s.l[i]) && std::isfinite(s.r[i]));
}

void testDecayFlushesToExactZero() {
    auto xf = make(kPCMRate44100, 7);
    Stereo s = impulseLeft(1 << 17);
    run(xf.get(), s, 4096);
    QUANTAP_NATIVE_EXPECT_DBL(xf->y, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(xf->bassY, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(s.l.back(), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(s.r.back(), 0.0);
}

void testFullScaleStaysBounded() {
    auto xf = make(kPCMRate44100, 7);
    const int n = kPCMIntRate44100;
    Stereo s{std::vector<double>((size_t)n), std::vector<double>((size_t)n)};
    for (int i = 0; i < n; ++i) {
        const double sq = ((i / 37) % 2 == 0) ? 1.0 : -1.0;
        s.l[(size_t)i] = sq;
        s.r[(size_t)i] = -sq;
    }
    run(xf.get(), s, 512);
    double peak = 0;
    for (int i = 0; i < n; ++i) peak = std::max({peak, std::fabs(s.l[(size_t)i]), std::fabs(s.r[(size_t)i])});
    // Cross signal lags and adds to edge, passing 0 dBFS but bounded by |L| + |t| < 2.
    std::fprintf(stderr, "crossfeed full-scale hard-panned square peak: %.4f\n", peak);
    QUANTAP_NATIVE_EXPECT(std::isfinite(peak));
    QUANTAP_NATIVE_EXPECT(peak < 2.0);
}

void testNullPointersAndEmptyBlocksAreSafe() {
    double l = 0.5, r = -0.5;
    quantap_crossfeed_process(nullptr, &l, &r, 1);
    auto xf = make(kPCMRate48000, 2);
    quantap_crossfeed_process(xf.get(), nullptr, &r, 1);
    quantap_crossfeed_process(xf.get(), &l, nullptr, 1);
    quantap_crossfeed_process(xf.get(), &l, &r, 0);
    quantap_crossfeed_process(xf.get(), &l, &r, -4);
    quantap_crossfeed_prepare(nullptr, kPCMRate48000);
    quantap_crossfeed_reset(nullptr);
    quantap_crossfeed_request(nullptr, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_crossfeed_is_active(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_DBL(l, 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(r, -0.5);
    QUANTAP_NATIVE_EXPECT_EQ(xf->primed, 0);
}

void testRequestStoresClampedCode() {
    auto xf = make(kPCMRate48000, 0);
    quantap_crossfeed_request(xf.get(), 0x7f6);
    QUANTAP_NATIVE_EXPECT_EQ(xf->requested.load(), 6);
    quantap_crossfeed_request(xf.get(), 4);
    QUANTAP_NATIVE_EXPECT_EQ(xf->requested.load(), 0);
}

void testStageHasNoHeapAndFixedRing() {
    static_assert(QuantapCrossfeed::kRing == 1024);
    static_assert((QuantapCrossfeed::kRing & (QuantapCrossfeed::kRing - 1)) == 0);
    static_assert(sizeof(QuantapCrossfeed{}.ring) == 1024 * sizeof(double));
    QUANTAP_NATIVE_EXPECT(std::atomic<int32_t>::is_always_lock_free);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPCrossfeedRobustTests) {
    testOffIsBitExactPassThrough();
    testOffWithBassBitIsStillOff();
    testOffAgainIsBitExactAfterFadeOut();
    testSilenceInSilenceOut();
    testNegativeZeroMonoKeepsItsSign();
    testChannelSwapIsExact();
    testPolarityInversionIsExact();
    testNaNInputRecoversNextBlock();
    testInfInputRecoversNextBlock();
    testDenormalInputLeavesNoDenormalState();
    testDecayFlushesToExactZero();
    testFullScaleStaysBounded();
    testNullPointersAndEmptyBlocksAreSafe();
    testRequestStoresClampedCode();
    testStageHasNoHeapAndFixedRing();
}
