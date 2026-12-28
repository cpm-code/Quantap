#include "NativeTestAssert.hpp"

#include "SilenceKindBridgeTestSupport.hpp"

#include "MusicPostLockBridge.h"
#include "TrackRateNotify.h"

#include <cstring>
#include <functional>

namespace {

using namespace quantap::silence_bridge_test;

struct Edge {
    const char* name;
    int32_t kind;
    std::function<void(Bridge&)> enter;
    std::function<void(Bridge&)> leave;
};

void testDebounceEdges() {
    const Edge edges[] = {
        {"muted", quantapSilenceKindMuted, [](Bridge& d) { d.f.gain = d.f.fadeTo = 0.f; },
         [](Bridge& d) { d.f.gain = d.f.fadeTo = 1.f; }},
        {"paused", quantapSilenceKindPaused, [](Bridge& d) { d.f.musicRunningOutput = 0; },
         [](Bridge& d) { d.f.musicRunningOutput = 1; }},
        {"switching", quantapSilenceKindSwitching,
         [](Bridge& d) {
             d.f.holdCause = quantapMusicPostLockHoldStartHog;
             d.f.egressAccepting = 0;
         },
         [](Bridge& d) {
             d.f.holdCause = 0;
             d.f.egressAccepting = 1;
         }},
        {"no input", quantapSilenceKindNoInput, [](Bridge& d) { d.tapFlows = false; },
         [](Bridge& d) { d.tapFlows = true; }},
        {"lost", quantapSilenceKindLost, [](Bridge& d) { d.f.writeSkip = quantapTapWriteSkipPackFail; },
         [](Bridge& d) { d.f.writeSkip = 0; }},
    };
    for (const Edge& e : edges) {
        Bridge d;
        d.run(3000 * kMs);
        e.enter(d);
        const uint64_t t1 = d.now + kTick;
        const QuantapSilenceVerdict first = d.at(t1);
        const uint64_t enter = quantap_silence_enter_ns(e.kind);
        if (enter == 0) {
            QUANTAP_NATIVE_EXPECT_EQ(first.kind, e.kind);
        } else {
            QUANTAP_NATIVE_EXPECT_EQ(first.kind, quantapSilenceKindNone);
            QUANTAP_NATIVE_EXPECT_EQ(d.at(t1 + enter - 1).kind, quantapSilenceKindNone);
            QUANTAP_NATIVE_EXPECT_EQ(d.at(t1 + enter).kind, e.kind);
        }
        d.run(500 * kMs);
        e.leave(d);
        const uint64_t t2 = d.now + kTick;
        const QuantapSilenceVerdict out = d.at(t2);
        const uint64_t exit = quantap_silence_exit_ns(e.kind);
        if (exit == 0) {
            QUANTAP_NATIVE_EXPECT_EQ(out.kind, quantapSilenceKindNone);
        } else {
            if (out.kind != e.kind) std::fprintf(stderr, "debounce %s exited early\n", e.name);
            QUANTAP_NATIVE_EXPECT_EQ(out.kind, e.kind);
            QUANTAP_NATIVE_EXPECT_EQ(d.at(t2 + exit - 1).kind, e.kind);
            QUANTAP_NATIVE_EXPECT_EQ(d.at(t2 + exit).kind, quantapSilenceKindNone);
        }
    }
    Bridge d;
    d.run(3000 * kMs);
    d.tapFlows = false;
    d.run(900 * kMs);
    d.tapFlows = true;
    d.after(kTick);
    d.tapFlows = false;
    QUANTAP_NATIVE_EXPECT_EQ(d.run(900 * kMs).kind, quantapSilenceKindNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_enter_ns(quantapSilenceKindSwitching), 250 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_enter_ns(quantapSilenceKindNoInput), 1000 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_enter_ns(quantapSilenceKindLost), 1000 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_exit_ns(quantapSilenceKindZeros), 0ULL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_enter_ns(-1), 0ULL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_exit_ns(99), 0ULL);
}

int32_t referenceFirstMatch(uint32_t b) {
    const bool playing = (b & 1) != 0, muted = (b & 2) != 0, paused = (b & 4) != 0, switching = (b & 8) != 0,
               noInput = (b & 16) != 0, lost = (b & 32) != 0, zeros = (b & 64) != 0;
    const struct {
        bool hit;
        int32_t kind;
    } rows[] = {
        {!playing, 0},
        {muted && !switching, 1},
        {paused, 2},
        {switching, 3},
        {noInput, 4},
        {lost, 5},
        {zeros, 6},
    };
    for (const auto& r : rows) {
        if (r.hit) return r.kind;
    }
    return 0;
}

void testPriorityExhaustive() {
    for (uint32_t bits = 0; bits < 128; ++bits) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_first_match(bits), referenceFirstMatch(bits));
    }
    Bridge pausedHold;
    pausedHold.f.musicRunningOutput = 0;
    pausedHold.f.holdCause = quantapMusicPostLockHoldMixHuntWait;
    expectKind(pausedHold.run(1000 * kMs), quantapSilenceKindPaused, quantapSilenceCardSource);
    Bridge fadeSwitch;
    fadeSwitch.f.gain = fadeSwitch.f.fadeTo = 0.f;
    fadeSwitch.f.liveRateHandoff = 1;
    expectKind(fadeSwitch.run(1000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    Bridge stallSwitch;
    stallSwitch.tapFlows = false;
    stallSwitch.f.liveRateHandoff = 1;
    expectKind(stallSwitch.run(3000 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
}

void testHuntGatedPastSettleCapShowsStarved() {
    Bridge d;
    d.run(3000 * kMs);
    d.f.parkHz = 88200.0;
    d.f.dacReason = quantapDACStatusHuntGated;
    const uint64_t t = d.now + kTick;
    expectKind(d.at(t), quantapSilenceKindNone, quantapSilenceCardNone);
    expectKind(d.at(t + 1900 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    const uint64_t cap = quantap_silence_settle_cap_ns();
    expectKind(d.at(t + cap), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    expectKind(d.at(t + cap + 1000 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
}

void testDACNotReadyPastSettleCapShowsStarved() {
    const int32_t reasons[] = {
        quantapDACStatusNotLive, quantapDACStatusNoRing, quantapDACStatusOversize};
    for (int32_t reason : reasons) {
        Bridge d;
        d.run(3000 * kMs);
        d.f.parkHz = 88200.0;
        d.f.dacReason = reason;
        const uint64_t t = d.now + kTick;
        expectKind(d.at(t), quantapSilenceKindNone, quantapSilenceCardNone);
        expectKind(d.at(t + 1900 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        const uint64_t cap = quantap_silence_settle_cap_ns();
        expectKind(d.at(t + cap), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        expectKind(d.at(t + cap + 1000 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
    }
}

void testEgressClosedPastSettleCapShowsStarved() {
    Bridge d;
    d.run(3000 * kMs);
    d.f.parkHz = 88200.0;
    d.f.dacReason = quantapDACStatusEgressClosed;
    d.f.egressAccepting = 0;
    const uint64_t t = d.now + kTick;
    expectKind(d.at(t), quantapSilenceKindNone, quantapSilenceCardNone);
    expectKind(d.at(t + 1900 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    const uint64_t cap = quantap_silence_settle_cap_ns();
    expectKind(d.at(t + cap), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    expectKind(d.at(t + cap + 1000 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
}

void testSettleCap() {
    Bridge d;
    d.run(3000 * kMs);
    d.f.parkHz = 88200.0;
    d.f.dacReason = quantapDACStatusPreroll;
    const uint64_t t = d.now + kTick;
    expectKind(d.at(t), quantapSilenceKindNone, quantapSilenceCardNone);
    expectKind(d.at(t + 1900 * kMs), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    const uint64_t cap = quantap_silence_settle_cap_ns();
    QUANTAP_NATIVE_EXPECT_EQ(cap, 2000 * kMs);
    expectKind(d.at(t + cap), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    QUANTAP_NATIVE_EXPECT_EQ(d.s.graceUntilNs, 0ULL);
    expectKind(d.at(t + cap + 1000 * kMs - 1), quantapSilenceKindSwitching, quantapSilenceCardDAC);
    expectKind(d.at(t + cap + 1000 * kMs), quantapSilenceKindLost, quantapSilenceCardDAC, quantapSilenceSubDAC);
    for (int i = 0; i < 100; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(d.after(100 * kMs).kind, quantapSilenceKindLost);
    }
}

void testGraceAfterSwitch() {
    for (bool lost : {false, true}) {
        Bridge d;
        d.run(3000 * kMs);
        d.f.liveRateHandoff = 1;
        d.run(500 * kMs);
        d.f.liveRateHandoff = 0;
        if (lost) {
            d.f.writeSkip = quantapTapWriteSkipIngestOff;
        } else {
            d.tapFlows = false;
        }
        const uint64_t end = d.now + kTick;
        expectKind(d.at(end), quantapSilenceKindSwitching, quantapSilenceCardDAC);
        const uint64_t grace = quantap_silence_grace_ns();
        QUANTAP_NATIVE_EXPECT_EQ(grace, 1000 * kMs);
        QUANTAP_NATIVE_EXPECT_EQ(d.s.graceUntilNs, end + grace);
        QUANTAP_NATIVE_EXPECT_EQ(d.at(end + 900 * kMs).kind, quantapSilenceKindNone);
        QUANTAP_NATIVE_EXPECT_EQ(d.at(end + grace - 1).kind, quantapSilenceKindNone);
        QUANTAP_NATIVE_EXPECT_EQ(d.at(end + grace).kind, quantapSilenceKindNone);
        QUANTAP_NATIVE_EXPECT_EQ(d.at(end + grace + 1000 * kMs - 1).kind, quantapSilenceKindNone);
        QUANTAP_NATIVE_EXPECT_EQ(d.at(end + grace + 1000 * kMs).kind,
                                 lost ? quantapSilenceKindLost : quantapSilenceKindNoInput);
    }
}

void testRedAfterTenSeconds() {
    Bridge d;
    d.tapFlows = false;
    QuantapSilenceVerdict v = d.run(1100 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(v.kind, quantapSilenceKindNoInput);
    QUANTAP_NATIVE_EXPECT_EQ(v.tone, quantapSilenceToneOrange);
    const uint64_t since = d.s.shownSinceNs;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_red_after_ns(), 10'000 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(d.at(since + 10'000 * kMs - 1).tone, quantapSilenceToneOrange);
    QUANTAP_NATIVE_EXPECT_EQ(d.at(since + 10'000 * kMs).tone, quantapSilenceToneRed);
    d.tapFlows = true;
    d.run(1000 * kMs);
    d.f.writeSkip = quantapTapWriteSkipCadence;
    v = d.run(1100 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(v.kind, quantapSilenceKindLost);
    QUANTAP_NATIVE_EXPECT_EQ(v.tone, quantapSilenceToneOrange);
    const uint64_t lostSince = d.s.shownSinceNs;
    QUANTAP_NATIVE_EXPECT_EQ(d.at(lostSince + 10'000 * kMs - 1).tone, quantapSilenceToneOrange);
    QUANTAP_NATIVE_EXPECT_EQ(d.at(lostSince + 10'000 * kMs).tone, quantapSilenceToneRed);
    d.f.writeSkip = 0;
    d.useDSP();
    d.dspFlows = false;
    v = d.run(1100 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(v.sub, quantapSilenceSubDSPIdle);
    QUANTAP_NATIVE_EXPECT_EQ(v.tone, quantapSilenceToneRed);
    Bridge m;
    m.f.musicRunningOutput = 0;
    QUANTAP_NATIVE_EXPECT_EQ(m.run(20'000 * kMs).tone, quantapSilenceToneSecondary);
}

void testCounterRestarts() {
    const std::function<void(QuantapSilenceFacts&)> restarts[] = {
        [](QuantapSilenceFacts& f) { f.pathID = 9; f.tapCallbacks = 0; },
        [](QuantapSilenceFacts& f) { f.handoffID = 9; f.tapDrops = 0; },
        [](QuantapSilenceFacts& f) { f.dspID = 9; f.dspTapFrames = 0; f.dspEgressBytes = 0; },
        [](QuantapSilenceFacts& f) { f.tapCallbacks = 0; },
        [](QuantapSilenceFacts& f) { f.tapDrops = 0; },
        [](QuantapSilenceFacts& f) { f.dspTapFrames = 0; },
        [](QuantapSilenceFacts& f) { f.dspEgressBytes = 0; },
    };
    for (const auto& restart : restarts) {
        Bridge d;
        d.useDSP();
        d.f.tapDrops = 50;
        d.run(3000 * kMs);
        d.tapFlows = d.dspFlows = false;
        restart(d.f);
        const QuantapSilenceVerdict v = d.after(kTick);
        QUANTAP_NATIVE_EXPECT_EQ(v.kind, quantapSilenceKindNone);
        QUANTAP_NATIVE_EXPECT_EQ(d.s.candKind, quantapSilenceKindNone);
        d.tapFlows = d.dspFlows = true;
        QUANTAP_NATIVE_EXPECT_EQ(d.run(3000 * kMs).kind, quantapSilenceKindNone);
    }
    Bridge w;
    w.f.tapCallbacks = UINT64_MAX - 500;
    w.run(1000 * kMs);
    w.tapFlows = false;
    w.f.tapCallbacks = 3;
    QUANTAP_NATIVE_EXPECT_EQ(w.after(kTick).kind, quantapSilenceKindNone);
    w.tapFlows = true;
    QUANTAP_NATIVE_EXPECT_EQ(w.run(2000 * kMs).kind, quantapSilenceKindNone);
}

void testTickTiming() {
    Bridge d;
    d.tapFlows = false;
    d.run(500 * kMs);
    const QuantapSilenceBridgeState before = d.s;
    const uint64_t t = d.now;
    d.tapFlows = true;
    QUANTAP_NATIVE_EXPECT_EQ(d.at(t).kind, before.kind);
    QUANTAP_NATIVE_EXPECT_EQ(d.at(t - kMs).kind, before.kind);
    QUANTAP_NATIVE_EXPECT(std::memcmp(&before, &d.s, sizeof(before)) == 0);
    Bridge g;
    g.tapFlows = false;
    g.after(kTick);
    QUANTAP_NATIVE_EXPECT_EQ(g.after(5000 * kMs).kind, quantapSilenceKindNoInput);
    Bridge slow;
    slow.tapFlows = false;
    QuantapSilenceVerdict v{};
    uint64_t shownAt = 0;
    for (int i = 1; i <= 10 && shownAt == 0; ++i) {
        v = slow.after(500 * kMs);
        if (v.kind == quantapSilenceKindNoInput) shownAt = slow.now - kT0;
    }
    QUANTAP_NATIVE_EXPECT_EQ(shownAt, 1500 * kMs);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SilenceKindBridgeTimingPolicyTests) {
    testDebounceEdges();
    testPriorityExhaustive();
    testSettleCap();
    testEgressClosedPastSettleCapShowsStarved();
    testHuntGatedPastSettleCapShowsStarved();
    testDACNotReadyPastSettleCapShowsStarved();
    testGraceAfterSwitch();
    testRedAfterTenSeconds();
    testCounterRestarts();
    testTickTiming();
}
