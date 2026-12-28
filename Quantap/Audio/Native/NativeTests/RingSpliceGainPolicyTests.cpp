#include "QuantapTestHooks.h"
#include "NativeTestAssert.hpp"
#include "DACDeadlineGain.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "PCMFanoutRT.h"
#include "QuantapPCMSplice.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapWake.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>
#include "SignalPathPresentationBridge.h"
#include "SessionOrchestrationBridge.h"
#include "AudioDeadlinePolicy.h"
#include "SourceToSinkInternal.hpp"
#include "Control.h"
#include "KeepLeaveBridge.h"
#include "PolicyTables.h"
#include "SessionExecutionInternal.h"
#include "SessionExecutionHostRunBridge.h"
#include "GridHuntApplyOrchestrator.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "StartIngestExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "SourceToSink.h"
#include "SessionExecutionControlState.h"

namespace sub_0 {
namespace {

namespace pcm = quantap::pcm;

int64_t expectedOnGrid(int32_t v, int inBytes, int bits) {
    const int inBits = 8 * inBytes;
    if (bits >= inBits) return (int64_t)v * ((int64_t)1 << (bits - inBits));
    const int s = inBits - bits;
    const int64_t half = (int64_t)1 << (s - 1);
    int64_t r = ((int64_t)v + (v >= 0 ? half : -half)) / ((int64_t)1 << s);
    const int64_t hi = ((int64_t)1 << (bits - 1)) - 1;
    return r > hi ? hi : r;
}

void testSinkRepackAllDepths() {
    constexpr int kFrames = 64;
    quantap_pcm_ring_sink_scratch_reserve(kFrames * 8);
    for (int inBytes = 2; inBytes <= 4; ++inBytes) {
        for (int outBytes = 2; outBytes <= 4; ++outBytes) {
            LockFreePCMRingBuffer ring(4096);
            const int64_t top = ((int64_t)1 << (8 * inBytes - 1)) - 1;
            std::vector<int32_t> words(kFrames * 2);
            for (int i = 0; i < kFrames * 2; ++i) {
                const int64_t v = (top * (int64_t)(i - kFrames)) / kFrames + (i % 3) - 1;
                words[(size_t)i] = (int32_t)std::max(-top - 1, std::min(top, v));
            }
            words[0] = (int32_t)(top / 2);
            std::vector<uint8_t> in(words.size() * (size_t)inBytes);
            for (size_t i = 0; i < words.size(); ++i) pcm::storeBytes(in.data() + i * (size_t)inBytes, words[i], inBytes);
            QUANTAP_NATIVE_EXPECT_EQ((int)ring.write(in.data(), in.size()), (int)in.size());
            std::vector<uint8_t> out(words.size() * (size_t)outBytes);
            float pl = 0;
            float pr = 0;
            const int got = quantap_pcm_ring_read_sink(
                &ring, out.data(), (int)out.size(), 2 * inBytes, 2 * outBytes, 2, 8 * outBytes, 0, &pl, &pr);
            QUANTAP_NATIVE_EXPECT_EQ(got, (int)out.size());
            int mismatches = 0;
            for (size_t i = 0; i < words.size(); ++i) {
                const int64_t back = pcm::loadNative(out.data() + i * (size_t)outBytes, outBytes);
                if (back != expectedOnGrid(words[i], inBytes, 8 * outBytes)) mismatches++;
            }
            QUANTAP_NATIVE_EXPECT_EQ(mismatches, 0);
            QUANTAP_NATIVE_EXPECT(pl > 0.9f);
            QUANTAP_NATIVE_EXPECT(pr > 0.9f);
        }
    }
}

void testSink24InFourBytesIsHighAligned() {
    LockFreePCMRingBuffer ring(256);
    uint8_t in[6] = {};
    pcm::storeBytes(in, 0x123456, 3);
    pcm::storeBytes(in + 3, -0x123456, 3);
    (void)ring.write(in, sizeof(in));
    uint8_t out[8] = {};
    const int got = quantap_pcm_ring_read_sink(&ring, out, 8, 6, 8, 2, 24, 0, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(got, 8);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::loadNative(out, 4), 0x12345600);
    QUANTAP_NATIVE_EXPECT_EQ(pcm::loadNative(out + 4, 4), -0x12345600);
}

std::vector<uint8_t> constantFrames(int frames, int16_t v) {
    std::vector<uint8_t> b((size_t)frames * 4);
    for (int i = 0; i < frames * 2; ++i) pcm::storeBytes(b.data() + (size_t)i * 2, v, 2);
    return b;
}

void testOverflowSpliceIsSmoothAndOneShot() {
    LockFreePCMRingBuffer ring(64 * 4);
    const std::vector<uint8_t> up = constantFrames(32, 16000);
    bool dropped = true;
    (void)ring.writeDropOldest(up.data(), up.size(), 4, 0, &dropped);
    QUANTAP_NATIVE_EXPECT(!dropped);
    std::vector<uint8_t> got(64 * 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_read(&ring, got.data(), 32 * 4, 4, 2, 16, 0, nullptr, nullptr), 32 * 4);
    QUANTAP_NATIVE_EXPECT(std::memcmp(got.data(), up.data(), up.size()) == 0);
    const std::vector<uint8_t> down = constantFrames(100, -16000);
    (void)ring.writeDropOldest(down.data(), down.size(), 4, 0, &dropped);
    QUANTAP_NATIVE_EXPECT(dropped);
    QUANTAP_NATIVE_EXPECT_EQ((int)(ring.availableBytes() % 4), 0);
    const int n = quantap_pcm_ring_read(&ring, got.data(), (int)got.size(), 4, 2, 16, 0, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(n, 64 * 4);
    int prev = 16000;
    int worst = 0;
    for (int f = 0; f < n / 4; ++f) {
        const int v = pcm::loadNative(got.data() + (size_t)f * 4, 2);
        worst = std::max(worst, std::abs(v - prev));
        prev = v;
    }
    QUANTAP_NATIVE_EXPECT(worst < 1000);
    QUANTAP_NATIVE_EXPECT(prev < -15000);
    QUANTAP_NATIVE_EXPECT(!ring.takeDiscontinuity());
    const std::vector<uint8_t> more = constantFrames(8, 1234);
    (void)ring.writeDropOldest(more.data(), more.size(), 4, 0, &dropped);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_read(&ring, got.data(), 8 * 4, 4, 2, 16, 0, nullptr, nullptr), 8 * 4);
    QUANTAP_NATIVE_EXPECT(std::memcmp(got.data(), more.data(), more.size()) == 0);
}

void testSpliceDecayTrajectory() {
    const pcm::SpliceFormat f{2, 4, 0};
    const int ramp = pcm::spliceRampFrames(kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(ramp, 72);
    std::vector<uint8_t> buf((size_t)(2 * ramp) * 8);
    const double from[2] = {0.5, -0.5};
    pcm::spliceDecay(buf.data(), 2 * ramp, f, from, ramp);
    double prev = 0.5;
    double worst = 0;
    for (int i = 0; i < 2 * ramp; ++i) {
        const double v = pcm::spliceUnit(buf.data(), f, i, 0);
        worst = std::max(worst, std::fabs(v - prev));
        prev = v;
    }
    QUANTAP_NATIVE_EXPECT(worst <= 0.5 / ramp + 1e-9);
    QUANTAP_NATIVE_EXPECT(prev == 0.0);
    QUANTAP_NATIVE_EXPECT(pcm::spliceUnit(buf.data(), f, ramp - 1, 1) == 0.0);
}

void testGainSnapMicroRamp() {
    DACGainState s;
    s.preRollMet = 1;
    s.outputGain = 1.f;
    s.postGainLocked(kGainSnap, 0.25f, 0);
    s.applyGainCommands(true);
    QUANTAP_NATIVE_EXPECT_EQ(s.fadeFramesTotal, kSnapRampFrames);
    s.applyFadeSlice(kSnapRampFrames / 2);
    QUANTAP_NATIVE_EXPECT_FLOAT6(s.outputGain, 0.625f);
    s.applyFadeSlice(kSnapRampFrames / 2);
    QUANTAP_NATIVE_EXPECT(s.outputGain == 0.25f);
    s.postGainLocked(kGainSnap, 0.5f, 0);
    s.applyGainCommands(false);
    QUANTAP_NATIVE_EXPECT(s.outputGain == 0.5f);
    DACGainState quiet;
    quiet.preRollMet = 1;
    quiet.postGainLocked(kGainSnap, 0.75f, 0);
    quiet.applyGainCommands(true);
    QUANTAP_NATIVE_EXPECT(quiet.outputGain == 0.75f);
}

void testGainRingCoalesces() {
    DACGainState s;
    for (int i = 1; i <= 20; ++i) s.postGainLocked(kGainSnap, (float)i / 20.f, 0);
    QUANTAP_NATIVE_EXPECT(s.overflowMode);
    s.applyGainCommands(false);
    QUANTAP_NATIVE_EXPECT(s.outputGain == 1.f);
    s.postGainLocked(kGainFade, 0.f, 100);
    QUANTAP_NATIVE_EXPECT(!s.overflowMode);
    s.applyGainCommands(false);
    QUANTAP_NATIVE_EXPECT_EQ(s.fadeFramesTotal, 100);
    // R1-HAL-4: beginGateFadeIn returns false during gapFading.
    DACGainState up;
    up.gapFading = 1;
    QUANTAP_NATIVE_EXPECT(!up.beginGateFadeIn(128));
}

void testWakeDeadlineAndRingSignal() {
    QuantapWake w;
    QUANTAP_NATIVE_EXPECT(w.open());
    const uint64_t t0 = quantap_wake_now_ns();
    QUANTAP_NATIVE_EXPECT(!w.waitFor(20000000LL));
    const uint64_t dt = quantap_wake_now_ns() - t0;
    QUANTAP_NATIVE_EXPECT(dt >= 15000000ULL);
    QUANTAP_NATIVE_EXPECT(dt < 2000000000ULL);
    LockFreePCMRingBuffer ring(256);
    ring.setConsumerWake(&w);
    const std::vector<uint8_t> b = constantFrames(4, 1);
    (void)ring.writeDropOldest(b.data(), b.size(), 4, 0, nullptr);
    QUANTAP_NATIVE_EXPECT(w.waitFor(1000000000LL));
    ring.setConsumerWake(nullptr);
    (void)ring.writeDropOldest(b.data(), b.size(), 4, 0, nullptr);
    QUANTAP_NATIVE_EXPECT(!w.waitFor(0));
    w.close();
}

void testRingSetCapacityConcurrentWithReadWrite() {
    LockFreePCMRingBuffer ring(4096);
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        uint8_t chunk[64]{};
        std::memset(chunk, 0x5A, sizeof(chunk));
        for (int i = 0; i < 1200 && !stop.load(std::memory_order_relaxed); ++i) {
            (void)ring.write(chunk, sizeof(chunk));
        }
    });
    std::thread reader([&] {
        LockFreePCMRingBuffer::ReadSpans spans{};
        for (int i = 0; i < 1200 && !stop.load(std::memory_order_relaxed); ++i) {
            const size_t got = ring.claimRead(64, spans);
            if (got > 0) ring.finishRead(spans);
        }
    });
    std::thread resizer([&] {
        for (int i = 0; i < 200; ++i) {
            (void)ring.setCapacity((i & 1) == 0 ? 2048 : 4096);
        }
        stop.store(true, std::memory_order_relaxed);
    });
    resizer.join();
    writer.join();
    reader.join();
    QUANTAP_NATIVE_EXPECT(ring.capacity() > 0);
    ring.wipe();
    const std::vector<uint8_t> b = constantFrames(4, 123);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(b.data(), b.size()), b.size());
    std::vector<uint8_t> out(b.size(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.read(out.data(), out.size()), out.size());
    QUANTAP_NATIVE_EXPECT(std::memcmp(b.data(), out.data(), b.size()) == 0);
}

} // namespace

void testRemoveFadeLeavesSpliceUnchanged() {
    quantap_pcm_splice_fade_remove_set(0);
    auto run = [](int remove, std::vector<uint8_t>& got) {
        quantap_pcm_splice_fade_remove_set(remove);
        LockFreePCMRingBuffer ring(256 * 4);
        LockFreePCMRingBuffer::Format fmt;
        fmt.sampleRate = 44100;
        fmt.bitDepth = 16;
        fmt.channels = 2;
        fmt.mIsFloat = 0;
        ring.setFormat(fmt);
        const std::vector<uint8_t> audio = constantFrames(80, 16000);
        bool dropped = false;
        (void)ring.writeDropOldest(audio.data(), audio.size(), 4, 0, &dropped);
        ring.markDiscontinuity();
        got.assign(audio.size(), 0);
        const int n = quantap_pcm_ring_read(&ring, got.data(), (int)audio.size(), 4, 2, 16, 0, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(n, (int)audio.size());
    };
    std::vector<uint8_t> faded;
    std::vector<uint8_t> plain;
    run(0, faded);
    run(1, plain);
    const std::vector<uint8_t> audio = constantFrames(80, 16000);
    QUANTAP_NATIVE_EXPECT(std::memcmp(plain.data(), audio.data(), audio.size()) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(faded.data(), audio.data(), audio.size()) != 0);
    const int first = pcm::loadNative(faded.data(), 2);
    QUANTAP_NATIVE_EXPECT(first > 0 && first < 16000);
    quantap_pcm_splice_fade_remove_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_splice_fade_remove_get(), 0);
}

QUANTAP_NATIVE_TEST_VOID(RingSpliceGainPolicyTests) {
    testSinkRepackAllDepths();
    testSink24InFourBytesIsHighAligned();
    testOverflowSpliceIsSmoothAndOneShot();
    testRemoveFadeLeavesSpliceUnchanged();
    testSpliceDecayTrajectory();
    testGainSnapMicroRamp();
    testGainRingCoalesces();
    testWakeDeadlineAndRingSignal();
    testRingSetCapacityConcurrentWithReadWrite();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testDSPPaintsLiveOnlyOnceDACAccepts() {
    struct Row {
        int dspOn, hunting, dacAccepting, live;
    };
    const Row rows[] = {
        {1, 0, 0, 1},
        {1, 0, 1, 1},
        {1, 1, 0, 0},
        {1, 1, 1, 1},
        {0, 0, 1, 0},
        {0, 1, 0, 0},
    };
    for (const Row& r : rows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_dsp_presents_live(r.dspOn, r.hunting, r.dacAccepting), r.live);
    }
}

const QuantapSignalPathHopPresentation* hop(const QuantapSignalPathPresentation& p, int32_t id) {
    for (int32_t i = 0; i < p.hopCount; ++i) {
        if (p.hops[i].id == id) return &p.hops[i];
    }
    return nullptr;
}

void testHuntingPaintsNoDSPAndNoEgressRate() {
    QuantapSignalPathFacts f{};
    f.hunting = 1;
    f.dspOn = quantap_signal_path_dsp_presents_live(1, 1, 0);
    f.dspMultiplier = 4;
    std::strcpy(f.egressDetail, "192 kHz");
    QuantapSignalPathPresentation p{};
    quantap_signal_path_presentation(&f, &p);
    QUANTAP_NATIVE_EXPECT(hop(p, quantapSignalPathHopDSP) == nullptr);
    const QuantapSignalPathHopPresentation* egress = hop(p, quantapSignalPathHopEgress);
    QUANTAP_NATIVE_EXPECT(egress != nullptr);
    if (egress != nullptr) {
        QUANTAP_NATIVE_EXPECT(std::strcmp(egress->detail, "192 kHz") == 0);
        QUANTAP_NATIVE_EXPECT_EQ(egress->tone, int32_t(quantapSignalPathToneNeutral));
    }
    f.egressDetail[0] = '\0';
    quantap_signal_path_presentation(&f, &p);
    egress = hop(p, quantapSignalPathHopEgress);
    QUANTAP_NATIVE_EXPECT(egress != nullptr);
    if (egress != nullptr) {
        QUANTAP_NATIVE_EXPECT(std::strcmp(egress->detail, "—") == 0);
    }
    f.hunting = 0;
    f.dspOn = quantap_signal_path_dsp_presents_live(1, 0, 1);
    std::strcpy(f.egressDetail, "192 kHz");
    quantap_signal_path_presentation(&f, &p);
    const QuantapSignalPathHopPresentation* dsp = hop(p, quantapSignalPathHopDSP);
    QUANTAP_NATIVE_EXPECT(dsp != nullptr);
    if (dsp != nullptr) {
        QUANTAP_NATIVE_EXPECT(std::strncmp(dsp->detail, "×4", std::strlen("×4")) == 0);
    }
    egress = hop(p, quantapSignalPathHopEgress);
    QUANTAP_NATIVE_EXPECT(egress != nullptr);
    if (egress != nullptr) {
        QUANTAP_NATIVE_EXPECT(std::strcmp(egress->detail, "192 kHz") == 0);
    }
}

void testParkKnownNeedsASessionLock() {
    const double hz = kPCMRate44100;
    const double minRate = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_park_known(1, hz, 0.0, minRate, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_park_known(1, 0.0, hz, minRate, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_park_known(1, hz, 0.0, minRate, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_park_known(1, 0.0, hz, minRate, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_signal_path_park_known(0, hz, hz, minRate, 1), 0);
}

void testMusicStaysGreenWhileHunting() {
    QuantapSignalPathFacts f{};
    f.hunting = 1;
    f.hasMusicSnapshot = 1;
    f.looksConfirmedLossless = 1;
    f.losslessEnabled = 1;
    f.soundVolume = 100;
    QuantapSignalPathPresentation p{};
    quantap_signal_path_presentation(&f, &p);
    const QuantapSignalPathHopPresentation* music = hop(p, quantapSignalPathHopMusic);
    QUANTAP_NATIVE_EXPECT(music != nullptr);
    if (music != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(music->tone, int32_t(quantapSignalPathToneGreen));
    }
    const QuantapSignalPathHopPresentation* mix = hop(p, quantapSignalPathHopMix);
    QUANTAP_NATIVE_EXPECT(mix != nullptr);
    if (mix != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(mix->tone, int32_t(quantapSignalPathToneNeutral));
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SignalPathPresentationBridgePolicyTests) {
    testDSPPaintsLiveOnlyOnceDACAccepts();
    testHuntingPaintsNoDSPAndNoEgressRate();
    testParkKnownNeedsASessionLock();
    testMusicStaysGreenWhileHunting();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testAutoPicksAtTheStart() {
    int held = quantap_source_depth_held24(0, 1, 0, 24);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(0, 1, held, 24), 24);
    held = quantap_source_depth_held24(1, 1, held, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 1, held, 16), 16);
    held = quantap_source_depth_held24(1, 1, held, 24);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 1, held, 24), 24);
}

void testTwentyFourHoldsWhenLaterSamplesLookLikeSixteen() {
    int held = quantap_source_depth_held24(1, 0, 0, 24);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 24), 24);
    held = quantap_source_depth_held24(1, 0, held, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 24);
    held = quantap_source_depth_held24(1, 0, held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 24);
}

void testQuietIntroThenTwentyFourStays() {
    int held = quantap_source_depth_held24(1, 0, 0, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 16);
    held = quantap_source_depth_held24(1, 0, held, 24);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 24), 24);
    held = quantap_source_depth_held24(1, 0, held, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 24);
}

void testSixteenPlayDoesNotLatch() {
    int held = quantap_source_depth_held24(1, 0, 0, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 16);
    held = quantap_source_depth_held24(1, 0, held, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 0, held, 16), 16);
}

void testPlayEndLetsTheNextStartPick() {
    int held = quantap_source_depth_held24(1, 0, 1, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 1);
    held = quantap_source_depth_held24(0, 0, held, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(0, 0, held, 16), 16);
    held = quantap_source_depth_held24(1, 1, 1, 16);
    QUANTAP_NATIVE_EXPECT_EQ(held, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_depth_for_play(1, 1, held, 16), 16);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceDepthHoldPolicyTests) {
    testAutoPicksAtTheStart();
    testTwentyFourHoldsWhenLaterSamplesLookLikeSixteen();
    testQuietIntroThenTwentyFourStays();
    testSixteenPlayDoesNotLatch();
    testPlayEndLetsTheNextStartPick();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using quantap::sourcesink::kSourceVUEmptyHoldTicks;
using quantap::sourcesink::sourceVUHeldPeak;

void testEmptyTicksKeepTheLastPeak() {
    float peak = 0.f;
    int empty = 0;
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.8f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.8f);
    for (int i = 0; i < kSourceVUEmptyHoldTicks; ++i) {
        QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.8f);
    }
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.f);
}

void testFallingSampleHoldsOneTick() {
    float peak = 0.f;
    int empty = 0;
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.9f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.2f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.9f);
}

void testLiveSampleAfterAGapReplacesTheHold() {
    float peak = 0.f;
    int empty = 0;
    sourceVUHeldPeak(0.9f, &peak, &empty, kSourceVUEmptyHoldTicks);
    sourceVUHeldPeak(0.f, &peak, &empty, kSourceVUEmptyHoldTicks);
    QUANTAP_NATIVE_EXPECT_FLOAT6(sourceVUHeldPeak(0.3f, &peak, &empty, kSourceVUEmptyHoldTicks), 0.3f);
    QUANTAP_NATIVE_EXPECT_EQ(empty, 0);
}

void testNonFiniteDoesNotPublish() {
    float peak = 0.f;
    int empty = 0;
    QUANTAP_NATIVE_EXPECT_FLOAT6(
        sourceVUHeldPeak(std::nanf(""), &peak, &empty, kSourceVUEmptyHoldTicks), 0.f);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceVUHoldPolicyTests) {
    testEmptyTicksKeepTheLastPeak();
    testFallingSampleHoldsOneTick();
    testLiveSampleAfterAGapReplacesTheHold();
    testNonFiniteDoesNotPublish();
}

} // namespace sub_3

namespace sub_4 {
namespace {

void testWaitSheetBlocksEmptyPlan() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(
        quantapTapActionWaitSheet, quantapStartParkSkipNone, kPCMRate44100, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.blockedWaitSheet, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 0);
}

void testCreateOrderIncludesListenStart() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(
        quantapTapActionCreate, quantapStartParkSkipNone, kPCMRate48000, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 9);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], kStartIngestOpInstallTap);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[1], kStartIngestOpArmTapIO);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[4], kStartIngestOpParkHunt);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[8], kStartIngestOpListenStart);
}

void testRecoverIOSkipsInstall() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(
        quantapTapActionRecoverIO, quantapStartParkSkipNone, 96000.0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 8);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], kStartIngestOpArmTapIO);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[3], kStartIngestOpParkHunt);
}

void testPreserveLockWritesMixClockNotPark() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(
        quantapTapActionIngestOnly,
        quantapStartParkSkipPreserveLock,
        kPCMRate44100,
        &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 7);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], kStartIngestOpPrepareFormats);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[2], kStartIngestOpWriteMixClock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[3], kStartIngestOpStartRenderer);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[4], kStartIngestOpWaitTapDSP);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[6], kStartIngestOpListenStart);
    QUANTAP_NATIVE_EXPECT_EQ(plan.parkSkip, quantapStartParkSkipPreserveLock);
}

void testIngestOnlyNoTapWire() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(
        quantapTapActionIngestOnly, quantapStartParkSkipNone, kPCMRate44100, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.count, 7);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], kStartIngestOpPrepareFormats);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[2], kStartIngestOpParkHunt);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(StartIngestExecutionBridgePolicyTests) {
    testWaitSheetBlocksEmptyPlan();
    testCreateOrderIncludesListenStart();
    testRecoverIOSkipsInstall();
    testPreserveLockWritesMixClockNotPark();
    testIngestOnlyNoTapWire();
}

} // namespace sub_4
