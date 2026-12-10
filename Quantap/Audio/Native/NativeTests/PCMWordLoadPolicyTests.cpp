#include "NativeTestAssert.hpp"
#include <memory>
#include "DSPQuantizerInternal.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapWAVHeader.hpp"
#include <cstdint>
#include <cstring>
#include "QuantapDbLin.hpp"
#include <cmath>
#include "QuantapStereoMix.hpp"
#include <vector>
#include "RTHandoff.hpp"
#include <atomic>
#include <thread>
#include "AudioDeadlinePolicy.h"
#include "DSPKnobPaintDoor.h"
#include "DSPLoopPressureDoor.h"
#include "HardLeaveDoor.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "SpectrumKnobPaintDoor.h"
#include "SpectrumFFT.h"
#include "TapHALDoor.h"
#include "TapDepthDoor.h"
#include <limits>

namespace sub_0 {
namespace {

void storeLE(uint8_t* p, int32_t w, int bytes) {
    const uint32_t u = static_cast<uint32_t>(w);
    p[0] = static_cast<uint8_t>(u);
    if (bytes > 1) p[1] = static_cast<uint8_t>(u >> 8);
    if (bytes > 2) p[2] = static_cast<uint8_t>(u >> 16);
    if (bytes > 3) p[3] = static_cast<uint8_t>(u >> 24);
}

void testLoadNativeAndStoreBytesRoundTrip() {
    uint8_t p[4] = {};
    storeLE(p, -1, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(p, 2), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 2), static_cast<int32_t>(0xFFFF0000u));

    storeLE(p, 0x7FFFFF, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(p, 3), 0x7FFFFF);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 3), static_cast<int32_t>(0x7FFFFF00u));

    storeLE(p, static_cast<int32_t>(0xFF800000), 3); // INT24_MIN as 24-bit word
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(p, 3), quantap::pcm::kInt24Min);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 3), static_cast<int32_t>(0x80000000u));

    storeLE(p, INT32_MIN, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(p, 4), INT32_MIN);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 4), INT32_MIN);
}

void testLoadLJ24In32LowAndHigh() {
    uint8_t p[4] = {};
    // 24-in-32 low, including sign.
    storeLE(p, 0x00ABCDEF, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 4, 24, 0), static_cast<int32_t>(0xABCDEF00u));
    storeLE(p, static_cast<int32_t>(0xFF800000), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 4, 24, 0), static_cast<int32_t>(0x80000000u));
    // High-aligned 24-in-32 is the 32-bit word itself.
    storeLE(p, static_cast<int32_t>(0x7FFFFF00u), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 4, 24, 1), static_cast<int32_t>(0x7FFFFF00u));
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadLJ(p, 4, 32, 0), static_cast<int32_t>(0x7FFFFF00u));
}

void testPackWrappersMatchStoreBytes() {
    uint8_t a[4] = {0xAA, 0xAA, 0xAA, 0xAA};
    uint8_t b[4] = {0xAA, 0xAA, 0xAA, 0xAA};
    packInt24LE(static_cast<int32_t>(0xAABBCCDDu), a);
    quantap::pcm::storeBytes(b, static_cast<int32_t>(0xAABBCCDDu), 3);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(a, b, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(a[3], 0xAA);
    packInt32LE(static_cast<int32_t>(0xAABBCCDDu), a);
    quantap::pcm::storeBytes(b, static_cast<int32_t>(0xAABBCCDDu), 4);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(a, b, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(readPackedWord(a, 4), quantap::pcm::loadNative(a, 4));
    QUANTAP_NATIVE_EXPECT_EQ(readPackedWord(a, 3), quantap::pcm::loadNative(a, 3));
}

void testUnsignedLEAndFourCC() {
    uint8_t p[4] = {};
    quantap::pcm::storeU16(p, 0xBEEF);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(p), 0xBEEF);
    quantap::pcm::storeU32(p, 0xAABBCCDDu);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(p), 0xAABBCCDDu);
    uint8_t cc[4] = {0, 0, 0, 0};
    quantap::pcm::storeFourCC(cc, "RIFF");
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(cc), quantap::pcm::kFourCCRiff);
    quantap::pcm::storeFourCC(cc, "WAVE");
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(cc), quantap::pcm::kFourCCWave);
    quantap::pcm::storeFourCC(cc, "fmt ");
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(cc), quantap::pcm::kFourCCFmt);
    quantap::pcm::storeFourCC(cc, "data");
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(cc), quantap::pcm::kFourCCData);
}

void testStorePCMWaveHeader() {
    uint8_t out[44];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::wav::storePCMHeader(out, 44, 2, kPCMIntRate48000, 6, 24, 1200u), 44);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 0), quantap::pcm::kFourCCRiff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 4), 36u + 1200u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 8), quantap::pcm::kFourCCWave);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 12), quantap::pcm::kFourCCFmt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 16), 16u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(out + 20), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(out + 22), 2u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 24), 48000u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 28), 48000u * 6u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(out + 32), 6u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(out + 34), 24u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 36), quantap::pcm::kFourCCData);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 40), 1200u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::wav::storePCMHeader(out, 43, 2, kPCMIntRate48000, 6, 24, 1200u), 0);
    uint32_t sentinel = 0xFFFFFFFFu;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::wav::storePCMHeader(out, 44, 2, kPCMIntRate44100, 4, 16, sentinel, sentinel), 44);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 4), sentinel);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU32(out + 40), sentinel);
}

void testPCMFullScaleConstants() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kInt16FullScale, 32768.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kInt24FullScale, 8388608.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kInt32FullScale, 2147483648.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kInt16Unit * quantap::pcm::kInt16FullScale, 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kInt24Unit * quantap::pcm::kInt24FullScale, 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::pcm::kLJUnit * quantap::pcm::kInt32FullScale, 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::kInt24Min, -8388608);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::kInt24Max, 8388607);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::kInt32FullScaleU, 0x80000000u);
}

void testLoadNative24() {
    uint8_t packed[3] = {0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative24(packed, 3, 0), quantap::pcm::kInt24Min);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative24(packed, 3, 1), quantap::pcm::kInt24Min);
    uint8_t low[4] = {0x00, 0x00, 0x80, 0x00};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative24(low, 4, 0), quantap::pcm::kInt24Min);
    uint8_t high[4] = {0x00, 0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative24(high, 4, 1), quantap::pcm::kInt24Min);
}

void testLoadNativeGrid() {
    uint8_t i16[2] = {0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNativeGrid(i16, 2, 16, 0), -32768);
    uint8_t packed[3] = {0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::pcm::loadNativeGrid(packed, 3, 24, 0), quantap::pcm::kInt24Min);
    uint8_t low[4] = {0x00, 0x00, 0x80, 0x00};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::pcm::loadNativeGrid(low, 4, 24, 0), quantap::pcm::kInt24Min);
    uint8_t high[4] = {0x00, 0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::pcm::loadNativeGrid(high, 4, 24, 1), quantap::pcm::kInt24Min);
    uint8_t i16in32[4] = {0x00, 0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNativeGrid(i16in32, 4, 16, 1), -32768);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(PCMWordLoadPolicyTests) {
    testLoadNativeAndStoreBytesRoundTrip();
    testLoadLJ24In32LowAndHigh();
    testPackWrappersMatchStoreBytes();
    testUnsignedLEAndFourCC();
    testStorePCMWaveHeader();
    testPCMFullScaleConstants();
    testLoadNative24();
    testLoadNativeGrid();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testDbToLinAndLinToDb() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap::dbToLin(0.0), 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::dbToLin(-6.0), std::pow(10.0, -6.0 / 20.0));
    QUANTAP_NATIVE_EXPECT_DBL(quantap::dbToLin(6.0), std::pow(10.0, 6.0 / 20.0));
    QUANTAP_NATIVE_EXPECT_FLOAT6(quantap::dbToLin(-6.0f), std::pow(10.0f, -6.0f / 20.0f));
    QUANTAP_NATIVE_EXPECT_DBL(quantap::linToDb(1.0), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::linToDb(0.5), 20.0 * std::log10(0.5));
    // fromDb / limiter dbToLin are this same amplitude law.
    QUANTAP_NATIVE_EXPECT_DBL(quantap::dbToLin(-0.1), std::pow(10.0, -0.1 / 20.0));
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(QuantapDbLinPolicyTests) {
    testDbToLinAndLinToDb();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void fillRamp(std::vector<double>& v, double start, double step) {
    for (size_t i = 0; i < v.size(); ++i) {
        v[i] = start + step * static_cast<double>(i);
    }
}

void testConstantLerpAliasesB() {
    constexpr int n = 5;
    std::vector<double> dry(n), wet(n), out(n);
    fillRamp(dry, -1.25, 0.5);
    fillRamp(wet, 2.0, -0.25);
    out = wet;
    const double w = 0.3;
    quantap::mix::lerp(out.data(), dry.data(), out.data(), w, n);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], quantap::native_test::unfusedLerp(dry[i], wet[i], w));
    }
}

void testVaryingLerpAliasesA() {
    constexpr int n = 7;
    std::vector<double> dry(n), wet(n), weight(n);
    fillRamp(dry, 0.0, 0.1);
    fillRamp(wet, 1.0, -0.05);
    fillRamp(weight, 0.0, 1.0 / 6.0);
    std::vector<double> dest = wet;
    quantap::mix::lerp(dest.data(), dest.data(), dry.data(), weight.data(), n);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(dest[i], quantap::native_test::unfusedLerp(wet[i], dry[i], weight[i]));
    }
}

void testZeroAndUnityLeaveEndpoints() {
    constexpr int n = 3;
    const std::vector<double> a = {1.0, 2.0, 3.0};
    const std::vector<double> b = {4.0, 5.0, 6.0};
    std::vector<double> out = {9.0, 9.0, 9.0};
    quantap::mix::lerp(out.data(), a.data(), b.data(), 0.0, n);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], a[i]);
    }
    quantap::mix::lerp(out.data(), a.data(), b.data(), 1.0, n);
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], b[i]);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(QuantapStereoMixPolicyTests) {
    testConstantLerpAliasesB();
    testVaryingLerpAliasesA();
    testZeroAndUnityLeaveEndpoints();
}

} // namespace sub_2

namespace sub_3 {
namespace {

constexpr uint64_t kRounds = 200000;

struct Wide {
    uint64_t word[16];
};

Wide wideOf(uint64_t k) {
    Wide w{};
    for (uint64_t& x : w.word) x = k;
    return w;
}

bool whole(const Wide& w) {
    for (uint64_t x : w.word) {
        if (x != w.word[0]) return false;
    }
    return true;
}

void testSeqlockReadersNeverSeeATornValue() {
    Seqlock<Wide> lock(wideOf(0));
    std::atomic<bool> writerPublished{false};
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        lock.write(wideOf(1));
        writerPublished.store(true, std::memory_order_release);
        for (uint64_t k = 2; !stop.load(std::memory_order_acquire); ++k) lock.write(wideOf(k));
    });
    while (!writerPublished.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    uint64_t torn = 0;
    uint64_t backwards = 0;
    uint64_t accepted = 0;
    Wide last = wideOf(0);
    for (uint64_t i = 0; i < kRounds; ++i) {
        const uint64_t before = last.word[0];
        if (!lock.tryRead(last)) {
            if (last.word[0] != before) ++torn; // failed read must keep lastGood
            continue;
        }
        ++accepted;
        if (!whole(last)) ++torn;
        if (last.word[0] < before) ++backwards;
    }
    const Wide control = lock.read();
    stop.store(true, std::memory_order_release);
    writer.join();
    QUANTAP_NATIVE_EXPECT_EQ(torn, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(backwards, 0u);
    QUANTAP_NATIVE_EXPECT(accepted > 0);
    QUANTAP_NATIVE_EXPECT(whole(control));
    QUANTAP_NATIVE_EXPECT(lock.version() > 0);
}

void testRTRingKeepsOrderAndLosesNothing() {
    RTRing<uint64_t, 64> ring;
    std::thread producer([&] {
        for (uint64_t k = 0; k < kRounds;) {
            if (ring.push(k)) {
                ++k;
            } else {
                std::this_thread::yield();
            }
        }
    });
    uint64_t expected = 0;
    uint64_t outOfOrder = 0;
    while (expected < kRounds) {
        uint64_t v = 0;
        if (!ring.pop(v)) {
            std::this_thread::yield();
            continue;
        }
        if (v != expected) ++outOfOrder;
        expected = v + 1;
    }
    producer.join();
    QUANTAP_NATIVE_EXPECT_EQ(outOfOrder, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(ring.size(), 0u);
}

std::atomic<int64_t> gLivePayloads{0};

struct Payload {
    explicit Payload(uint64_t k) : a(k), b(~k) { gLivePayloads.fetch_add(1, std::memory_order_relaxed); }
    ~Payload() { gLivePayloads.fetch_sub(1, std::memory_order_relaxed); }
    uint64_t a;
    uint64_t b;
};

void testRTMailboxHandsOffWholeObjectsWithoutLeaks() {
    {
        RTMailbox<Payload> box;
        std::atomic<bool> stop{false};
        uint64_t torn = 0;
        uint64_t backwards = 0;
        uint64_t taken = 0;
        Payload* live = nullptr;
        std::thread rt([&] {
            while (!stop.load(std::memory_order_acquire)) {
                Payload* next = box.take();
                if (next == nullptr) continue;
                ++taken;
                if (next->b != ~next->a) ++torn;
                if (live != nullptr && next->a <= live->a) ++backwards;
                box.retire(live);
                live = next;
            }
        });
        for (uint64_t k = 1; k <= kRounds / 10; ++k) box.post(std::make_unique<Payload>(k).release());
        while (box.hasPending()) {
            box.collect();
            std::this_thread::yield();
        }
        stop.store(true, std::memory_order_release);
        rt.join();
        box.clear();
        QUANTAP_NATIVE_EXPECT_EQ(torn, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(backwards, 0u);
        QUANTAP_NATIVE_EXPECT(taken > 0);
        QUANTAP_NATIVE_EXPECT(live != nullptr);
        if (live != nullptr) {
            QUANTAP_NATIVE_EXPECT_EQ(live->a, kRounds / 10);
        }
        QUANTAP_NATIVE_EXPECT_EQ(gLivePayloads.load(), 1);
        auto owned = std::unique_ptr<Payload>(live);
    }
    QUANTAP_NATIVE_EXPECT_EQ(gLivePayloads.load(), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(RTHandoffFuzzTests) {
    testSeqlockReadersNeverSeeATornValue();
    testRTRingKeepsOrderAndLosesNothing();
    testRTMailboxHandsOffWholeObjectsWithoutLeaks();
}

} // namespace sub_3

namespace sub_4 {
namespace {

void testBitExactAndTapIOGates() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_diagnostic_may_follow_music_clock(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_diagnostic_may_follow_music_clock(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_start_gate_may_arm(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_start_gate_may_arm(1), 0);
}

void testListenStartActionMatrix() {
    const double rates[] = {0, 7999, 8000, kPCMRate44100, kPCMRate48000, kPCMRate96000};
    int seenGo = 0;
    int seenRestamp = 0;
    int seenHold = 0;
    for (int match = 0; match <= 1; ++match) {
        for (int lost = 0; lost <= 1; ++lost) {
            for (double hz : rates) {
                const int unmute = quantap_mix_hunt_ready_may_unmute(match, lost, hz);
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_listen_start_may_unmute(match, lost, hz), unmute);
                for (int dac = 0; dac <= 1; ++dac) {
                    for (int reclock = 0; reclock <= 1; ++reclock) {
                        const int want = unmute == 0
                                             ? quantapListenHoldMuted
                                         : (dac != 0 && reclock != 0)
                                             ? quantapListenGoLive
                                             : quantapListenRestampOutput;
                        const int got = quantap_listen_start_action(
                            match, lost, hz, dac, reclock);
                        QUANTAP_NATIVE_EXPECT_EQ(got, want);
                        if (got == quantapListenGoLive) {
                            seenGo = 1;
                        } else if (got == quantapListenRestampOutput) {
                            seenRestamp = 1;
                        } else {
                            seenHold = 1;
                        }
                    }
                }
            }
        }
    }
    QUANTAP_NATIVE_EXPECT(seenGo != 0);
    QUANTAP_NATIVE_EXPECT(seenRestamp != 0);
    QUANTAP_NATIVE_EXPECT(seenHold != 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_listen_start_action(1, 0, kPCMRate44100, 1, 1), quantapListenGoLive);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_start_action(1, 0, kPCMRate44100, 0, 1), quantapListenRestampOutput);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_listen_start_action(0, 0, kPCMRate48000, 1, 1), quantapListenHoldMuted);
}

void testSilenceResetNeverCutsFDL() {
    const int frames[] = {
        std::numeric_limits<int>::min(),
        -8,
        -1,
        0,
        1,
        63,
        64,
        4095,
        4096,
        8192,
        std::numeric_limits<int>::max(),
    };
    const int blocks[] = {
        std::numeric_limits<int>::min(),
        -1,
        0,
        1,
        64,
        4096,
        std::numeric_limits<int>::max(),
    };
    for (int silent = 0; silent <= 1; ++silent) {
        for (int silentFrames : frames) {
            for (int blockFrames : blocks) {
                QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_silence_reset_action(), 0);
            }
        }
    }
}

void testMixClockBroadcastAndDumpIdentity() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_mix_clock_broadcast_hz(192000.0), 192000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_mix_clock_broadcast_hz(kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(96000.0, 192000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(kPCMRate48000, kPCMRate192000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(88200.0, 176400.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(192000.0, 192000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_broadcast_is_detour(0.0, 192000.0), 0);

    const uint32_t loopback = 11;
    const uint32_t output = 22;
    const uint32_t tap = 33;
    const uint32_t localDAC = 44;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(loopback, loopback, 0, output, tap), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(tap, loopback, 0, output, tap), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_dump_is_music(0, loopback, 0, output, tap), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(output, 0, 1, output, tap), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(tap, 0, 1, output, tap), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(output, loopback, 0, output, tap), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_music(output, 0, 1, output, output), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_device(tap, loopback, 0, output, tap, localDAC, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_device(tap, loopback, 0, output, tap, localDAC, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_device(output, loopback, 1, output, tap, localDAC, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_dump_is_device(tap, loopback, 0, output, tap, tap, 1), 0);
}

void testSpectrumHoldAndImageSplit() {
    constexpr double clipDb = 48;
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_image_split_delta_db(1, 1, clipDb), 0.0);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_image_split_delta_db(10, 1, clipDb) != 0);

    const double minRate = quantap_pcm_min_rate();
    const int live441 = (kPCMRate44100 >= minRate) ? 1 : 0;
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_spectrum_hold_dsp_sample_rate(kPCMRate44100, 4, live441), kPCMRate176400);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hold_tap_frames_for_fft(4096, 4), 1024);

    std::vector<float> tap(4, 1.f);
    std::vector<float> dest(16, 0.f);
    const int wrote = quantap_spectrum_hold_expand(tap.data(), 2, 2, dest.data(), 16);
    QUANTAP_NATIVE_EXPECT(wrote > 0);
}

void testDSPLoadQualityNeverSacrifices() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_diagnostic_hold_stride(), 8);
    const double usages[] = {
        NAN, INFINITY, -INFINITY, -1, 0, 0.5, 0.999, 1.0, 1.0000001, 1.5, 16};
    const uint64_t overBudget[] = {0, 1, 7, 8, 9, UINT64_MAX};
    const int lengths[] = {16, 1048576};
    const int multipliers[] = {1, 2, 3, 4, 8, 16, 32};
    for (double usage : usages) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_load_may_demote_qos(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_load_may_use_time_constraint(), 0);
        for (int L : multipliers) {
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_load_may_degrade_last_stage(), 0);
        }
        for (int length : lengths) {
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_load_may_shorten_taps(), 0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_load_tap_length(length), length);
        }
        for (uint64_t blocks : overBudget) {
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_load_may_change_l(), 0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_load_may_change_l(), 0);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_load_dither(2), quantapDSPDitherHPTPDF);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_load_dither(16), quantapDSPDitherHPTPDFShaped);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_load_may_pack_diagnostic_hold(1, 0, 0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_load_may_pack_diagnostic_hold(1, 0, 1, 0, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_load_may_pack_diagnostic_hold(0, 1, 1, 1, 1), 1);
}

void testCadenceWindowAndLoopPressureTapIn() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(kPCMRate44100, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(kPCMRate44100, kPCMRate44100, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(kPCMRate48000, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(0.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(kPCMRate44100, 0.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_cadence_window_matches_wanted(kPCMRate44100, NAN, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_loop_pressure_tap_in_pressed(3, 4, 1, 0.1, 1.9, 2.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_loop_pressure_tap_in_pressed(20, 1, 1, 0.2, 0.1, 2.0), 1);
}

void testHardLeaveLogNotifyKeepToken() {
    const char* token = quantap_hard_leave_log_token(quantapHardLeaveLogNotifyKeep);
    if (token == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
    } else {
        QUANTAP_NATIVE_EXPECT(std::strcmp(token, "hard_leave_notify_keep") == 0);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(ResidualPolicyShellPolicyTests) {
    testBitExactAndTapIOGates();
    testListenStartActionMatrix();
    testSilenceResetNeverCutsFDL();
    testMixClockBroadcastAndDumpIdentity();
    testSpectrumHoldAndImageSplit();
    testDSPLoadQualityNeverSacrifices();
    testCadenceWindowAndLoopPressureTapIn();
    testHardLeaveLogNotifyKeepToken();
}

} // namespace sub_4
