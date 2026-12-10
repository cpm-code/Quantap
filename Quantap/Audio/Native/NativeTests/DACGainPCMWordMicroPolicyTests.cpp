#include "TapPathTestSupport.hpp"
#include "QuantapTestHooks.h"
#include "NativeTestAssert.hpp"
#include "DACDeadline.h"
#include "QuantapStereoInt24.hpp"
#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"
#include <cmath>
#include <cstdio>
#include <vector>
#include <AudioToolbox/AudioToolbox.h>
#include <cstddef>
#include <cstring>

namespace sub_DACDeviceGridFillPolicyTests {
int runDACDeviceGridFillPolicyTests();
}

namespace {

void testRampPolicyAndClamps() {
    const int32_t indices[] = {0, 63, -4, 9999};
    for (int32_t i : indices) {
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(0.5, 0.5, 64, i), 0.5, 1e-15);
    }
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 1.0, 8, 0), 1.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(2.0, 2.0, 3, 0), 2.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, 0), 0.75, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, 1), 0.5, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, 2), 0.25, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, 3), 0.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, -1), 0.75, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 4, 40), 0.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(0.0, 0.5, 2, 0), 0.25, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(0.0, 0.5, 2, 1), 0.5, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(1.0, 0.0, 0, 0), 0.0, 1e-15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_gain_at(0.0, 0.5, -7, 0), 0.5, 1e-15);
}

void testDitherLCGConstantsAndUniform() {
    QUANTAP_NATIVE_EXPECT(quantap_dither_lcg_mul() != 0);
    QUANTAP_NATIVE_EXPECT(quantap_dither_lcg_inc() != 0);
    uint32_t state = 7;
    for (int i = 0; i < 64; ++i) {
        const double u = quantap_dither_lcg_uniform(&state);
        QUANTAP_NATIVE_EXPECT(u >= 0.0);
        QUANTAP_NATIVE_EXPECT(u <= 1.0);
    }
    uint32_t a = 7;
    uint32_t b = 7;
    for (int i = 0; i < 8; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dither_lcg_uniform(&a), quantap_dither_lcg_uniform(&b), 1e-15);
    }
}

using quantap::HPTPDF;
namespace pcm = quantap::pcm;

std::vector<int32_t> testWords(int bytes) {
    const int64_t top = ((int64_t)1 << (8 * bytes - 1)) - 1;
    const int64_t bottom = -((int64_t)1 << (8 * bytes - 1));
    std::vector<int32_t> out = {0, 1, -1, (int32_t)top, (int32_t)bottom, (int32_t)(top - 1), (int32_t)(bottom + 1)};
    uint32_t s = 12345u;
    for (int i = 0; i < 4096; ++i) {
        s = s * 1664525u + 1013904223u;
        const int64_t span = top - bottom + 1;
        out.push_back((int32_t)(bottom + (int64_t)(s % (uint64_t)span)));
    }
    return out;
}

void testSameDepthRoundTripIsBitExact() {
    for (int bytes = 2; bytes <= 4; ++bytes) {
        const pcm::WordGrid grid = pcm::gridFor(bytes, 8 * bytes, 0);
        int mismatches = 0;
        for (int32_t w : testWords(bytes)) {
            uint8_t in[4] = {};
            uint8_t out[4] = {0xAA, 0xAA, 0xAA, 0xAA};
            pcm::storeBytes(in, w, bytes);
            pcm::storeFromLJ(out, pcm::loadLJ(in, bytes), grid, nullptr, 0);
            if (std::memcmp(in, out, (size_t)bytes) != 0) mismatches++;
            if (pcm::loadNative(in, bytes) != w) mismatches++;
        }
        QUANTAP_NATIVE_EXPECT_EQ(mismatches, 0);
    }
}

void testWideningRepackIsBitExact() {
    struct Case {
        int inBytes, outBytes, bits, alignedHigh;
    };
    const Case cases[] = {{2, 3, 24, 0}, {2, 4, 24, 1}, {2, 4, 24, 0}, {2, 4, 32, 0}, {3, 4, 24, 1}, {3, 4, 24, 0}, {3, 4, 32, 0}, {2, 4, 16, 0}};
    for (const Case& c : cases) {
        const pcm::WordGrid grid = pcm::gridFor(c.outBytes, c.bits, c.alignedHigh);
        const std::vector<int32_t> words = testWords(c.inBytes);
        std::vector<uint8_t> src(words.size() * (size_t)c.inBytes);
        std::vector<uint8_t> dst(words.size() * (size_t)c.outBytes);
        for (size_t i = 0; i < words.size(); ++i) pcm::storeBytes(src.data() + i * (size_t)c.inBytes, words[i], c.inBytes);
        pcm::repackBlock(src.data(), c.inBytes, dst.data(), grid, (int)words.size());
        int mismatches = 0;
        for (size_t i = 0; i < words.size(); ++i) {
            int32_t back = pcm::loadNative(dst.data() + i * (size_t)c.outBytes, c.outBytes);
            back >>= grid.shift;
            const int32_t expect = (int32_t)((uint32_t)words[i] << (grid.bits - 8 * c.inBytes));
            if (back != expect) mismatches++;
        }
        QUANTAP_NATIVE_EXPECT_EQ(mismatches, 0);
    }
}

void testNarrowingRoundsAndSaturates() {
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(0x00008000, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(0x00007FFF, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(-0x00008000, 16), -1);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(INT32_MAX, 16), 32767);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(INT32_MIN, 16), -32768);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(INT32_MAX, 24), 0x7FFFFF);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(0x00000080, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::roundLJ(0x12345678, 32), 0x12345678);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int16(INT32_MAX, 4), 32767);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int16(0x7FFFFF, 3), 32767);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int16(-32768, 2), -32768);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int24(0x00000080), 1);
}

void testGrids() {
    const pcm::WordGrid g2 = pcm::gridFor(2, 24, 1);
    QUANTAP_NATIVE_EXPECT_EQ(g2.bits, 16);
    const pcm::WordGrid g3 = pcm::gridFor(3, 32, 0);
    QUANTAP_NATIVE_EXPECT_EQ(g3.bits, 24);
    const pcm::WordGrid high = pcm::gridFor(4, 24, 1);
    QUANTAP_NATIVE_EXPECT_EQ(high.shift, 8);
    const pcm::WordGrid low = pcm::gridFor(4, 24, 0);
    QUANTAP_NATIVE_EXPECT_EQ(low.shift, 0);
    const pcm::WordGrid s = pcm::sinkGrid(4, 24);
    QUANTAP_NATIVE_EXPECT_EQ(s.bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(s.shift, 8);
    const pcm::WordGrid s3 = pcm::sinkGrid(3, 32);
    QUANTAP_NATIVE_EXPECT_EQ(s3.bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(s3.shift, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::toLJ(-1, 3), (int32_t)0xFFFFFF00u);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::toLJ(1, 2), 0x10000);
}

void testDACUnityIsBitExactAndUndithered() {
    constexpr int kFrames = 512;
    for (int bytes = 2; bytes <= 4; ++bytes) {
        const std::vector<int32_t> words = testWords(bytes);
        std::vector<uint8_t> packed((size_t)kFrames * 2 * (size_t)bytes);
        for (int i = 0; i < kFrames * 2; ++i) pcm::storeBytes(packed.data() + (size_t)i * (size_t)bytes, words[(size_t)i], bytes);
        std::vector<uint8_t> dest(packed.size(), 0xAA);
        auto abl = quantap::native_test::makeStereoABL(dest.data(), (UInt32)dest.size());
        uint32_t state = 0x5EEDA11Du;
        double prevL = 0;
        double prevR = 0;
        (void)quantap_dac_fill_integer(&abl, packed.data(), kFrames, kFrames, bytes, bytes, 8 * bytes, 0, 1.f, 1.f, &state, &prevL, &prevR);
        QUANTAP_NATIVE_EXPECT(std::memcmp(dest.data(), packed.data(), packed.size()) == 0);
        QUANTAP_NATIVE_EXPECT_EQ(state, 0x5EEDA11Du);
    }
}

void testDitherSwitchIsExplicit() {
    const pcm::WordGrid grid = pcm::gridFor(2, 16, 0);
    HPTPDF d(0x1234u);
    int worst = 0;
    int differs = 0;
    for (int32_t w : testWords(4)) {
        uint8_t exact[2] = {};
        uint8_t noisy[2] = {};
        pcm::storeFromLJ(exact, w, grid, nullptr, 0);
        pcm::storeFromLJ(noisy, w, grid, &d, 0);
        QUANTAP_NATIVE_EXPECT_EQ(pcm::loadNative(exact, 2), pcm::roundLJ(w, 16));
        const int delta = std::abs(pcm::loadNative(noisy, 2) - pcm::loadNative(exact, 2));
        worst = std::max(worst, delta);
        if (delta != 0) differs++;
    }
    QUANTAP_NATIVE_EXPECT(worst <= 2);
    QUANTAP_NATIVE_EXPECT(differs > 0);
}

void testDitherStatistics() {
    HPTPDF d(0x5EEDA11Du);
    constexpr int kN = 1 << 20;
    double sum = 0;
    double sq = 0;
    double lag = 0;
    double prev = 0;
    double lo = 0;
    double hi = 0;
    for (int i = 0; i < kN; ++i) {
        const double v = d.next(0);
        sum += v;
        sq += v * v;
        lag += v * prev;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
        prev = v;
    }
    const double mean = sum / kN;
    const double var = sq / kN - mean * mean;
    const double r1 = (lag / kN) / var;
    QUANTAP_NATIVE_EXPECT(std::fabs(mean) < 1e-3);
    QUANTAP_NATIVE_EXPECT(std::fabs(var - 1.0 / 6.0) < 0.005);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(r1, -(0.5), 0.01);
    QUANTAP_NATIVE_EXPECT(lo > -1.0);
    QUANTAP_NATIVE_EXPECT(hi < 1.0);
    uint32_t s = 7;
    const double u = quantap::ditherUniform(s);
    QUANTAP_NATIVE_EXPECT(u >= 0.0);
    QUANTAP_NATIVE_EXPECT(u < 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dither_lcg_mul(), quantap::kDitherLCGMul);
}

} // namespace

static int runDACGainPCMWordMicroPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testRampPolicyAndClamps();
    testDitherLCGConstantsAndUniform();
    testSameDepthRoundTripIsBitExact();
    testWideningRepackIsBitExact();
    testNarrowingRoundsAndSaturates();
    testGrids();
    testDACUnityIsBitExactAndUndithered();
    testDitherSwitchIsExplicit();
    testDitherStatistics();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_BELT(DACGainPCMWordMicroPolicyTests) {
    if (runDACGainPCMWordMicroPolicyTestsBase() != 0) return 1;
    if (sub_DACDeviceGridFillPolicyTests::runDACDeviceGridFillPolicyTests() != 0) return 1;
    return 0;
}
