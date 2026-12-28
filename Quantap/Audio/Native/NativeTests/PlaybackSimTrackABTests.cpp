// Next track and A/B, judged by the tone the DAC plays.

#include "NativeTestAssert.hpp"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkClockTest.h"

#include "DSPBlock.h"
#include "DSPKernelBridge.h"

namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr int kL = 4;
constexpr uint64_t kHearNs = 400 * kMs;
constexpr uint64_t kPrimeNs = 1500 * kMs;
constexpr double kSwitchBoundSec = 0.40;

void listenUntilLive(World& w, double egress) {
    w.runUntil(w.now() + kPrimeNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return dspDiag(w).blocks > 0 && spt::accepting(w.slot()) != 0;
    });
    expectLiveAt(w, egress);
    const int good = w.probe().goodHalfPeriods();
    w.runUntil(w.now() + kHearNs, [&w, good] { return w.probe().goodHalfPeriods() > good; });
    QUANTAP_NATIVE_EXPECT(w.probe().goodHalfPeriods() > good);
}

void testNextTrackKeepsTheLockAndTheDACPlays() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.startDSP = 1;
    cfg.multiplier = kL;
    cfg.tapFrames = 512;
    cfg.filterLength = quantap_dsp_sinc_tap_length_clamp(1);
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    const double egress = k441 * static_cast<double>(kL);
    listenUntilLive(w, egress);
    const int clocks = quantap_sourcesink_test_clock_count();
    const int good = w.probe().goodHalfPeriods();
    const size_t idx = w.probe().actionCount();
    w.act("next-track", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::halMusicPlayKickApply(&s, k441);
    });
    QUANTAP_NATIVE_EXPECT_NEAR(w.slot().facts.lockedHz, k441);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    w.runUntil(w.now() + kHearNs, [&w, good] { return w.probe().goodHalfPeriods() > good; });
    expectLiveAt(w, egress);
    expectHealthy(w, "next track");
    expectTTFA(w, idx, kSwitchBoundSec, "next track");
}

void testABHoldThenCompareStillPlays() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.startDSP = 1;
    cfg.multiplier = kL;
    cfg.tapFrames = 512;
    cfg.filterLength = quantap_dsp_sinc_tap_length_clamp(1);
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    const double egress = k441 * static_cast<double>(kL);
    listenUntilLive(w, egress);
    const int clocks = quantap_sourcesink_test_clock_count();
    int good = w.probe().goodHalfPeriods();
    size_t idx = w.probe().actionCount();
    w.act("ab-hold", [](quantap::sourcesink::Slot& s) {
        s.dspLive.abOutput = quantapDSPABOutputHold;
        s.dspLive.abKind = quantapDSPABKindNone;
        quantap::sourcesink::halApplyAB(&s);
    });
    QUANTAP_NATIVE_EXPECT(w.slot().hal.dspCompareGraph == nullptr);
    w.runUntil(w.now() + kHearNs, [&w, good] { return w.probe().goodHalfPeriods() > good; });
    expectLiveAt(w, egress);
    expectHealthy(w, "A/B hold");
    expectTTFA(w, idx, kSwitchBoundSec, "A/B hold");

    good = w.probe().goodHalfPeriods();
    idx = w.probe().actionCount();
    w.act("ab-compare", [](quantap::sourcesink::Slot& s) {
        s.dspLive.abOutput = quantapDSPABOutputDual;
        s.dspLive.abKind = quantapDSPABKindPEQOff;
        s.dspLive.abListenLane = 2;
        quantap::sourcesink::halApplyAB(&s);
    });
    QUANTAP_NATIVE_EXPECT(w.slot().hal.dspCompareGraph != nullptr);
    w.runUntil(w.now() + kHearNs, [&w, good] { return w.probe().goodHalfPeriods() > good; });
    expectLiveAt(w, egress);
    expectHealthy(w, "A/B compare");
    expectTTFA(w, idx, kSwitchBoundSec, "A/B compare");
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimTrackABTests) {
    testNextTrackKeepsTheLockAndTheDACPlays();
    testABHoldThenCompareStillPlays();
}
