#include "NativeTestAssert.hpp"
#include "SourceToSinkClockTest.h"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"
#include <cstdio>
#include "SourceToSinkInternal.hpp"
#include "PolicyTables.h"
#include "DSPBlock.h"
#include "LocalDACProgramTest.h"

namespace sub_0 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k96 = 96000.0;
constexpr double k192 = 192000.0;
constexpr double k441 = kPCMRate44100;
constexpr uint64_t kAfterNs = 1500 * kMs;
constexpr uint64_t kPausedEnterNs = 300 * kMs;
constexpr double kI2BoundSec = 0.5;

using Samples = std::vector<SilenceHooks::Sample>;

void expectPausedBetween(const Samples& samples, uint64_t fromNs, uint64_t toNs, const char* scenario) {
    bool seen = false;
    for (const auto& s : samples) {
        if (s.t < fromNs || s.t >= toNs) continue;
        if (s.v.kind == quantapSilenceKindPaused) seen = true;
        const bool ok = s.v.kind == quantapSilenceKindPaused || s.v.kind == quantapSilenceKindNone;
        if (!ok) {
            char msg[200];
            std::snprintf(msg, sizeof(msg), "%s: silence kind %d sub %d at t=%.3f ms while paused", scenario, s.v.kind,
                          s.v.sub, static_cast<double>(s.t) * 1e-6);
            quantap::native_test::expectFailed(std::source_location::current(), msg);
            return;
        }
        if (s.t >= fromNs + kPausedEnterNs + kSilenceTickNs) QUANTAP_NATIVE_EXPECT_EQ(s.v.kind, quantapSilenceKindPaused);
    }
    QUANTAP_NATIVE_EXPECT(seen);
}

uint64_t runH4RapidHopMidHandoff() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k441;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    w.silence().trace(0, kSilenceTickNs);
    coldStart(w);
    expectLiveAt(w, k441);
    const uint64_t hopAt = w.now();
    w.setFileHz(k96);
    w.act("hop-B", [](quantap::sourcesink::Slot& s) {
        if (s.facts.gridPhase == quantapTrackRatePhasePlaying) {
            quantap::sourcesink::halHuntStepTo(&s, k96, 0);
        }
    });
    w.runUntil(w.now() + 3000 * kMs, [&w] {
        return quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0 || (w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), k96) != 0);
    });
    std::fprintf(stderr, "playback-sim H4 hop-C at +%.1f ms, handoff=%d locked=%.0f\n",
                 static_cast<double>(w.now() - hopAt) * 1e-6, quantap::sourcesink::musicState(&w.slot()).liveRateHandoff, w.lockedHz());
    w.setFileHz(k192);
    w.act("hop-C", [](quantap::sourcesink::Slot& s) { quantap::sourcesink::halHuntStepTo(&s, k192, 0); });
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).listenEgressPolls, 0);
    w.runUntil(w.now() + 3000 * kMs, [&w] { return w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), k192) != 0; });
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    const uint64_t lockNs = w.now();
    const size_t lockIdx = w.probe().actionCount();
    w.act("C lock", [](quantap::sourcesink::Slot&) {});
    w.runUntil(w.now() + kAfterNs);
    expectLiveAt(w, k192);
    expectHealthy(w, "H4 rapid hop");
    expectTTFA(w, lockIdx, kI2BoundSec, "H4 C lock");
    QUANTAP_NATIVE_EXPECT(w.sinceAction().clocks <= 1);
    expectBitPerfectUntil(w, w.now() + 200 * kMs);
    const auto rates = spt::clockRates();
    QUANTAP_NATIVE_EXPECT(!rates.empty());
    if (!rates.empty()) QUANTAP_NATIVE_EXPECT_NEAR(rates.back(), k192);
    for (double step : {kPCMRate48000, kPCMRate88200, kPCMRate176400}) {
        spt::expectNoClockAt(step);
    }
    expectSwitchingThenNone(w.silence().samples, 0, lockNs, w.probe().ttfaSeconds(lockIdx), "H4 rapid hop");
    return w.probe().digest();
}

void testH4RapidHopMidHandoff() {
    const uint64_t d1 = runH4RapidHopMidHandoff();
    QUANTAP_NATIVE_EXPECT_EQ(d1, runH4RapidHopMidHandoff());
}

uint64_t runH5aPauseResume() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.fileHz = k96;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    w.silence().trace(0, kSilenceTickNs);
    coldStart(w);
    expectLiveAt(w, k96);
    const uint64_t pauseAt = w.now();
    w.act("pause", [&w](quantap::sourcesink::Slot&) {
        w.setMusicRunning(false);
        w.silence().sourceZero = true;
    });
    w.runUntil(w.now() + 2 * 1000 * kMs);
    QUANTAP_NATIVE_EXPECT(quantap_audio_hunt_egress_gated() != 0);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k96);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(w.sinceAction().clocks, 0);
    expectHealthy(w, "H5a pause");
    const uint64_t resumeAt = w.now();
    expectPausedBetween(w.silence().samples, pauseAt, resumeAt, "H5a pause");
    const size_t resumeIdx = w.probe().actionCount();
    w.act("resume", [&w](quantap::sourcesink::Slot& s) {
        w.silence().sourceZero = false;
        w.setMusicRunning(true);
        quantap::sourcesink::halQueuePauseHoldReopen(&s);
    });
    w.runUntil(w.now() + kAfterNs);
    expectLiveAt(w, k96);
    expectHealthy(w, "H5a resume");
    expectTTFA(w, resumeIdx, kI2BoundSec, "H5a resume");
    QUANTAP_NATIVE_EXPECT_EQ(w.sinceAction().clocks, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k96);
    expectBitPerfectUntil(w, w.now() + 200 * kMs);
    expectSwitchingThenNone(w.silence().samples, resumeAt, resumeAt, w.probe().ttfaSeconds(resumeIdx), "H5a resume", true);
    const uint64_t blinkAt = w.now();
    w.act("blink", [&w](quantap::sourcesink::Slot&) { w.silence().sourceZero = true; });
    w.runUntil(w.now() + 80 * kMs);
    w.act("blink-off", [&w](quantap::sourcesink::Slot&) { w.silence().sourceZero = false; });
    w.runUntil(w.now() + kAfterNs);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k96);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(w.sinceAction().clocks, 0);
    expectHealthy(w, "H5a blink");
    for (const auto& s : w.silence().samples) {
        if (s.t < blinkAt) continue;
        const bool blames = s.v.kind == quantapSilenceKindZeros || s.v.kind == quantapSilenceKindNoInput ||
                            s.v.kind == quantapSilenceKindLost;
        QUANTAP_NATIVE_EXPECT(!blames);
    }
    if (!w.silence().samples.empty()) QUANTAP_NATIVE_EXPECT_EQ(w.silence().samples.back().v.kind, quantapSilenceKindNone);
    return w.probe().digest();
}

void testH5aPauseResume() {
    const uint64_t d1 = runH5aPauseResume();
    QUANTAP_NATIVE_EXPECT_EQ(d1, runH5aPauseResume());
}

void testH5bPauseMidHandoff() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.fileHz = k96;
    cfg.multiplier = 8;
    cfg.startDSP = 1;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    w.silence().trace(0, kSilenceTickNs);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    w.runUntil(3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    w.runUntil(w.now() + kAfterNs);
    expectLiveAt(w, 768000.0);
    expectHeadroom(w, "H5b start 768k");
    w.act(
        "dsp-off-handoff",
        [](quantap::sourcesink::Slot& s) {
            s.settings.dspOn = 0;
            quantap::sourcesink::halConfigureDSP(&s);
        },
        quantap::sourcesink::kConfigureOffWiped, 50 * kMs);
    w.runUntil(w.now() + 2000 * kMs, [&w] { return quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0; });
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhaseHandingOff);
    const uint64_t pauseAt = w.now();
    w.act("pause-handoff", [&w](quantap::sourcesink::Slot&) {
        w.setMusicRunning(false);
        w.silence().sourceZero = true;
    });
    w.runUntil(w.now() + 500 * kMs);
    if (quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhaseHandingOff);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhasePlaying);
    }
    const uint64_t resumeAt = w.now();
    expectPausedBetween(w.silence().samples, pauseAt, resumeAt, "H5b pause");
    const size_t resumeIdx = w.probe().actionCount();
    w.act("resume-handoff", [&w](quantap::sourcesink::Slot& s) {
        w.silence().sourceZero = false;
        w.setMusicRunning(true);
        quantap::sourcesink::halQueuePauseHoldReopen(&s);
    });
    w.runUntil(w.now() + 2000 * kMs);
    expectHealthy(w, "H5b pause handoff");
    expectLiveAt(w, k96);
    expectTTFA(w, resumeIdx, kI2BoundSec, "H5b resume");
    QUANTAP_NATIVE_EXPECT(w.maxHandoffPolls() < 80);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k96);
    spt::expectNoClockAt(176400.0);
    expectSwitchingThenNone(w.silence().samples, resumeAt, resumeAt, w.probe().ttfaSeconds(resumeIdx), "H5b resume", true);
}

void testLockedBriefIntroGapsDoNotFlapPauseGate() {
    Config cfg;
    cfg.mixHz = kPCMRate44100;
    cfg.fileHz = kPCMRate44100;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    coldStart(w);
    expectLiveAt(w, kPCMRate44100);
    const int clocksAtLock = w.counts().clocks;
    for (int rep = 0; rep < 4; ++rep) {
        w.act("brief-gap", [&w](quantap::sourcesink::Slot&) {
            w.setMusicRunning(false);
            w.silence().sourceZero = true;
        });
        w.runUntil(w.now() + 400 * kMs);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
        w.act("brief-resume", [&w](quantap::sourcesink::Slot&) {
            w.silence().sourceZero = false;
            w.setMusicRunning(true);
        });
        w.runUntil(w.now() + 400 * kMs);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(w.counts().clocks, clocksAtLock);
    expectLiveAt(w, kPCMRate44100);
    expectHealthy(w, "44.1k brief gaps");

    // Genuine >1.5 s pause still closes pause-gate and resumes cleanly.
    w.act("real-pause", [&w](quantap::sourcesink::Slot&) {
        w.setMusicRunning(false);
        w.silence().sourceZero = true;
    });
    w.runUntil(w.now() + 2 * 1000 * kMs);
    QUANTAP_NATIVE_EXPECT(quantap_audio_hunt_egress_gated() != 0);
    const size_t resumeIdx = w.probe().actionCount();
    w.act("real-resume", [&w](quantap::sourcesink::Slot&) {
        w.silence().sourceZero = false;
        w.setMusicRunning(true);
    });
    w.runUntil(w.now() + kAfterNs);
    expectLiveAt(w, kPCMRate44100);
    expectHealthy(w, "44.1k real resume");
    expectTTFA(w, resumeIdx, kI2BoundSec, "44.1k real resume");
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimHuntHopTests) {
    testH4RapidHopMidHandoff();
    testH5aPauseResume();
    testH5bPauseMidHandoff();
    testLockedBriefIntroGapsDoNotFlapPauseGate();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr double k192 = 192000.0;
constexpr double kHuntLockBoundSec = 3.0;
constexpr double kI2BoundSec = 0.5;
constexpr uint64_t kAfterLockNs = 1500 * kMs;
constexpr uint64_t kHuntWindowNs = static_cast<uint64_t>(kHuntLockBoundSec * 1e9);

constexpr double kWalk[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};

void expectHuntMixWalk(World& w) {
    for (double hz : kWalk) {
        QUANTAP_NATIVE_EXPECT(w.mixSetContains(hz));
    }
    double mix = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(spt::kMix, &mix), noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(mix, k192);
}

void expectHuntSilence(const Trace& t, const char* scenario) {
    bool switching = false;
    for (const auto& s : t.samples) switching = switching || s.v.kind == quantapSilenceKindSwitching;
    QUANTAP_NATIVE_EXPECT(switching);
    expectSwitchingThenNone(t.samples, 0, t.actionNs, t.ttfa, scenario);
}

uint64_t runHunt441To192(const Config& cfg, Trace* trace, bool checkBitPerfect) {
    World w(cfg);
    if (trace != nullptr) w.silence().trace(0, kSilenceTickNs);
    const uint64_t huntStart = w.now();
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 0);
    QUANTAP_NATIVE_EXPECT(w.slot().hal.unit == nullptr);
    w.runUntil(huntStart + kHuntWindowNs, [&w] { return w.huntLocked(); }, true, false);
    const uint64_t lockNs = w.now();
    QUANTAP_NATIVE_EXPECT_EQ(w.probe().goodHalfPeriods(), 0);
    const double lockSec = static_cast<double>(w.now() - huntStart) * 1e-9;
    std::fprintf(stderr, "playback-sim hunt: locked after %.1f ms\n", lockSec * 1e3);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    QUANTAP_NATIVE_EXPECT(lockSec <= kHuntLockBoundSec);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k192);
    expectHuntMixWalk(w);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 0);
    w.noteLockAction();
    const size_t lockIdx = w.probe().actionCount() > 0 ? w.probe().actionCount() - 1 : 0;
    w.runUntil(w.now() + kAfterLockNs);
    const double egress = cfg.startDSP != 0 ? k192 * static_cast<double>(cfg.multiplier) : k192;
    expectLiveAt(w, egress);
    expectOneRateProgram(w, egress);
    if (cfg.startDSP != 0) {
        spt::expectNoClockAt(kPCMRate44100);
        spt::expectNoClockAt(192000.0);
        spt::expectNoClockAt(176400.0);
        const auto rates = spt::clockRates();
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(rates.size()), 1);
        if (!rates.empty()) QUANTAP_NATIVE_EXPECT_NEAR(rates[0], egress);
    }
    expectHuntMixWalk(w);
    expectHealthy(w, "H1 hunt");
    expectTTFA(w, lockIdx, kI2BoundSec, "hunt lock");
    if (checkBitPerfect) {
        expectBitPerfectUntil(w, w.now() + 200 * kMs);
    }
    if (trace != nullptr) {
        trace->actionNs = lockNs;
        trace->ttfa = w.probe().ttfaSeconds(lockIdx);
        trace->samples = w.silence().samples;
    }
    return w.probe().digest();
}

void testH1HuntDSPOff() {
    for (int tap : {512, 2048}) {
        Config cfg;
        cfg.mixHz = k441;
        cfg.fileHz = k192;
        cfg.followsMusic = 1;
        cfg.startHunting = 1;
        cfg.startDSP = 0;
        cfg.tapFrames = tap;
        Trace tr;
        const uint64_t d1 = runHunt441To192(cfg, &tr, true);
        const uint64_t d2 = runHunt441To192(cfg, nullptr, true);
        QUANTAP_NATIVE_EXPECT_EQ(d1, d2);
        expectHuntSilence(tr, tap == 512 ? "H1 tap=512" : "H1 tap=2048");
    }
}

void testH2HuntDSPOn() {
    for (int tap : {512, 2048}) {
        Config cfg;
        cfg.mixHz = k441;
        cfg.fileHz = k192;
        cfg.followsMusic = 1;
        cfg.startHunting = 1;
        cfg.startDSP = 1;
        cfg.multiplier = 4;
        cfg.tapFrames = tap;
        Trace tr;
        const uint64_t d1 = runHunt441To192(cfg, &tr, false);
        const uint64_t d2 = runHunt441To192(cfg, nullptr, false);
        QUANTAP_NATIVE_EXPECT_EQ(d1, d2);
        expectHuntSilence(tr, tap == 512 ? "H2 tap=512" : "H2 tap=2048");
    }
}

void testH4KickedTo441AtTopRungLocks441() {
    constexpr double kKickLockBoundSec = 12.0;
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k192;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.startDSP = 0;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    const uint64_t huntStart = w.now();
    w.runUntil(huntStart + kHuntWindowNs, [] {
        double mix = 0;
        return quantap_mix_hal_get_nominal_sample_rate(spt::kMix, &mix) == noErr &&
               quantap_hal_rate_matches(mix, k192) != 0; }, true, false);
    QUANTAP_NATIVE_EXPECT(!w.huntLocked());
    expectHuntMixWalk(w);
    quantap_mix_hal_test_set(spt::kMix, k441);
    w.setFileHz(k441);
    const uint64_t kickNs = w.now();
    w.runUntil(kickNs + static_cast<uint64_t>(20.0 * 1e9), [&w] { return w.huntLocked(); }, true, false);
    const double lockSec = static_cast<double>(w.now() - kickNs) * 1e-9;
    std::fprintf(stderr, "playback-sim hunt H4: locked %.1f s after the kick\n", lockSec);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    QUANTAP_NATIVE_EXPECT_NEAR(w.lockedHz(), k441);
    QUANTAP_NATIVE_EXPECT(lockSec <= kKickLockBoundSec);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimHuntTests) {
    testH1HuntDSPOff();
    testH2HuntDSPOn();
    testH4KickedTo441AtTopRungLocks441();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr uint64_t kPlayNs = 1500 * kMs;
constexpr uint64_t kPauseNs = 1500 * kMs;

void testArmingKeepFillTrimsDSPIngressLead() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.startDSP = 1;
    cfg.multiplier = 8;
    cfg.tapFrames = 512;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    listenUntilLive(w, k441 * 8.0, kPlayNs);
    const int preroll = quantap_dsp_run_ingress_preroll_frames(k441);
    QUANTAP_NATIVE_EXPECT(preroll > 0);
    QUANTAP_NATIVE_EXPECT_EQ(dspDiag(w).egressLeadFrames, preroll);
    if (w.slot().facts.lockedHz < quantap_pcm_min_rate()) w.slot().facts.lockedHz = k441;
    quantap::sourcesink::slotLoopState(&w.slot()).parkHz = w.slot().facts.lockedHz;
    quantap::sourcesink::slotArmOpeningFillAt(&w.slot(), w.slot().facts.lockedHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotKeepsOpeningFill(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dspDiag(w).egressLeadFrames, 0);
    expectLiveAt(w, k441 * 8.0);
}

void testPauseResumeSkipsDSPIngressPreroll() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k441;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.startDSP = 1;
    cfg.multiplier = 16;
    cfg.tapFrames = 512;
    cfg.filterLength = quantap_dsp_sinc_tap_length_default();
    cfg.sourceBits = 24;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    w.runUntil(w.now() + 3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    w.runUntil(w.now() + 2000 * kMs, [&w] { return w.probe().ttfaSeconds(0) > 0; });
    QUANTAP_NATIVE_EXPECT(w.probe().ttfaSeconds(0) > 0);
    const int preroll = quantap_dsp_run_ingress_preroll_frames(k441);
    QUANTAP_NATIVE_EXPECT(preroll > 0);
    w.act("pause", [&w](quantap::sourcesink::Slot&) {
        w.setMusicRunning(false);
        w.silence().sourceZero = true;
    });
    w.runUntil(w.now() + kPauseNs);
    const size_t idx = w.probe().actionCount();
    w.act("resume", [&w](quantap::sourcesink::Slot& s) {
        w.silence().sourceZero = false;
        w.setMusicRunning(true);
        quantap::sourcesink::halQueuePauseHoldReopen(&s);
    });
    w.runUntil(w.now() + 1000 * kMs, [&w, idx] {
        quantap::sourcesink::halListen(&w.slot());
        return w.probe().ttfaSeconds(idx) > 0;
    });
    QUANTAP_NATIVE_EXPECT_EQ(dspDiag(w).egressLeadFrames, 0);
    expectTTFA(w, idx, 0.150, "kept-fill pause resume");
    const double limitMs = 150.0;
    const double prerollMs = 1e3 * static_cast<double>(preroll) / k441;
    std::fprintf(stderr, "playback-sim kept-fill pause resume: first audio after %.1f ms (limit %.0f ms, DSP preroll %.0f ms)\n",
                 w.probe().ttfaSeconds(idx) * 1e3, limitMs, prerollMs);
    QUANTAP_NATIVE_EXPECT(w.probe().ttfaSeconds(idx) * 1e3 < prerollMs);
    expectLiveAt(w, k441 * 16.0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimKeptFillPrerollTests) {
    testArmingKeepFillTrimsDSPIngressLead();
    testPauseResumeSkipsDSPIngressPreroll();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k96 = 96000.0;
constexpr double k192 = 192000.0;
constexpr double k384 = 384000.0;
constexpr uint64_t kSteadyNs = 1000 * kMs;

Config cfgAt(double fileHz, uint32_t dacMaxHz, int mode = 0) {
    Config cfg;
    cfg.mixHz = fileHz;
    cfg.fileHz = fileHz;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.startDSP = 1;
    cfg.multiplier = mode;
    cfg.dacMaxHz = dacMaxHz;
    cfg.tapFrames = 512;
    return cfg;
}

void capDACTo(uint32_t maxHz) {
    const double all[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400,
        192000.0, 352800.0, 384000.0, 705600.0, 768000.0};
    double use[10];
    int n = 0;
    for (double r : all) {
        if (r <= static_cast<double>(maxHz) + 0.5) use[n++] = r;
    }
    quantap_local_dac_program_test_set_rates(use, n);
}

void hopTo(World& w, double hz) {
    w.setFileHz(hz);
    w.act("hop", [hz](quantap::sourcesink::Slot& s) { quantap::sourcesink::halHuntStepTo(&s, hz, 0); });
    w.runUntil(w.now() + 3000 * kMs, [&w, hz] {
        return w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), hz) != 0;
    });
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    w.runUntil(w.now() + kSteadyNs);
}

void testRateHopDownToOneXKeepsDSP() {
    World w(cfgAt(k96, 192000));
    coldStart(w);
    expectLiveAt(w, k192);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 2);
    hopTo(w, k192);
    expectLiveAt(w, k192);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT(w.slot().hal.dspRun != nullptr);
}

void testRateHopUpFromOneX() {
    World w(cfgAt(k192, 192000));
    coldStart(w);
    expectLiveAt(w, k192);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    hopTo(w, k96);
    expectLiveAt(w, k192);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 2);
}

void testOneXToUnplayableClampsOff() {
    World w(cfgAt(k192, 192000));
    capDACTo(192000);
    coldStart(w);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    w.setFileHz(k384);
    w.act("hop-unplayable", [](quantap::sourcesink::Slot& s) { quantap::sourcesink::halHuntStepTo(&s, k384, 0); });
    w.runUntil(w.now() + 2000 * kMs);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rate_matches(w.lockedHz(), k384) == 0);
}

void testDSPToggleAtOneXKeepsDACRate() {
    World w(cfgAt(k192, 192000));
    coldStart(w);
    expectLiveAt(w, k192);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
    const double before = w.lastClock();
    w.act("dsp-off", [](quantap::sourcesink::Slot& s) { s.settings.dspOn = 0; });
    w.runUntil(w.now() + kSteadyNs);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lastClock(), before);
    w.act("dsp-on", [](quantap::sourcesink::Slot& s) { s.settings.dspOn = 1; });
    w.runUntil(w.now() + kSteadyNs);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lastClock(), before);
    QUANTAP_NATIVE_EXPECT_NEAR(before, k192);
}

void testModeChangeAtOneXNoRebuild() {
    World w(cfgAt(k192, 192000, 0));
    coldStart(w);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
    const int programs = w.counts().programs;
    w.act("mode-2", [](quantap::sourcesink::Slot& s) { s.settings.multiplier = 2; });
    w.runUntil(w.now() + kSteadyNs);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(w.counts().programs, programs);
}

void testDACMaxDropFallsToOneX() {
    World w(cfgAt(k192, 768000));
    coldStart(w);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::appliedMultiplier(&w.slot()) >= 2);
    w.act("dac-max-drop", [](quantap::sourcesink::Slot& s) {
        s.settings.dacMaxRateHz = 192000;
        s.hal.liveDACMaxHz = 192000;
    });
    w.runUntil(w.now() + kSteadyNs);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&w.slot()), 1);
}

} // namespace

QUANTAP_NATIVE_TEST_SELF_SHARDED(PlaybackSimOneXTests) {
    const int before = quantap::native_test::failureCount();
    void (*const cases[])() = {
        &testRateHopDownToOneXKeepsDSP,
        &testRateHopUpFromOneX,
        &testOneXToUnplayableClampsOff,
        &testDSPToggleAtOneXKeepsDACRate,
        &testModeChangeAtOneXNoRebuild,
        &testDACMaxDropFallsToOneX,
    };
    for (auto fn : cases) {
        if (quantap::native_test::claimSelfShardCase()) {
            fn();
        }
    }
    return quantap::native_test::failureCount() - before;
}

} // namespace sub_3
