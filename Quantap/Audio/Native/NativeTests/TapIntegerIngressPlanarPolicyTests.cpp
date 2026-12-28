#include "NativeTestAssert.hpp"
#include "TapPackTestHelpers.hpp"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "DeviceWatchBridge.h"
#include "HuntPackEngineLive.h"
#include "TapDepthBridge.h"
#include <CoreAudio/AudioHardware.h>

namespace sub_0 {
namespace {

using quantap::native_test::tap_pack::scalarWordIngress;
inline auto scalarWord(auto... a) { return scalarWordIngress(a...); }
using quantap::native_test::tap_pack::scalarPeakIngress;
inline auto scalarPeak(auto... a) { return scalarPeakIngress(a...); }
using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

struct PlanarList {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[2];
};

void expectPack(
    int container, int bits, int alignedHigh, int channels, int frames, int seed) {
    const int ch = channels > 1 ? 2 : 1;
    const int srcBytes = frames * container;
    std::vector<uint8_t> left((size_t)srcBytes + 16, 0xA5);
    std::vector<uint8_t> right((size_t)srcBytes + 16, 0xA5);
    for (int i = 0; i < srcBytes; ++i) {
        left[(size_t)i] = (uint8_t)(seed + i * 17);
        right[(size_t)i] = (uint8_t)(seed * 3 + i * 29);
    }
    std::vector<int32_t> want((size_t)frames * 2, 0);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < frames; ++i) {
        const int32_t wl = scalarWord(left.data() + i * container, container, bits, alignedHigh);
        const int32_t wr = ch == 1
                               ? wl
                               : scalarWord(right.data() + i * container, container, bits, alignedHigh);
        want[(size_t)i * 2] = wl;
        want[(size_t)i * 2 + 1] = wr;
        const float aL = scalarPeak(wl);
        const float aR = scalarPeak(wr);
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    std::vector<uint8_t> out((size_t)frames * 8 + 8, 0xA5);
    PlanarList list{};
    list.mNumberBuffers = ch == 1 ? 1 : 2;
    list.mBuffers[0].mNumberChannels = 1;
    list.mBuffers[0].mDataByteSize = (UInt32)srcBytes;
    list.mBuffers[0].mData = left.data();
    list.mBuffers[1].mNumberChannels = 1;
    list.mBuffers[1].mDataByteSize = (UInt32)srcBytes;
    list.mBuffers[1].mData = right.data();
    const auto plan = quantap::native_test::makeIntegerTapPlan(channels, container, bits, alignedHigh, 1);
    float gotL = -1;
    float gotR = -1;
    const bool ok = packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, frames, out.data(), &gotL, &gotR);
    QUANTAP_NATIVE_EXPECT(ok);
    QUANTAP_NATIVE_EXPECT(std::memcmp(out.data(), want.data(), (size_t)frames * 8) == 0);
    for (int i = 0; i < 8; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[(size_t)frames * 8 + i], 0xA5);
    expectBits(gotL, wantL);
    expectBits(gotR, wantR);
}

void testPlanarMatrix() {
    const int containers[] = {1, 2, 3, 4, 5};
    const int frames[] = {1, 3, 4, 5, 7, 8, 9, 13};
    const int channels[] = {0, 1, 2};
    for (int container : containers) {
        for (int n : frames) {
            for (int ch : channels) {
                const int bits = container >= 4 ? 24 : 16;
                expectPack(container, bits, 0, ch, n, 11 + container + n);
                if (container == 4) {
                    expectPack(container, 24, 1, ch, n, 40 + n);
                    expectPack(container, 32, 0, ch, n, 70 + n);
                    expectPack(container, 32, 1, ch, n, 90 + n);
                }
            }
        }
    }
}

void testPlanarKnownWords() {
    alignas(16) int16_t left[8] = {1, -1, -32768, 0, 2, 3, 4, 5};
    alignas(16) int16_t right[8] = {2, 0, 0, 0, -1, 7, 8, 9};
    PlanarList list{};
    list.mNumberBuffers = 2;
    list.mBuffers[0] = {1, sizeof(left), left};
    list.mBuffers[1] = {1, sizeof(right), right};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 2, 16, 0, 1);
    int32_t out[16] = {};
    float peakL = 0;
    float peakR = 0;
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 8, reinterpret_cast<uint8_t*>(out), &peakL, &peakR));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 65536);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], 131072);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], (int32_t)0xFFFF0000);
    QUANTAP_NATIVE_EXPECT_EQ(out[4], (int32_t)0x80000000);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < 8; ++i) {
        const float aL = scalarPeak((int32_t)((uint32_t)(uint16_t)left[i] << 16));
        const float aR = scalarPeak((int32_t)((uint32_t)(uint16_t)right[i] << 16));
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    expectBits(peakL, wantL);
    expectBits(peakR, wantR);
}

void testPlanarInt24Min() {
    const uint8_t left[12] = {0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0};
    const uint8_t right[12] = {0xFF, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0, 0, 0, 0, 0, 0};
    PlanarList list{};
    list.mNumberBuffers = 2;
    list.mBuffers[0] = {1, 12, const_cast<uint8_t*>(left)};
    list.mBuffers[1] = {1, 12, const_cast<uint8_t*>(right)};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 3, 24, 0, 1);
    int32_t out[8] = {};
    float peakL = 0;
    float peakR = 0;
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 4, reinterpret_cast<uint8_t*>(out), &peakL, &peakR));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], (int32_t)0x80000000);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], (int32_t)0xFFFFFF00);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], 256);
    QUANTAP_NATIVE_EXPECT_EQ(out[3], 512);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < 4; ++i) {
        const float aL = scalarPeak(scalarWord(left + i * 3, 3, 24, 0));
        const float aR = scalarPeak(scalarWord(right + i * 3, 3, 24, 0));
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    expectBits(peakL, wantL);
    expectBits(peakR, wantR);
}

void testPlanarLow24In32() {
    const int32_t left[4] = {0x00123456, (int32_t)0x00800000, -1, 0};
    const int32_t right[4] = {1, 2, 3, 4};
    PlanarList list{};
    list.mNumberBuffers = 2;
    list.mBuffers[0] = {1, sizeof(left), const_cast<int32_t*>(left)};
    list.mBuffers[1] = {1, sizeof(right), const_cast<int32_t*>(right)};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 4, 24, 0, 1);
    int32_t out[8] = {};
    float peakL = 0;
    float peakR = 0;
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 4, reinterpret_cast<uint8_t*>(out), &peakL, &peakR));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], (int32_t)0x12345600);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], (int32_t)0x80000000);
    QUANTAP_NATIVE_EXPECT_EQ(out[4], (int32_t)0xFFFFFF00);
    expectBits(peakL, 1.0f);
}

void testPlanarRejectsAndNullPeaks() {
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 2, 0, 0, 1);
    uint8_t out[8] = {};
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(nullptr, &plan, 1, out, nullptr, nullptr));
    PlanarList list{};
    list.mNumberBuffers = 1;
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(reinterpret_cast<AudioBufferList*>(&list), nullptr, 1, out, nullptr, nullptr));
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(reinterpret_cast<AudioBufferList*>(&list), &plan, 0, out, nullptr, nullptr));
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(reinterpret_cast<AudioBufferList*>(&list), &plan, 1, nullptr, nullptr, nullptr));
    list.mNumberBuffers = 1;
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(reinterpret_cast<AudioBufferList*>(&list), &plan, 1, out, nullptr, nullptr));
    alignas(2) uint8_t sample[2] = {1, 0};
    list.mBuffers[0] = {1, 2, sample};
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 1, out, nullptr, nullptr));
    const auto* words = reinterpret_cast<const int32_t*>(out);
    QUANTAP_NATIVE_EXPECT_EQ(words[0], 65536);
    QUANTAP_NATIVE_EXPECT_EQ(words[1], 65536);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapIntegerIngressPlanarPolicyTests) {
    testPlanarKnownWords();
    testPlanarInt24Min();
    testPlanarLow24In32();
    testPlanarMatrix();
    testPlanarRejectsAndNullPeaks();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void trampoline(void*) {}

void testDeviceWatchStartRejectsNull() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    QuantapDeviceWatch* out = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_device_watch_start(nullptr, nullptr, &out), illegal);
    QUANTAP_NATIVE_EXPECT(out == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_device_watch_start(trampoline, nullptr, nullptr), illegal);
}

void testDeviceWatchStopNullOk() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_device_watch_stop(nullptr), noErr);
}

void testDeviceWatchStartStopRoundTrip() {
    QuantapDeviceWatch* watch = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_device_watch_start(trampoline, nullptr, &watch), noErr);
    QUANTAP_NATIVE_EXPECT(watch != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_device_watch_stop(watch), noErr);
}

constexpr int kWindow = 16384; // quantapDepthWindowFrames
constexpr float kMinPad = 0.95f;

void testTapDepthTooFewSamples() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(10, 0, 16, kWindow, kMinPad), quantapTapDepthModified24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(17, 0, 17, kWindow, kMinPad), quantapTapDepthModified24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_depth_verdict(kWindow - 1, 0, kWindow - 1, kWindow, kMinPad),
        quantapTapDepthModified24);
}

void testTapDepthNoMaterialPerfect16() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(100, 0, 100, kWindow, kMinPad), quantapTapDepthModified24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(kWindow, 0, kWindow, kWindow, kMinPad), quantapTapDepthPerfect16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_depth_verdict(kWindow + 1, 0, kWindow + 1, kWindow, kMinPad),
        quantapTapDepthPerfect16);
}

void testTapDepthMaterialHighPadModified() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(190, 10, 200, kWindow, kMinPad), quantapTapDepthModified24);
}

void testTapDepthMaterialLowPadPerfect24() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_depth_verdict(100, 50, 200, kWindow, kMinPad), quantapTapDepthPerfect24);
}

void testMixHuntPackGridBits() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_pack_grid_bits(32), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_pack_grid_bits(24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_pack_grid_bits(16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_pack_grid_bits(8), 0);
}

void testMixHuntPackLiveHz() {
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_mix_hunt_pack_live_hz(kPCMRate96000, kPCMRate44100, kPCMRate176400, 1), kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_mix_hunt_pack_live_hz(0.0, kPCMRate44100, kPCMRate176400, 1), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_mix_hunt_pack_live_hz(0.0, kPCMRate44100, kPCMRate44100, 0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_mix_hunt_pack_live_hz(0.0, 0.0, kPCMRate48000, 1), kPCMRate48000);
}

void testMixHuntPackMatches() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(96000.0, 24, 96000.0, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(kPCMRate44100, 16, kPCMRate44100, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(kPCMRate44100, 24, kPCMRate96000, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(kPCMRate96000, 24, kPCMRate44100, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(96000.0, 16, 96000.0, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(0.0, 24, 96000.0, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hunt_pack_matches(7999.0, 24, 96000.0, 24), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapMiscBridgePolicyTests) {
    testDeviceWatchStartRejectsNull();
    testDeviceWatchStopNullOk();
    testDeviceWatchStartStopRoundTrip();
    testTapDepthTooFewSamples();
    testTapDepthNoMaterialPerfect16();
    testTapDepthMaterialHighPadModified();
    testTapDepthMaterialLowPadPerfect24();
    testMixHuntPackGridBits();
    testMixHuntPackLiveHz();
    testMixHuntPackMatches();
}

} // namespace sub_1
