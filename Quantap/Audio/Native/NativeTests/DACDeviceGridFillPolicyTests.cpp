#include "TapPathTestSupport.hpp"
#include "QuantapTestHooks.h"
#include "NativeTestAssert.hpp"
#include "DACDeadline.h"
#include "QuantapStereoInt24.hpp"
#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>
#include <AudioToolbox/AudioToolbox.h>
#include <cstddef>
#include <cstring>

namespace sub_DACDeviceGridFillPolicyTests {
namespace {

void testWriteWordWritesOnlyTheContainerBytesLittleEndian() {
    uint8_t buf[5];
    std::memset(buf, 0xAA, sizeof(buf));
    quantap_dac_write_word_bytes((int32_t)0x88776655u, buf, 2);
    QUANTAP_NATIVE_EXPECT_EQ(buf[0], 0x55);
    QUANTAP_NATIVE_EXPECT_EQ(buf[1], 0x66);
    QUANTAP_NATIVE_EXPECT_EQ(buf[2], 0xAA);
    quantap_dac_write_word_bytes((int32_t)0x88776655u, buf, 3);
    QUANTAP_NATIVE_EXPECT_EQ(buf[2], 0x77);
    quantap_dac_write_word_bytes((int32_t)0x88776655u, buf, 4);
    QUANTAP_NATIVE_EXPECT_EQ(buf[3], 0x88);
}

void testDeviceGridSoftwareVolumeAndUnity() {
    int32_t bits = 0;
    int32_t shift = 0;
    quantap_dac_device_grid(4, 24, 1, &bits, &shift);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(shift, 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int16(0x80, 3), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_narrowed_to_int24(INT32_MAX), 0x7FFFFF);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unity_copies_packed_bytes(4, 4, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unity_copies_packed_bytes(2, 4, 32), 0);
    const int32_t word = quantap_software_volume_word(1001, 0.5, 16, 0, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(word, 501);
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_software_volume_scale(NAN, 2, 32)) == 0);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_software_volume_scale(0.5, 2, 32) - 0.5 * 65536.0) < 1e-9);
}

void testIntegerFillPeaksOnOneStereoFrame() {
    const int16_t sample = 1000;
    uint8_t packed[4];
    const uint16_t u = (uint16_t)sample;
    packed[0] = (uint8_t)u;
    packed[1] = (uint8_t)(u >> 8);
    packed[2] = packed[0];
    packed[3] = packed[1];
    float dest[2] = {};
    auto abl = quantap::native_test::makeStereoABL(dest, 4);
    uint32_t state = 0x5EEDA11Du;
    double prevL = 0.0;
    double prevR = 0.0;
    const QuantapDACFillPeaks peaks = quantap_dac_fill_integer(
        &abl,
        packed,
        1,
        1,
        2,
        2,
        16,
        0,
        0.5f,
        0.5f,
        &state,
        &prevL,
        &prevR);
    QUANTAP_NATIVE_EXPECT_FLOAT5(peaks.peakL, (float)sample / 32768.f);
    QUANTAP_NATIVE_EXPECT(state != 0x5EEDA11Du);
}

void testUnityInt24FourWideKeepsBytesAndPeaks() {
    constexpr int frames = 7;
    const int32_t words[14] = {
        0, 1, -1, 0x7FFFFF, -0x800000, 0x123456, 0x80, -2, 42, -42, 0x00FF00, 0x0000FF, -0x800000, 0x7FFFFF};
    uint8_t packed[frames * 6];
    for (int i = 0; i < frames * 2; i++) {
        const uint32_t u = (uint32_t)words[i] & 0x00FFFFFFu;
        packed[i * 3] = (uint8_t)u;
        packed[i * 3 + 1] = (uint8_t)(u >> 8);
        packed[i * 3 + 2] = (uint8_t)(u >> 16);
    }
    int32_t maxL = 0;
    int32_t maxR = 0;
    for (int i = 0; i < frames; i++) {
        const int32_t a = words[i * 2] < 0 ? -words[i * 2] : words[i * 2];
        const int32_t b = words[i * 2 + 1] < 0 ? -words[i * 2 + 1] : words[i * 2 + 1];
        if (a > maxL) maxL = a;
        if (b > maxR) maxR = b;
    }
    const float wantL = (float)((double)maxL / 8388608.0);
    const float wantR = (float)((double)maxR / 8388608.0);
    QUANTAP_NATIVE_EXPECT(peakOfInt24x4(loadStereoInt24x4(packed).left) == 1.f);
    uint8_t left[frames * 4];
    uint8_t right[frames * 4];
    // AudioBufferList only stores one AudioBuffer. The second slot has to sit
    // in the following storage or the write lands on the saved return address.
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    static_assert(offsetof(decltype(abl), second) == offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer));
    abl.list.mNumberBuffers = 2;
    abl.list.mBuffers[0] = {1, (UInt32)(frames * 3), left};
    abl.second = {1, (UInt32)(frames * 3), right};
    const QuantapDACFillPeaks planar = quantap_dac_fill_integer(
        &abl.list, packed, frames, frames, 3, 3, 24, 0, 1.f, 1.f, nullptr, nullptr, nullptr);
    for (int i = 0; i < frames; i++) {
        QUANTAP_NATIVE_EXPECT(std::memcmp(left + i * 3, packed + i * 6, 3) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(right + i * 3, packed + i * 6 + 3, 3) == 0);
    }
    QUANTAP_NATIVE_EXPECT(planar.peakL == wantL);
    QUANTAP_NATIVE_EXPECT(planar.peakR == wantR);
    uint8_t inter[frames * 6];
    auto one = quantap::native_test::makeStereoABL(inter, sizeof(inter));
    const QuantapDACFillPeaks copied = quantap_dac_fill_integer(
        &one, packed, frames, frames, 3, 3, 24, 0, 1.f, 1.f, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(std::memcmp(inter, packed, sizeof(packed)) == 0);
    QUANTAP_NATIVE_EXPECT(copied.peakL == wantL);
    QUANTAP_NATIVE_EXPECT(copied.peakR == wantR);
    int32_t wideL[frames];
    int32_t wideR[frames];
    abl.list.mBuffers[0] = {1, (UInt32)sizeof(wideL), wideL};
    abl.second = {1, (UInt32)sizeof(wideR), wideR};
    (void)quantap_dac_fill_integer(
        &abl.list, packed, frames, frames, 3, 4, 32, 0, 1.f, 1.f, nullptr, nullptr, nullptr);
    for (int i = 0; i < frames; i++) {
        const int32_t l = (int32_t)((uint32_t)words[i * 2] << 8);
        const int32_t r = (int32_t)((uint32_t)words[i * 2 + 1] << 8);
        QUANTAP_NATIVE_EXPECT_EQ(wideL[i], l);
        QUANTAP_NATIVE_EXPECT_EQ(wideR[i], r);
    }
    (void)quantap_dac_fill_integer(
        &abl.list, packed, frames, frames, 3, 4, 24, 0, 1.f, 1.f, nullptr, nullptr, nullptr);
    for (int i = 0; i < frames; i++) {
        QUANTAP_NATIVE_EXPECT_EQ(wideL[i], words[i * 2]);
        QUANTAP_NATIVE_EXPECT_EQ(wideR[i], words[i * 2 + 1]);
    }
}

void testFillIntegerNeonMatrixAndExtremes() {
    const int pipeBpsList[] = {2, 3, 4};
    const int containerList[] = {2, 3, 4};
    const int alignedList[] = {0, 1};
    const int gotList[] = {0, 1, 3, 4, 7, 8, 9, 15, 17};

    for (int pipeBPS : pipeBpsList) {
        for (int containerBytes : containerList) {
            if (pipeBPS > containerBytes) continue;
            for (int alignedHigh : alignedList) {
                if (containerBytes < 4 && alignedHigh != 0) continue;
                const int outBits = alignedHigh ? 32 : (pipeBPS * 8);
                for (int got : gotList) {
                    const int total = 17;
                    std::vector<uint8_t> packed(static_cast<size_t>(std::max(got, 1) * pipeBPS * 2), 0);
                    for (int f = 0; f < got; ++f) {
                        const int32_t wl = (f == 0) ? INT32_MIN : ((f * 131071) & 0x7FFFFFFF);
                        const int32_t wr = (f == 1) ? INT32_MIN : (-(f * 65537));
                        const uint32_t ul = static_cast<uint32_t>(wl) >> (32 - pipeBPS * 8);
                        const uint32_t ur = static_cast<uint32_t>(wr) >> (32 - pipeBPS * 8);
                        for (int b = 0; b < pipeBPS; ++b) {
                            packed[static_cast<size_t>(f * 2 * pipeBPS + b)] = static_cast<uint8_t>(ul >> (b * 8));
                            packed[static_cast<size_t>((f * 2 + 1) * pipeBPS + b)] = static_cast<uint8_t>(ur >> (b * 8));
                        }
                    }
                    std::vector<uint8_t> out(static_cast<size_t>(total * containerBytes * 2), 0xAA);
                    auto abl = quantap::native_test::makeStereoABL(out.data(), static_cast<UInt32>(out.size()));
                    uint32_t rng = 0x5EEDA11Du;
                    double prevL = 0.0;
                    double prevR = 0.0;
                    const QuantapDACFillPeaks peaks = quantap_dac_fill_integer(
                        &abl,
                        packed.data(),
                        got,
                        total,
                        pipeBPS,
                        containerBytes,
                        outBits,
                        0,
                        0.75f,
                        0.75f,
                        &rng,
                        &prevL,
                        &prevR);
                    QUANTAP_NATIVE_EXPECT(std::isfinite(peaks.peakL));
                    QUANTAP_NATIVE_EXPECT(std::isfinite(peaks.peakR));
                    QUANTAP_NATIVE_EXPECT(peaks.peakL >= 0.f && peaks.peakR >= 0.f);
                }
            }
        }
    }

    // Extreme / non-finite gains stay finite and safe on INT16_MIN and INT32_MIN.
    const int16_t min16[4] = {INT16_MIN, INT16_MIN, 32767, -32768};
    uint8_t outBuf[16] = {};
    auto abl = quantap::native_test::makeStereoABL(outBuf, sizeof(outBuf));
    for (float g : {0.0f, 1.0f, 1e6f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        const QuantapDACFillPeaks p = quantap_dac_fill_integer(
            &abl, reinterpret_cast<const uint8_t*>(min16), 2, 2, 2, 4, 32, 0, g, g, nullptr, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(std::isfinite(p.peakL));
        QUANTAP_NATIVE_EXPECT(std::isfinite(p.peakR));
    }
}

} // namespace

int runDACDeviceGridFillPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testWriteWordWritesOnlyTheContainerBytesLittleEndian();
    testDeviceGridSoftwareVolumeAndUnity();
    testIntegerFillPeaksOnOneStereoFrame();
    testUnityInt24FourWideKeepsBytesAndPeaks();
    testFillIntegerNeonMatrixAndExtremes();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DACDeviceGridFillPolicyTests
