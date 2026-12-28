#include "NativeTestAssert.hpp"

#include "SilenceKindBridgeTestSupport.hpp"

#include "DACDeadline.h"
#include "MusicPostLockBridge.h"
#include "SourceToSinkChrome.hpp"
#include "SourceToSinkInternal.hpp"
#include "SessionOrchestrationState.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

#include <functional>

namespace {

using namespace quantap::silence_bridge_test;

void testSteadyIsNone() {
    Bridge d;
    expectKind(d.run(5000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
}

void testNotPlayingResets() {
    Bridge d;
    d.f.musicRunningOutput = 0;
    expectKind(d.run(1000 * kMs), quantapSilenceKindPaused, quantapSilenceCardSource);
    d.f.playing = 0;
    expectKind(d.after(kTick), quantapSilenceKindNone, quantapSilenceCardNone);
    QUANTAP_NATIVE_EXPECT_EQ(d.s.seeded, 0);
    QUANTAP_NATIVE_EXPECT_EQ(d.s.kind, 0);
    d.f.playing = 1;
    expectKind(d.after(kTick), quantapSilenceKindNone, quantapSilenceCardNone);
    QUANTAP_NATIVE_EXPECT_EQ(d.s.seeded, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.s.lastTransitionNs, d.now);
}

void testNullInputs() {
    QuantapSilenceFacts f = steady();
    QuantapSilenceBridgeState s{};
    expectKind(quantap_silence_decide(&f, nullptr, kT0), quantapSilenceKindNone, quantapSilenceCardNone);
    (void)quantap_silence_decide(&f, &s, kT0);
    QUANTAP_NATIVE_EXPECT_EQ(s.seeded, 1);
    expectKind(quantap_silence_decide(nullptr, &s, kT0 + kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    QUANTAP_NATIVE_EXPECT_EQ(s.seeded, 0);
}

void testMuted() {
    {
        Bridge d;
        d.f.gain = 0.f;
        d.f.fadeTo = 0.f;
        expectKind(d.after(kTick), quantapSilenceKindMuted, quantapSilenceCardDAC);
    }
    {
        Bridge d;
        d.f.gain = 0.f;
        d.f.fadeTo = 1.f;
        expectKind(d.run(1000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
    {
        Bridge d;
        d.f.gain = 0.f;
        d.f.fadeTo = 0.f;
        d.f.volumeGain = 0.f;
        expectKind(d.run(1000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
    {
        Bridge d;
        d.f.gain = 0.f;
        d.f.fadeTo = 0.f;
        d.f.dacReason = quantapDACStatusShort;
        QUANTAP_NATIVE_EXPECT(d.run(1000 * kMs).kind != quantapSilenceKindMuted);
    }
    {
        Bridge d;
        d.f.gain = 0.f;
        d.f.fadeTo = 0.f;
        d.f.egressAccepting = 0;
        QUANTAP_NATIVE_EXPECT(d.run(1000 * kMs).kind != quantapSilenceKindMuted);
    }
}

void testPaused() {
    Bridge d;
    d.f.musicRunningOutput = 0;
    d.tapFlows = false;
    expectKind(d.run(5000 * kMs), quantapSilenceKindPaused, quantapSilenceCardSource);
}

void testSwitchingTriggers() {
    const std::function<void(QuantapSilenceFacts&)> held[] = {
        [](QuantapSilenceFacts& f) { f.liveRateHandoff = 1; },
        [](QuantapSilenceFacts& f) { f.holdCause = quantapMusicPostLockHoldMixHuntWait; },
        [](QuantapSilenceFacts& f) { f.holdCause = quantapMusicPostLockHoldStartHog; },
        [](QuantapSilenceFacts& f) { f.holdCause = quantapMusicPostLockHoldKeepProve; },
        [](QuantapSilenceFacts& f) { f.gridPhase = quantapTrackRatePhaseHunting; },
        [](QuantapSilenceFacts& f) { f.gridPhase = quantapTrackRatePhaseHandingOff; },
    };
    for (const auto& set : held) {
        Bridge d;
        set(d.f);
        d.f.egressAccepting = d.f.liveRateHandoff != 0 ? 1 : 0;
        expectKind(d.run(10'000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    }
    // Stale hold/hunt after egress reopens must not stay on switching.
    for (std::size_t i = 1; i < sizeof(held) / sizeof(held[0]); ++i) {
        Bridge d;
        d.f.egressAccepting = 0;
        held[i](d.f);
        expectKind(d.run(1000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        d.f.egressAccepting = 1;
        expectKind(d.run(3000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
    {
        Bridge d;
        d.f.holdCause = quantapMusicPostLockHoldWaitExpired;
        expectKind(d.run(1000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
    const std::function<void(QuantapSilenceFacts&)> settling[] = {
        [](QuantapSilenceFacts& f) { f.dacReason = quantapDACStatusPreroll; },
        [](QuantapSilenceFacts& f) { f.dacReason = quantapDACStatusHuntGated; },
        [](QuantapSilenceFacts& f) { f.dacReason = quantapDACStatusEgressClosed; },
        [](QuantapSilenceFacts& f) { f.egressAccepting = 0; },
        [](QuantapSilenceFacts& f) { f.haveDAC = 0; },
    };
    const std::function<void(QuantapSilenceFacts&)> transitions[] = {
        [](QuantapSilenceFacts& f) { f.parkHz = 88200.0; },
        [](QuantapSilenceFacts& f) { f.egressHz = 768000.0; },
        [](QuantapSilenceFacts& f) { f.dspOn = 1; },
        [](QuantapSilenceFacts& f) { f.holdCause = quantapMusicPostLockHoldWaitExpired; },
    };
    for (const auto& set : settling) {
        for (const auto& change : transitions) {
            Bridge d;
            d.run(3000 * kMs);
            change(d.f);
            set(d.f);
            expectKind(d.run(1000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        }
        Bridge d;
        d.run(3000 * kMs);
        set(d.f);
        QUANTAP_NATIVE_EXPECT(d.run(1000 * kMs).kind != quantapSilenceKindSwitching);
    }
    {
        Bridge d;
        d.run(3000 * kMs);
        d.f.parkHz = 88200.0;
        d.f.egressAccepting = 0;
        expectKind(d.run(1000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        expectKind(
            d.run(quantap_silence_settle_cap_ns() + 1000 * kMs),
            quantapSilenceKindLost,
            quantapSilenceCardDAC,
            quantapSilenceSubDAC);
    }
}

void testNoInput() {
    Bridge d;
    d.tapFlows = false;
    expectKind(d.run(1500 * kMs), quantapSilenceKindNoInput, quantapSilenceCardSource);
    Bridge unarmed;
    unarmed.f.ioArmed = 0;
    unarmed.tapFlows = false;
    expectKind(unarmed.run(3000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
}

void testLostSourceEverySkip() {
    for (int32_t skip = quantapTapWriteSkipIngestOff; skip <= quantapTapWriteSkipStaleGen; ++skip) {
        Bridge d;
        d.f.writeSkip = skip;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardSource, quantapSilenceSubSource, skip);
    }
    for (bool packs : {true, false}) {
        Bridge d;
        d.tapFlows = packs;
        QuantapSilenceVerdict v{};
        for (int i = 0; i < 150; ++i) {
            d.f.tapDrops += 1;
            v = d.after(kTick);
        }
        expectKind(v, quantapSilenceKindLost, quantapSilenceCardSource, quantapSilenceSubSource, 0);
    }
}

void testLostDSP() {
    {
        Bridge d;
        d.useDSP();
        d.dspFlows = false;
        d.f.ingressBytes = 0;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardDSP, quantapSilenceSubDSPNoInput);
    }
    {
        Bridge d;
        d.useDSP();
        d.dspFlows = false;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardDSP, quantapSilenceSubDSPIdle);
    }
    {
        Bridge d;
        d.useDSP();
        d.dspFlows = false;
        QuantapSilenceVerdict v{};
        for (int i = 0; i < 150; ++i) {
            d.f.dspTapFrames += 512;
            v = d.after(kTick);
        }
        expectKind(v, quantapSilenceKindLost, quantapSilenceCardDSP, quantapSilenceSubDSPIdle);
    }
    {
        Bridge d;
        d.f.processHop = 2;
        d.f.ingressBytes = 4096;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardDSP, quantapSilenceSubDSPIdle);
    }
    {
        Bridge d;
        d.useDSP();
        expectKind(d.run(3000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
}

void testLostDAC() {
    for (bool dsp : {false, true}) {
        Bridge d;
        if (dsp) d.useDSP();
        d.run(2000 * kMs);
        d.f.dacReason = quantapDACStatusPreroll;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
    }
    {
        Bridge d;
        d.f.dacReason = quantapDACStatusShort;
        d.f.underrunStreak = 8;
        expectKind(d.run(1500 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
    }
    for (int streak : {0, 1, 2, 3, 7}) {
        Bridge d;
        d.f.dacReason = quantapDACStatusShort;
        d.f.underrunStreak = streak;
        expectKind(d.run(3000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    }
}

void testUnderrunStreakCounts() {
    for (int streak = -2; streak < 8; ++streak) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_underrun_streak_counts(streak), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_underrun_streak_counts(8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_underrun_streak_counts(64), 1);
}

void testZeros() {
    const auto need = static_cast<uint32_t>(quantap_silence_zero_seconds() * kHz);
    Bridge d;
    d.f.zeroRunFrames = need - 1;
    expectKind(d.run(5000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
    d.f.zeroRunFrames = need;
    expectKind(d.after(kTick), quantapSilenceKindZeros, quantapSilenceCardSource);
    d.f.zeroRunFrames = 0;
    expectKind(d.after(kTick), quantapSilenceKindNone, quantapSilenceCardNone);
    Bridge held;
    held.f.zeroRunFrames = need;
    held.f.writeSkip = quantapTapWriteSkipHold;
    expectKind(held.run(5000 * kMs), quantapSilenceKindZeros, quantapSilenceCardSource);
    Bridge paused;
    paused.f.zeroRunFrames = need;
    paused.f.musicRunningOutput = 0;
    expectKind(paused.run(1000 * kMs), quantapSilenceKindPaused, quantapSilenceCardSource);
    Bridge noRate;
    noRate.f.zeroRunFrames = UINT32_MAX;
    noRate.f.tapHz = 0;
    expectKind(noRate.run(1000 * kMs), quantapSilenceKindNone, quantapSilenceCardNone);
}

void testGatherNullObjects() {
    using quantap::sourcesink::fillSilence;
    using quantap::sourcesink::Slot;
    const int32_t hold = quantap_session_orch_hold_cause();
    quantap_session_orch_set_hold_cause(0);
    expectKind(fillSilence(nullptr, kT0), quantapSilenceKindNone, quantapSilenceCardNone);
    Slot idle{};
    expectKind(fillSilence(&idle, kT0), quantapSilenceKindNone, quantapSilenceCardNone);
    Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.facts.musicRunningOutput = 1;
    expectKind(fillSilence(&slot, kT0), quantapSilenceKindNone, quantapSilenceCardNone);
    QuantapSilenceVerdict v{};
    for (uint64_t t = kT0 + 100 * kMs; t <= kT0 + 1000 * kMs; t += 100 * kMs) v = fillSilence(&slot, t);
    expectKind(v, quantapSilenceKindSwitching, quantapSilenceCardDAC);
    for (uint64_t t = kT0 + 1100 * kMs; t <= kT0 + 6000 * kMs; t += 100 * kMs) v = fillSilence(&slot, t);
    expectKind(v, quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
    slot.hal.ioArmed = 1;
    for (uint64_t t = kT0 + 6100 * kMs; t <= kT0 + 8000 * kMs; t += 100 * kMs) v = fillSilence(&slot, t);
    expectKind(v, quantapSilenceKindNoInput, quantapSilenceCardSource);
    quantap_session_orch_set_hold_cause(hold);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SilenceKindBridgePolicyTests) {
    testSteadyIsNone();
    testNotPlayingResets();
    testNullInputs();
    testMuted();
    testPaused();
    testSwitchingTriggers();
    testNoInput();
    testLostSourceEverySkip();
    testLostDSP();
    testLostDAC();
    testUnderrunStreakCounts();
    testZeros();
    testGatherNullObjects();
}
