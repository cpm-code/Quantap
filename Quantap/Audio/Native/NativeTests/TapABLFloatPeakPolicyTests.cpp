#include "TapPathTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "TapPathInternal.hpp"
#include <cmath>
#include "TapExactInt24Interleaved.hpp"
#include "TapPackTestHelpers.hpp"
#include <cstdint>
#include <cstring>
#include <vector>
#include "TapExactInt24Planar.hpp"
#include "PCMRateConverter.h"
#include "TapGrid.h"
#include <climits>
#include <limits>

namespace sub_0 {
namespace {

int classify(const float* samples, int frames, int planIsFloat, int containerBytes) {
    auto list = quantap::native_test::makeStereoABL(const_cast<float*>(samples), (UInt32)(frames * (int)sizeof(float)), 1);
    return tapABLIsFloat(&list, 1, 1, frames, containerBytes, planIsFloat);
}

void testHotFloatStaysFloat() {
    const float quiet[] = {0.25f, -0.5f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(quiet, 2, 0, 4), 1);
    const float hot[] = {0.2f, -2.5f, 3.9f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(hot, 3, 0, 4), 1);
    const float atBound[] = {4.f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(atBound, 1, 0, 4), 1);
}

void testFarFromFullScaleStaysInt() {
    const float huge[] = {0.5f, 4.1f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(huge, 2, 0, 4), 0);
    const float silent[] = {1e-8f, -1e-8f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(silent, 2, 0, 4), 0);
    const float bad[] = {0.5f, INFINITY};
    QUANTAP_NATIVE_EXPECT_EQ(classify(bad, 2, 0, 4), 0);
}

void testPackedIntAndKnownFloatStayPut() {
    const float hot[] = {2.f};
    QUANTAP_NATIVE_EXPECT_EQ(classify(hot, 1, 0, 3), 0);
    QUANTAP_NATIVE_EXPECT_EQ(classify(hot, 1, 1, 4), 1);
}

void testZeroBuffersReturnsPlanIsFloat() {
    AudioBufferList empty{};
    empty.mNumberBuffers = 0;
    QUANTAP_NATIVE_EXPECT_EQ(tapABLIsFloat(&empty, 1, 1, 4, 4, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(tapABLIsFloat(&empty, 1, 1, 4, 4, 1), 1);
}

void testWidenTruncatedBufferClampsSafely() {
    constexpr int kReqFrames = 12;
    std::vector<float> dstL(kReqFrames, -9.f);
    std::vector<float> dstR(kReqFrames, -9.f);

    std::vector<int16_t> interleaved(4, 0x4000);
    auto iPlan = quantap::native_test::makeIntegerTapPlan(2, 2, 16, 1, 0);
    auto iABL = quantap::native_test::makeStereoABL(
        interleaved.data(), static_cast<UInt32>(interleaved.size() * sizeof(int16_t)), 2);
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(&iABL, iPlan, kReqFrames, dstL.data(), dstR.data()));
    QUANTAP_NATIVE_EXPECT_EQ(dstL[0], 0.5f);
    QUANTAP_NATIVE_EXPECT_EQ(dstR[1], 0.5f);
    QUANTAP_NATIVE_EXPECT_EQ(dstL[2], -9.f);
    QUANTAP_NATIVE_EXPECT_EQ(dstR[kReqFrames - 1], -9.f);

    std::fill(dstL.begin(), dstL.end(), -9.f);
    std::fill(dstR.begin(), dstR.end(), -9.f);
    struct StereoPlanarABL {
        UInt32 mNumberBuffers;
        AudioBuffer mBuffers[2];
    };
    std::vector<int16_t> left(8, 0x4000);
    std::vector<int16_t> right(2, 0x2000);
    StereoPlanarABL pABL{
        2,
        {
            {1, static_cast<UInt32>(left.size() * sizeof(int16_t)), left.data()},
            {1, static_cast<UInt32>(right.size() * sizeof(int16_t)), right.data()},
        }};
    auto pPlan = quantap::native_test::makeIntegerTapPlan(2, 2, 16, 1, 1);
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(
        reinterpret_cast<const AudioBufferList*>(&pABL), pPlan, 8, dstL.data(), dstR.data()));
    QUANTAP_NATIVE_EXPECT_EQ(dstL[1], 0.5f);
    QUANTAP_NATIVE_EXPECT_EQ(dstR[1], 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(dstL[2], -9.f);
    QUANTAP_NATIVE_EXPECT_EQ(dstR[7], -9.f);

    auto emptyABL = quantap::native_test::makeStereoABL(interleaved.data(), 0, 2);
    QUANTAP_NATIVE_EXPECT(!widenTapIntegerABLToPlanarFloatNeon(&emptyABL, iPlan, 4, dstL.data(), dstR.data()));
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapABLFloatPeakPolicyTests) {
    testHotFloatStaysFloat();
    testFarFromFullScaleStaysInt();
    testPackedIntAndKnownFloatStayPut();
    testZeroBuffersReturnsPlanIsFloat();
    testWidenTruncatedBufferClampsSafely();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using quantap::native_test::tap_pack::scalarWord24;
inline auto scalarWord(auto... a) { return scalarWord24(a...); }
using quantap::native_test::tap_pack::scalarPeak24;
inline auto scalarPeak(auto... a) { return scalarPeak24(a...); }
using quantap::native_test::tap_pack::storeWord24;
inline void storeWord(int32_t i, int b, uint8_t* d) { storeWord24(i, b, d); }
using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

void expectPack(int cont, int alignedHigh, int channels, int frames, int outBPS, int seed) {
    const int ch = channels < 1 ? 1 : channels;
    const int srcBytes = frames * cont * ch;
    std::vector<uint8_t> src((size_t)srcBytes + 16, 0xA5);
    for (int i = 0; i < srcBytes; ++i) src[(size_t)i] = (uint8_t)(seed + i * 11);
    const int outStride = outBPS * 2;
    std::vector<uint8_t> want((size_t)frames * outStride, 0);
    float wantL = 0;
    float wantR = 0;
    if (ch == 1) {
        for (int i = 0; i < frames; ++i) {
            const int32_t lv = scalarWord(src.data() + i * cont, cont, alignedHigh != 0);
            const float a = scalarPeak(lv);
            if (a > wantL) wantL = a;
            if (a > wantR) wantR = a;
            uint8_t* d = want.data() + i * outStride;
            storeWord(lv, outBPS, d);
            storeWord(lv, outBPS, d + outBPS);
        }
    } else if (ch == 2 && cont == 3 && outBPS == 3) {
        std::memcpy(want.data(), src.data(), (size_t)frames * 6);
        for (int i = 0; i < frames; ++i) {
            const uint8_t* s = src.data() + i * 6;
            const float aL = scalarPeak(scalarWord(s, 3, false));
            const float aR = scalarPeak(scalarWord(s + 3, 3, false));
            if (aL > wantL) wantL = aL;
            if (aR > wantR) wantR = aR;
        }
    } else {
        for (int i = 0; i < frames; ++i) {
            const uint8_t* s = src.data() + i * cont * ch;
            const int32_t lv = scalarWord(s, cont, alignedHigh != 0);
            const int32_t rv = scalarWord(s + cont, cont, alignedHigh != 0);
            const float aL = scalarPeak(lv);
            const float aR = scalarPeak(rv);
            if (aL > wantL) wantL = aL;
            if (aR > wantR) wantR = aR;
            uint8_t* d = want.data() + i * outStride;
            storeWord(lv, outBPS, d);
            storeWord(rv, outBPS, d + outBPS);
        }
    }
    std::vector<uint8_t> out((size_t)frames * outStride + 8, 0xA5);
    QuantapTapSourceFormat format{};
    format.containerBytes = cont;
    format.bitsPerChannel = 24;
    format.alignedHigh = alignedHigh;
    format.channels = channels;
    QuantapDACFillPeaks peaks{};
    const bool ok = tryPackInt24Exact(
        format, nullptr, nullptr, src.data(), frames, outBPS, 2, out.data(), &peaks);
    QUANTAP_NATIVE_EXPECT(ok);
    QUANTAP_NATIVE_EXPECT(std::memcmp(out.data(), want.data(), want.size()) == 0);
    for (int i = 0; i < 8; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[want.size() + (size_t)i], 0xA5);
    expectBits(peaks.peakL, wantL);
    expectBits(peaks.peakR, wantR);
}

void testInterleavedMatrix() {
    const int frames[] = {1, 3, 4, 5, 8, 9, 13};
    const int channels[] = {1, 2, 3, 6};
    const int outs[] = {3, 4};
    for (int n : frames) {
        for (int ch : channels) {
            for (int outBPS : outs) {
                expectPack(3, 0, ch, n, outBPS, 4 + n + ch + outBPS);
                expectPack(4, 0, ch, n, outBPS, 8 + n + ch);
                expectPack(4, 1, ch, n, outBPS, 12 + n + outBPS);
            }
        }
    }
}

void testWidenKnownInt24() {
    const uint8_t src[24] = {
        0x00, 0x00, 0x80, 0xFF, 0xFF, 0xFF,
        0x01, 0x00, 0x00, 0x02, 0x00, 0x00,
        0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0};
    uint8_t out[40];
    std::memset(out, 0xA5, sizeof(out));
    QuantapTapSourceFormat format{};
    format.containerBytes = 3;
    format.bitsPerChannel = 24;
    format.channels = 2;
    QuantapDACFillPeaks peaks{};
    QUANTAP_NATIVE_EXPECT(tryPackInt24Exact(format, nullptr, nullptr, src, 4, 4, 2, out, &peaks));
    const auto* words = reinterpret_cast<const int32_t*>(out);
    QUANTAP_NATIVE_EXPECT_EQ(words[0], (int32_t)0x80000000);
    QUANTAP_NATIVE_EXPECT_EQ(words[1], (int32_t)0xFFFFFF00);
    QUANTAP_NATIVE_EXPECT_EQ(words[2], 256);
    QUANTAP_NATIVE_EXPECT_EQ(words[3], 512);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < 4; ++i) {
        const float aL = scalarPeak(scalarWord(src + i * 6, 3, false));
        const float aR = scalarPeak(scalarWord(src + i * 6 + 3, 3, false));
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    expectBits(peaks.peakL, wantL);
    expectBits(peaks.peakR, wantR);
}

void testCopyKeepsBytes() {
    uint8_t src[18];
    for (int i = 0; i < 18; ++i) src[i] = (uint8_t)(i * 3 + 1);
    uint8_t out[26];
    std::memset(out, 0xA5, sizeof(out));
    QuantapTapSourceFormat format{};
    format.containerBytes = 3;
    format.bitsPerChannel = 24;
    format.channels = 2;
    QuantapDACFillPeaks peaks{};
    QUANTAP_NATIVE_EXPECT(tryPackInt24Exact(format, nullptr, nullptr, src, 3, 3, 2, out, &peaks));
    QUANTAP_NATIVE_EXPECT(std::memcmp(out, src, 18) == 0);
    for (int i = 18; i < 26; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[i], 0xA5);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapExactInt24InterleavedPolicyTests) {
    testWidenKnownInt24();
    testCopyKeepsBytes();
    testInterleavedMatrix();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using quantap::native_test::tap_pack::scalarWord24;
inline auto scalarWord(auto... a) { return scalarWord24(a...); }
using quantap::native_test::tap_pack::scalarPeak24;
inline auto scalarPeak(auto... a) { return scalarPeak24(a...); }
using quantap::native_test::tap_pack::storeWord24;
inline void storeWord(int32_t i, int b, uint8_t* d) { storeWord24(i, b, d); }
using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

void expectPack(int cont, int alignedHigh, int channels, int frames, int outBPS, int seed) {
    const int ch = channels < 1 ? 1 : channels;
    const int srcBytes = frames * cont;
    std::vector<uint8_t> left((size_t)srcBytes + 16, 0xA5);
    std::vector<uint8_t> right((size_t)srcBytes + 16, 0xA5);
    for (int i = 0; i < srcBytes; ++i) {
        left[(size_t)i] = (uint8_t)(seed + i * 19);
        right[(size_t)i] = (uint8_t)(seed * 5 + i * 23);
    }
    const int outStride = outBPS * 2;
    std::vector<uint8_t> want((size_t)frames * outStride, 0);
    float wantL = 0;
    float wantR = 0;
    const bool mono = ch == 1;
    for (int i = 0; i < frames; ++i) {
        const int32_t lv = scalarWord(left.data() + i * cont, cont, alignedHigh != 0);
        const int32_t rv = mono ? lv : scalarWord(right.data() + i * cont, cont, alignedHigh != 0);
        const float aL = scalarPeak(lv);
        const float aR = scalarPeak(rv);
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
        uint8_t* d = want.data() + i * outStride;
        storeWord(mono ? lv : lv, outBPS, d);
        storeWord(mono ? lv : rv, outBPS, d + outBPS);
    }
    std::vector<uint8_t> out((size_t)frames * outStride + 8, 0xA5);
    QuantapTapSourceFormat format{};
    format.isNonInterleaved = 1;
    format.containerBytes = cont;
    format.bitsPerChannel = 24;
    format.alignedHigh = alignedHigh;
    format.channels = channels;
    QuantapDACFillPeaks peaks{};
    const bool ok = tryPackInt24Exact(
        format, left.data(), mono ? nullptr : right.data(), nullptr, frames, outBPS, 2, out.data(), &peaks);
    QUANTAP_NATIVE_EXPECT(ok);
    QUANTAP_NATIVE_EXPECT(std::memcmp(out.data(), want.data(), want.size()) == 0);
    for (int i = 0; i < 8; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[want.size() + (size_t)i], 0xA5);
    expectBits(peaks.peakL, wantL);
    expectBits(peaks.peakR, wantR);
}

void testPlanarMatrix() {
    const int frames[] = {1, 3, 4, 5, 8, 9, 64, 65};
    const int channels[] = {0, 1, 2};
    const int outs[] = {3, 4};
    for (int n : frames) {
        for (int ch : channels) {
            for (int outBPS : outs) {
                expectPack(3, 0, ch, n, outBPS, 3 + n + ch + outBPS);
                expectPack(4, 0, ch, n, outBPS, 9 + n + ch);
                expectPack(4, 1, ch, n, outBPS, 15 + n + outBPS);
            }
        }
    }
}

void testPlanarInt24MinInto32() {
    const uint8_t left[12] = {0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0};
    const uint8_t right[12] = {0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    uint8_t out[32 + 8];
    std::memset(out, 0xA5, sizeof(out));
    QuantapTapSourceFormat format{};
    format.isNonInterleaved = 1;
    format.containerBytes = 3;
    format.bitsPerChannel = 24;
    format.channels = 2;
    QuantapDACFillPeaks peaks{};
    QUANTAP_NATIVE_EXPECT(tryPackInt24Exact(format, left, right, nullptr, 4, 4, 2, out, &peaks));
    const auto* words = reinterpret_cast<const int32_t*>(out);
    QUANTAP_NATIVE_EXPECT_EQ(words[0], (int32_t)0x80000000);
    QUANTAP_NATIVE_EXPECT_EQ(words[1], (int32_t)0xFFFFFF00);
    QUANTAP_NATIVE_EXPECT_EQ(words[2], 256);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < 4; ++i) {
        const float aL = scalarPeak(scalarWord(left + i * 3, 3, false));
        const float aR = scalarPeak(scalarWord(right + i * 3, 3, false));
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    expectBits(peaks.peakL, wantL);
    expectBits(peaks.peakR, wantR);
    for (int i = 32; i < 40; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[i], 0xA5);
}

void testPlanarRejects() {
    QuantapTapSourceFormat format{};
    format.isNonInterleaved = 1;
    format.containerBytes = 3;
    format.bitsPerChannel = 24;
    format.channels = 2;
    uint8_t byte = 0;
    uint8_t out[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    QuantapDACFillPeaks peaks{3.0f, 4.0f};
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, &byte, &byte, nullptr, 1, 4, 1, out, &peaks));
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, &byte, &byte, nullptr, 0, 4, 2, out, &peaks));
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, &byte, &byte, nullptr, 1, 2, 2, out, &peaks));
    format.containerBytes = 2;
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, &byte, &byte, nullptr, 1, 4, 2, out, &peaks));
    format.containerBytes = 4;
    format.bitsPerChannel = 32;
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, &byte, &byte, nullptr, 1, 4, 2, out, &peaks));
    format.bitsPerChannel = 24;
    QUANTAP_NATIVE_EXPECT(!tryPackInt24Exact(format, nullptr, nullptr, nullptr, 1, 4, 2, out, &peaks));
    expectBits(peaks.peakL, 0.0f);
    expectBits(peaks.peakR, 0.0f);
}

void testMultichannelInterleavedIntegerStrides() {
    QuantapTapSourceFormat f24{};
    f24.containerBytes = 3;
    f24.bitsPerChannel = 24;
    f24.channels = 4;
    const uint8_t src24[24] = {
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F};
    uint8_t out24[12]{};
    QuantapDACFillPeaks peaks{};
    QUANTAP_NATIVE_EXPECT(tryPackInt24Exact(f24, nullptr, nullptr, src24, 2, 3, 2, out24, &peaks));
    QUANTAP_NATIVE_EXPECT_EQ(out24[6], 0x01);
    QUANTAP_NATIVE_EXPECT_EQ(out24[9], 0x04);

    QuantapTapSourceFormat f16{};
    f16.containerBytes = 2;
    f16.bitsPerChannel = 16;
    f16.channels = 4;
    const int16_t src16[8] = {100, -200, 30000, 30000, 300, -400, 30000, 30000};
    int16_t out16[4]{};
    QUANTAP_NATIVE_EXPECT(tryPackIntegerExact(
        f16, nullptr, nullptr, src16, 2, 2, 2, reinterpret_cast<uint8_t*>(out16), &peaks));
    QUANTAP_NATIVE_EXPECT_EQ(out16[0], 100);
    QUANTAP_NATIVE_EXPECT_EQ(out16[1], -200);
    QUANTAP_NATIVE_EXPECT_EQ(out16[2], 300);
    QUANTAP_NATIVE_EXPECT_EQ(out16[3], -400);

    QuantapTapSourceFormat f32{};
    f32.containerBytes = 4;
    f32.bitsPerChannel = 32;
    f32.channels = 4;
    const int32_t src32[8] = {1000, -2000, 999999, 999999, 3000, -4000, 999999, 999999};
    int32_t out32[4]{};
    QUANTAP_NATIVE_EXPECT(tryPackIntegerExact(
        f32, nullptr, nullptr, src32, 2, 4, 2, reinterpret_cast<uint8_t*>(out32), &peaks));
    QUANTAP_NATIVE_EXPECT_EQ(out32[0], 1000);
    QUANTAP_NATIVE_EXPECT_EQ(out32[1], -2000);
    QUANTAP_NATIVE_EXPECT_EQ(out32[2], 3000);
    QUANTAP_NATIVE_EXPECT_EQ(out32[3], -4000);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapExactInt24PlanarPolicyTests) {
    testPlanarInt24MinInto32();
    testPlanarMatrix();
    testPlanarRejects();
    testMultichannelInterleavedIntegerStrides();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using quantap::native_test::bitsOf;

QuantapTapSourceFormat source(int isFloat, int planar, int container, int bits, int alignedHigh, int channels) {
    QuantapTapSourceFormat f{};
    f.isFloat = isFloat;
    f.isNonInterleaved = planar;
    f.containerBytes = container;
    f.bitsPerChannel = bits;
    f.alignedHigh = alignedHigh;
    f.channels = channels;
    return f;
}

void expectPack(
    const QuantapTapSourceFormat& format,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels) {
    const bool f32 = format.isFloat != 0 && format.containerBytes < 8;
    std::vector<double> xs((size_t)frames * (size_t)outChannels);
    int block = quantapGridInt16;
    double peakL = 0;
    double peakR = 0;
    int idx = 0;
    for (int frame = 0; frame < frames; frame++) {
        for (int ch = 0; ch < outChannels; ch++) {
            const double x = quantap_tap_source_read(&format, left, right, interleaved, frame, ch);
            xs[(size_t)idx++] = x;
            const double mag = std::isfinite(x) ? std::fabs(x) : 0.0;
            if ((ch & 1) == 0) {
                if (mag > peakL) peakL = mag;
            } else if (mag > peakR) {
                peakR = mag;
            }
            const int sample = f32 ? quantap_grid_of_source_float((float)x) : quantap_grid_of_double(x);
            block = quantap_grid_join(block, sample);
        }
    }
    const QuantapSRCGrid pipe = quantap_src_grid_of(outBPS);
    std::vector<uint8_t> want((size_t)frames * (size_t)outChannels * (size_t)pipe.bytes, 0xA5);
    std::vector<uint8_t> got = want;
    uint32_t stateWant = 0x5EEDA11Du;
    uint32_t stateGot = stateWant;
    double prevLWant = 0.25;
    double prevRWant = -0.5;
    double prevLGot = prevLWant;
    double prevRGot = prevRWant;
    uint8_t* p = want.data();
    idx = 0;
    for (int frame = 0; frame < frames; frame++) {
        for (int ch = 0; ch < outChannels; ch++) {
            const int32_t word = quantap_grid_word(
                xs[(size_t)idx++], block, pipe.bytes, &stateWant, &prevLWant, &prevRWant, ch & 1);
            quantap_src_pack_write(word, pipe.bytes, p);
            p += pipe.bytes;
        }
    }
    const QuantapDACFillPeaks peaks = quantap_tap_pack_generic(
        &format, left, right, interleaved, frames, outBPS, outChannels, &stateGot, &prevLGot, &prevRGot, got.data());
    QUANTAP_NATIVE_EXPECT(std::memcmp(got.data(), want.data(), want.size()) == 0);
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakL), bitsOf((float)peakL));
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakR), bitsOf((float)(outChannels > 1 ? peakR : peakL)));
    QUANTAP_NATIVE_EXPECT_EQ(stateGot, stateWant);
    QUANTAP_NATIVE_EXPECT(prevLGot == prevLWant);
    QUANTAP_NATIVE_EXPECT(prevRGot == prevRWant);
}

void testFloatLayoutsMatchTheScalarRead() {
    const float leftSrc[] = {
        0.f, 1.f, -1.f, 0.5f, -0.5f, 0.1f, -0.1f, 1.5f, -1.25f,
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN(),
        1.0e-40f, -1.0e-40f, 3.0517578125e-05f, 0.123456f};
    float rightSrc[16];
    float interleaved[32];
    for (int i = 0; i < 16; i++) {
        rightSrc[i] = -leftSrc[i] * 0.5f;
        interleaved[i * 2] = leftSrc[i];
        interleaved[i * 2 + 1] = rightSrc[i];
    }
    const int counts[] = {1, 5, 8, 9};
    const int depths[] = {2, 3, 4};
    for (int n : counts) {
        for (int bps : depths) {
            const QuantapTapSourceFormat planar = source(1, 1, 4, 32, 0, 2);
            const QuantapTapSourceFormat pair = source(1, 0, 4, 32, 0, 2);
            expectPack(planar, leftSrc, rightSrc, nullptr, n, bps, 2);
            expectPack(planar, leftSrc, nullptr, nullptr, n, bps, 2);
            expectPack(planar, leftSrc, nullptr, nullptr, n, bps, 1);
            expectPack(pair, nullptr, nullptr, interleaved, n, bps, 2);
            expectPack(pair, nullptr, nullptr, interleaved, n, bps, 1);
            const QuantapTapSourceFormat mono = source(1, 0, 4, 32, 0, 1);
            expectPack(mono, nullptr, nullptr, leftSrc, n, bps, 1);
            expectPack(mono, nullptr, nullptr, leftSrc, n, bps, 2);
        }
    }
    double leftD[8];
    double rightD[8];
    double interD[16];
    for (int i = 0; i < 8; i++) {
        leftD[i] = (double)leftSrc[i];
        rightD[i] = (double)rightSrc[i];
        interD[i * 2] = leftD[i];
        interD[i * 2 + 1] = rightD[i];
    }
    const QuantapTapSourceFormat planar64 = source(1, 1, 8, 64, 0, 2);
    const QuantapTapSourceFormat pair64 = source(1, 0, 8, 64, 0, 2);
    expectPack(planar64, leftD, rightD, nullptr, 1, 3, 2);
    expectPack(planar64, leftD, rightD, nullptr, 5, 4, 2);
    expectPack(pair64, nullptr, nullptr, interD, 2, 2, 2);
    expectPack(pair64, nullptr, nullptr, interD, 5, 3, 1);
    float wide[4 * 6];
    for (int i = 0; i < 4 * 6; i++) wide[i] = leftSrc[i % 16];
    expectPack(source(1, 0, 4, 32, 0, 6), nullptr, nullptr, wide, 4, 3, 2);
}

void testIntegerLayoutsThatMissTheExactPack() {
    int16_t mono16[9];
    int32_t stereo32[18];
    uint8_t packed24[9 * 3];
    int32_t low24[9];
    int32_t high24[9];
    const int32_t words[] = {0, 1, -1, 8388607, -8388608, 0x123456, -2, 42, 1000};
    for (int i = 0; i < 9; i++) {
        mono16[i] = (int16_t)(i == 4 ? -32768 : words[i]);
        stereo32[i * 2] = i == 4 ? INT32_MIN : words[i];
        stereo32[i * 2 + 1] = i == 0 ? INT32_MAX : -words[i];
        const uint32_t u = (uint32_t)words[i] & 0x00FFFFFFu;
        packed24[i * 3] = (uint8_t)u;
        packed24[i * 3 + 1] = (uint8_t)(u >> 8);
        packed24[i * 3 + 2] = (uint8_t)(u >> 16);
        low24[i] = (int32_t)(u << 8) >> 8;
        high24[i] = (int32_t)(u << 8);
    }
    const int counts[] = {1, 5, 9};
    for (int n : counts) {
        expectPack(source(0, 0, 2, 16, 0, 1), nullptr, nullptr, mono16, n, 3, 1);
        expectPack(source(0, 1, 2, 16, 0, 1), mono16, nullptr, nullptr, n, 3, 1);
        expectPack(source(0, 0, 4, 32, 0, 2), nullptr, nullptr, stereo32, n, 3, 2);
        expectPack(source(0, 0, 3, 24, 0, 1), nullptr, nullptr, packed24, n, 4, 1);
        expectPack(source(0, 1, 3, 24, 0, 1), packed24, nullptr, nullptr, n, 2, 2);
        expectPack(source(0, 0, 4, 24, 0, 1), nullptr, nullptr, low24, n, 3, 1);
        expectPack(source(0, 0, 4, 24, 1, 1), nullptr, nullptr, high24, n, 2, 2);
    }
    int16_t pair16[18];
    uint8_t stereo24[9 * 6];
    uint8_t right24[9 * 3];
    int32_t pairLow[18];
    int32_t pairHigh[18];
    int32_t rightHigh[9];
    for (int i = 0; i < 9; i++) {
        pair16[i * 2] = mono16[i];
        pair16[i * 2 + 1] = (int16_t)(mono16[i] == -32768 ? 32767 : -mono16[i]);
        const uint32_t l = (uint32_t)words[i] & 0x00FFFFFFu;
        const uint32_t r = (uint32_t)(-words[i]) & 0x00FFFFFFu;
        stereo24[i * 6] = (uint8_t)l;
        stereo24[i * 6 + 1] = (uint8_t)(l >> 8);
        stereo24[i * 6 + 2] = (uint8_t)(l >> 16);
        stereo24[i * 6 + 3] = (uint8_t)r;
        stereo24[i * 6 + 4] = (uint8_t)(r >> 8);
        stereo24[i * 6 + 5] = (uint8_t)(r >> 16);
        right24[i * 3] = (uint8_t)r;
        right24[i * 3 + 1] = (uint8_t)(r >> 8);
        right24[i * 3 + 2] = (uint8_t)(r >> 16);
        pairLow[i * 2] = low24[i];
        pairLow[i * 2 + 1] = (int32_t)((int32_t)r << 8) >> 8;
        pairHigh[i * 2] = high24[i];
        pairHigh[i * 2 + 1] = (int32_t)(r << 8);
        rightHigh[i] = (int32_t)(r << 8);
    }
    for (int n : counts) {
        expectPack(source(0, 0, 2, 16, 0, 2), nullptr, nullptr, pair16, n, 3, 1);
        expectPack(source(0, 0, 3, 24, 0, 2), nullptr, nullptr, stereo24, n, 2, 2);
        expectPack(source(0, 1, 3, 24, 0, 2), packed24, right24, nullptr, n, 2, 2);
        expectPack(source(0, 0, 4, 24, 0, 2), nullptr, nullptr, pairLow, n, 2, 2);
        expectPack(source(0, 0, 4, 24, 1, 2), nullptr, nullptr, pairHigh, n, 2, 2);
        expectPack(source(0, 1, 4, 24, 1, 2), high24, rightHigh, nullptr, n, 2, 2);
    }
}

void testGenericPackRejectsAnEmptyCall() {
    uint8_t out[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const QuantapTapSourceFormat f = source(1, 0, 4, 32, 0, 2);
    const QuantapDACFillPeaks peaks = quantap_tap_pack_generic(&f, nullptr, nullptr, nullptr, 0, 4, 2, nullptr, nullptr, nullptr, out);
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakL), bitsOf(0.f));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 1);
    const QuantapDACFillPeaks missing = quantap_tap_pack_generic(nullptr, nullptr, nullptr, nullptr, 2, 4, 2, nullptr, nullptr, nullptr, out);
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(missing.peakR), bitsOf(0.f));
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapGenericSourceLoadPolicyTests) {
    testFloatLayoutsMatchTheScalarRead();
    testIntegerLayoutsThatMissTheExactPack();
    testGenericPackRejectsAnEmptyCall();
}

} // namespace sub_3
