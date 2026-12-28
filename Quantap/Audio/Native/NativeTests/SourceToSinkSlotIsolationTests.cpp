#include "Control.h"
#include "LoopOwned.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace {

using namespace quantap::sourcesink;

void testLoopOwnedAccessRules() {
    quantap::support::LoopOwned<int32_t> owned(11);
    QUANTAP_NATIVE_EXPECT_EQ(owned.get(nullptr), 11);
    owned.get(nullptr) = 23;
    QUANTAP_NATIVE_EXPECT_EQ(owned.getUnchecked(), 23);

    QuantapControl* manual = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(manual != nullptr);
    Slot* manualSlot = claim(manual);
    QUANTAP_NATIVE_EXPECT(manualSlot != nullptr);
    slotLoopState(manualSlot).parkHz = 96000.0;
    QUANTAP_NATIVE_EXPECT_DBL(slotLoopState(static_cast<const Slot*>(manualSlot)).parkHz, 96000.0);
    unbindSlot(manual);
    quantap_control_destroy(manual);

    QuantapControl* threaded = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(threaded != nullptr);
    Slot* threadedSlot = claim(threaded);
    QUANTAP_NATIVE_EXPECT(threadedSlot != nullptr);
    const bool ran = runOnSlotControlLoop(threadedSlot, [threadedSlot] {
        slotLoopState(threadedSlot).playing = 1;
        slotLoopState(threadedSlot).parkHz = 192000.0;
        QUANTAP_NATIVE_EXPECT_EQ(slotLoopState(static_cast<const Slot*>(threadedSlot)).playing, 1);
    });
    QUANTAP_NATIVE_EXPECT(ran);
    quantap_control_destroy(threaded);
    quantap_source_to_sink_test_clear_slots();
}

void testPublishedSlotStateSeqlockCoherence() {
    Slot slot{};
    std::atomic<bool> stop{false};
    std::atomic<int32_t> tornCount{0};
    constexpr int32_t kIterations = 20000;
    constexpr double kRates[4] = {44100.0, 48000.0, 88200.0, 96000.0};

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_acquire)) {
                const PublishedSlotState snap = copyPublishedState(&slot);
                if (snap.occupied == 0) {
                    continue;
                }
                const int32_t idx = snap.gridPhase;
                if (idx < 0 || idx >= 4) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                const int32_t wantPlaying = (idx & 1);
                const uint32_t wantOutput = static_cast<uint32_t>(100 + idx);
                const int32_t wantSource = (idx % 3);
                if (snap.slotPlaying != wantPlaying ||
                    snap.slotPlaying != wantPlaying ||
                    snap.executionPlaying != wantPlaying ||
                    snap.lockedHz != kRates[idx] ||
                    snap.outputDevice != wantOutput ||
                    snap.upstreamSource != wantSource) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    std::thread writerA([&] {
        for (int32_t i = 0; i < kIterations; ++i) {
            const int32_t idx = i & 3;
            updatePublishedState(&slot, [=](PublishedSlotState& s) {
                s.occupied = 1;
                s.gridPhase = idx;
                s.slotPlaying = idx & 1;
                s.slotPlaying = idx & 1;
                s.executionPlaying = idx & 1;
                s.lockedHz = kRates[idx];
                s.outputDevice = static_cast<uint32_t>(100 + idx);
                s.upstreamSource = idx % 3;
            });
        }
    });

    std::thread writerB([&] {
        for (int32_t i = 0; i < kIterations; ++i) {
            const int32_t idx = (i + 2) & 3;
            updatePublishedState(&slot, [=](PublishedSlotState& s) {
                s.occupied = 1;
                s.gridPhase = idx;
                s.slotPlaying = idx & 1;
                s.slotPlaying = idx & 1;
                s.executionPlaying = idx & 1;
                s.lockedHz = kRates[idx];
                s.outputDevice = static_cast<uint32_t>(100 + idx);
                s.upstreamSource = idx % 3;
            });
        }
    });

    writerA.join();
    writerB.join();
    stop.store(true, std::memory_order_release);
    for (std::thread& t : readers) {
        t.join();
    }

    QUANTAP_NATIVE_EXPECT_EQ(tornCount.load(std::memory_order_acquire), 0);
}

void testSourceVariantResetsMusicTransientState() {
    Slot slot{};
    QUANTAP_NATIVE_EXPECT(musicStateIf(&slot) != nullptr);
    QUANTAP_NATIVE_EXPECT(fileStateIf(&slot) == nullptr);
    QUANTAP_NATIVE_EXPECT(syntheticStateIf(&slot) == nullptr);

    MusicTapSourceState& before = musicState(&slot);
    before.listenEgressPolls = 17;
    before.listenHoldPolls = 9;
    before.listenEgressWaitArmed = 1;
    before.listenHoldFaded = 1;
    before.liveRateHandoff = 1;
    before.playFromZeroCause = 1;
    before.postLockClockArmed = 1;
    before.postLockSeekTries = 4;
    before.postLockSpliceStep = 2;
    before.openingFillArmed = 1;
    before.openingFillHz = 96000.0;
    before.huntSeekLeftoverWipe = 1;
    before.powerHoldPolls = 6;
    before.postLockPreSeekSec = 12.5;
    before.postLockRestartNs = 111u;
    before.postLockSeekNs = 222u;
    before.trackStartNs = 333u;
    before.lastMusicIOProbeNs = 444u;
    before.lastSilentNudgeNs = 555u;
    before.silentNudgeCount = 3;
    before.huntSweeps = 5;

    halSetUpstreamSource(&slot, UpstreamSource::kFile);
    QUANTAP_NATIVE_EXPECT(musicStateIf(&slot) == nullptr);
    QUANTAP_NATIVE_EXPECT(fileStateIf(&slot) != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 0);

    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
    const MusicTapSourceState* after = musicStateIf(&slot);
    QUANTAP_NATIVE_EXPECT(after != nullptr);
    if (after != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(after->listenEgressPolls, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenHoldPolls, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenEgressWaitArmed, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenHoldFaded, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->playFromZeroCause, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockClockArmed, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSeekTries, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSpliceStep, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->openingFillArmed, 0);
        QUANTAP_NATIVE_EXPECT_DBL(after->openingFillHz, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(after->huntSeekLeftoverWipe, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->powerHoldPolls, 0);
        QUANTAP_NATIVE_EXPECT_DBL(after->postLockPreSeekSec, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockRestartNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSeekNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->trackStartNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->lastMusicIOProbeNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->lastSilentNudgeNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->silentNudgeCount, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->huntSweeps, 0);
    }
}

void testStagedDSPIsolationAcrossSlotsAndTeardown() {
    quantap_source_to_sink_test_clear_slots();

    QuantapControl* first = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(first != nullptr);
    Slot* slotA = claim(first);
    QUANTAP_NATIVE_EXPECT(slotA != nullptr);

    QuantapLivePipelineKernelSnap kernelA{};
    kernelA.multiplier = 8;
    kernelA.filterLength = 2048;
    kernelA.blockFrames = 512;
    QuantapSourceToSinkLiveRun liveA = defaultLiveRun();
    liveA.crossfeedCode = 3;
    liveA.limitCeilingDb = -2.5;
    quantap_source_to_sink_stage_dsp_kernel(&kernelA, liveA);
    applyStagedDSPSettings(slotA);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspKernelStaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspKernel.multiplier, 8);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspLive.crossfeedCode, 3);
    QUANTAP_NATIVE_EXPECT_DBL(slotA->dspLive.limitCeilingDb, -2.5);

    unbindSlot(first);
    quantap_control_destroy(first);

    QuantapControl* second = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(second != nullptr);
    Slot* slotB = claim(second);
    QUANTAP_NATIVE_EXPECT(slotB != nullptr);
    applyStagedDSPSettings(slotB);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspKernelStaged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspKernel.multiplier, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspLive.crossfeedCode, 0);
    QUANTAP_NATIVE_EXPECT_DBL(slotB->dspLive.limitCeilingDb, -1.0);

    // Pre-claim staging moves into the next claimed slot once and clears on teardown.
    unbindSlot(second);
    quantap_control_destroy(second);
    QuantapLivePipelineKernelSnap preKernel{};
    preKernel.multiplier = 4;
    QuantapSourceToSinkLiveRun preLive = defaultLiveRun();
    preLive.crossfeedCode = 2;
    quantap_source_to_sink_stage_dsp_kernel(&preKernel, preLive);

    QuantapControl* third = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(third != nullptr);
    Slot* slotC = claim(third);
    QUANTAP_NATIVE_EXPECT(slotC != nullptr);
    applyStagedDSPSettings(slotC);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspKernelStaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspKernel.multiplier, 4);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspLive.crossfeedCode, 2);

    unbindSlot(third);
    quantap_control_destroy(third);
    quantap_source_to_sink_test_clear_slots();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkSlotIsolationTests) {
    testLoopOwnedAccessRules();
    testPublishedSlotStateSeqlockCoherence();
    testSourceVariantResetsMusicTransientState();
    testStagedDSPIsolationAcrossSlotsAndTeardown();
}
