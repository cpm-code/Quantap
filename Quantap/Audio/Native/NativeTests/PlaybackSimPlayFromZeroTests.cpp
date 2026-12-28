#include "NativeTestAssert.hpp"
#include "SourceToSinkClockTest.h"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"
#include "MusicPostLockBridge.h"
#include <cstdio>
#include "SourceToSinkInternal.hpp"
#include "PolicyTables.h"
#include "DSPBlock.h"
#include "DSPKernelBridge.h"
#include "TapPath.h"
#include <source_location>

namespace sub_0 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k96 = 96000.0;
constexpr double k441 = kPCMRate44100;

void testHuntHopPlayFromZeroVerified() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k441;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    w.runUntil(3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    w.runUntil(w.now() + 1000 * kMs);
    expectLiveAt(w, k441);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(2);
    quantap::sourcesink::musicState(&w.slot()).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    quantap::sourcesink::musicState(&w.slot()).postLockClockArmed = 0;
    quantap::sourcesink::musicState(&w.slot()).postLockSeekTries = 0;
    quantap::sourcesink::musicState(&w.slot()).postLockRestartNs = 0;
    quantap::sourcesink::musicState(&w.slot()).postLockSeekNs = 0;
    const int zeroBefore = quantap_sourcesink_test_play_from_zero_count();
    w.setFileHz(k96);
    w.act("hop-96", [](quantap::sourcesink::Slot& s) {
        if (s.facts.gridPhase == quantapTrackRatePhasePlaying) {
            quantap::sourcesink::halHuntStepTo(&s, k96, 0);
        }
    });
    w.runUntil(w.now() + 3000 * kMs, [&w] {
        return w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), k96) != 0 &&
               quantap::sourcesink::musicState(&w.slot()).playFromZeroCause == quantapPlayFromZeroCauseNone && quantap_sourcesink_test_play_from_zero_succeeded() != 0 &&
               quantap::sourcesink::musicState(&w.slot()).liveRateHandoff == 0;
    });
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_from_zero_count() >= zeroBefore + 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_is_player_at_zero(
                              1, quantap_sourcesink_test_play_from_zero_position(), 0.25) != 0);
    expectLiveAt(w, k96);
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

struct ToggleCase {
    const char* label;
    int startDSP;
    int startL;
    int endDSP;
    int endL;
};

double toggleDACHz(int dspOn, int multiplier) { return dspOn != 0 ? k441 * multiplier : k441; }

void settleLiveAt(World& w, double hz, uint64_t capNs, int* sawCause) {
    const uint64_t endNs = w.now() + capNs;
    while (w.now() < endNs) {
        w.runUntil(w.now() + 20 * kMs);
        if (sawCause != nullptr && quantap::sourcesink::musicState(&w.slot()).playFromZeroCause != quantapPlayFromZeroCauseNone) *sawCause = 1;
        if (quantap::sourcesink::musicState(&w.slot()).liveRateHandoff == 0 && spt::accepting(w.slot()) == 1 &&
            quantap_hal_rate_matches(quantap::sourcesink::halEgressRate(&w.slot()), hz) != 0) {
            break;
        }
    }
    expectLiveAt(w, hz);
}

// Hunt lock restarts track once; subsequent DSP toggle hands off without restarting.
void runToggleAfterHuntLock(const ToggleCase& c) {
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k441;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    cfg.multiplier = c.startL;
    cfg.startDSP = c.startDSP;
    World w(cfg);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 30.0, 1);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    quantap::sourcesink::musicState(&w.slot()).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    w.runUntil(w.now() + 3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    w.runUntil(w.now() + 6000 * kMs, [&w] {
        return quantap::sourcesink::musicState(&w.slot()).playFromZeroCause == quantapPlayFromZeroCauseNone && quantap::sourcesink::musicState(&w.slot()).liveRateHandoff == 0;
    });
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).playFromZeroCause, quantapPlayFromZeroCauseNone);
    settleLiveAt(w, toggleDACHz(c.startDSP, c.startL), 3000 * kMs, nullptr);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 30.0, 1);
    const int endDSP = c.endDSP;
    const int endL = c.endL;
    w.act(c.label, [endDSP, endL](quantap::sourcesink::Slot& s) {
        s.settings.dspOn = endDSP;
        s.settings.multiplier = endL;
        quantap::sourcesink::halConfigureDSP(&s);
    });
    int sawPending = 0;
    settleLiveAt(w, toggleDACHz(c.endDSP, c.endL), 3000 * kMs, &sawPending);
    w.runUntil(w.now() + 1000 * kMs, [&w, &sawPending] {
        if (quantap::sourcesink::musicState(&w.slot()).playFromZeroCause != quantapPlayFromZeroCauseNone) sawPending = 1;
        return false;
    });
    QUANTAP_NATIVE_EXPECT_EQ(sawPending, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 0);
    expectLiveAt(w, toggleDACHz(c.endDSP, c.endL));
    if (quantap_sourcesink_test_play_from_zero_count() != 0 || sawPending != 0) {
        std::fprintf(stderr, "playback-sim [%s]: DSP toggle restarted the track\n", c.label);
    }
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

void testDSPToggleAfterHuntLockNeverPlaysFromZero() {
    constexpr ToggleCase kCases[] = {
        {"dsp-on same source rate", 0, 8, 1, 8},
        {"dsp-off same source rate", 1, 8, 0, 8},
        {"dsp multiplier 8->4", 1, 8, 1, 4},
    };
    for (const ToggleCase& c : kCases) runToggleAfterHuntLock(c);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimPlayFromZeroTests) {
    testHuntHopPlayFromZeroVerified();
    testDSPToggleAfterHuntLockNeverPlaysFromZero();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr double kNewToneHz = 1471.0;
constexpr uint64_t kPlayNs = 400 * kMs;
constexpr uint64_t kMusicMoveNs = 500 * kMs;
constexpr int kMatch = 64;

float srcAt(const World& w, uint64_t n, double toneHz) {
    return sourceSample(n, w.config().mixHz, w.config().fileHz > 0 ? w.config().fileHz : w.config().mixHz,
                        w.config().sourceBits, toneHz);
}

uint64_t playLeadFrames(double hz) {
    return static_cast<uint64_t>(quantap_clock_domain_dac_frames(hz, 512));
}

int captureHasSourceRange(const World& w, uint64_t from, uint64_t to, double toneHz, uint64_t* matchedOff = nullptr) {
    const auto& cap = w.capturedLeft();
    const size_t n = cap.size();
    if (n < static_cast<size_t>(kMatch) || to <= from + static_cast<uint64_t>(kMatch)) return 0;
    for (size_t i = 0; i + static_cast<size_t>(kMatch) <= n; ++i) {
        for (uint64_t off = from; off + static_cast<uint64_t>(kMatch) <= to; ++off) {
            size_t k = 0;
            while (k < static_cast<size_t>(kMatch) && cap[i + k] == srcAt(w, off + k, toneHz)) ++k;
            if (k == static_cast<size_t>(kMatch)) {
                if (matchedOff != nullptr) *matchedOff = off;
                return 1;
            }
        }
    }
    return 0;
}

void playUntilLive(World& w) {
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(w.now() + 2000 * kMs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return spt::accepting(w.slot()) == 1 && spt::ringAvail(w.slot().hal.egressRing) > 0;
    });
    expectLiveAt(w, k441);
    w.runUntil(w.now() + kPlayNs);
}

void testSameFormatTrackSwitchDropsOldTrack() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.tapFrames = 512;
    World w(cfg);
    playUntilLive(w);
    const uint64_t oldEnd = w.sourceFrames();
    const uint64_t lead = playLeadFrames(k441);
    const uint64_t oldFrom = oldEnd > lead ? oldEnd - lead : 0;
    QUANTAP_NATIVE_EXPECT(oldEnd > oldFrom + static_cast<uint64_t>(kMatch));
    w.setToneHz(kNewToneHz);
    const uint64_t newFrom = w.sourceFrames();
    const uint64_t stepNs = w.now();
    w.act("same-format-switch", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::halMusicPlayKickApply(&s, k441);
    });
    QUANTAP_NATIVE_EXPECT_NEAR(w.slot().facts.lockedHz, k441);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(w.sinceAction().clocks, 0);
    w.capture(true);
    uint64_t heardNs = 0;
    const uint64_t capNs = w.now() + 1000 * kMs;
    while (w.now() < capNs) {
        w.runUntil(w.now() + 25 * kMs, [&w] {
            quantap::sourcesink::halListen(&w.slot());
            return false;
        });
        if (heardNs == 0 && captureHasSourceRange(w, newFrom, w.sourceFrames(), kNewToneHz) != 0) {
            heardNs = w.now();
        }
    }
    w.capture(false);
    QUANTAP_NATIVE_EXPECT_EQ(captureHasSourceRange(w, oldFrom, oldEnd, kToneHz), 0);
    QUANTAP_NATIVE_EXPECT(heardNs != 0);
    const double recoveryMs = heardNs != 0 ? static_cast<double>(heardNs - stepNs) * 1e-6 : -1.0;
    const double limitMs = static_cast<double>(lead) * 1e3 / k441 + 75.0;
    std::fprintf(stderr, "playback-sim same-format track switch: new audio %.0f ms (limit %.0f ms)\n", recoveryMs,
                 limitMs);
    QUANTAP_NATIVE_EXPECT(heardNs - stepNs <= static_cast<uint64_t>(1e9 * static_cast<double>(lead) / k441) + 75 * kMs);
    expectLiveAt(w, k441);
}

void testStopStartDropsOldPosition() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.tapFrames = 512;
    World w(cfg);
    playUntilLive(w);
    const uint64_t stopAt = w.sourceFrames();
    const uint64_t lead = playLeadFrames(k441);
    const uint64_t oldFrom = stopAt > lead ? stopAt - lead : 0;
    QUANTAP_NATIVE_EXPECT(stopAt > oldFrom + static_cast<uint64_t>(kMatch));
    w.act("stop", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStop;
        quantap::sourcesink::slotLoopState(&s).sub = quantap::sourcesink::JobSub::kInit;
        quantap::sourcesink::stopStep(&s);
    });
    w.runUntil(w.now() + 500 * kMs, [&w] {
        if (quantap::sourcesink::slotLoopState(&w.slot()).job == quantap::sourcesink::Job::kStop) {
            quantap::sourcesink::stopStep(&w.slot());
        }
        return quantap::sourcesink::slotLoopState(&w.slot()).job != quantap::sourcesink::Job::kStop;
    });
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::slotLoopState(&w.slot()).job != quantap::sourcesink::Job::kStop);
    QUANTAP_NATIVE_EXPECT_EQ(spt::ringAvail(w.slot().hal.egressRing), size_t{0});
    w.silence().tapStalled = true;
    w.runUntil(w.now() + kMusicMoveNs);
    w.silence().tapStalled = false;
    const uint64_t startAt = w.sourceFrames();
    QUANTAP_NATIVE_EXPECT(startAt >= stopAt + lead);
    // New tone prevents 997 Hz aliasing with old 44100-sample period.
    w.setToneHz(kNewToneHz);
    const uint64_t stepNs = w.now();
    w.act("start", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStart;
        quantap::sourcesink::slotLoopState(&s).playing = 1;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halOpenDAC(&s), 0);
        quantap::sourcesink::halListen(&s);
    });
    w.capture(true);
    uint64_t heardNs = 0;
    const uint64_t capNs = w.now() + 1000 * kMs;
    while (w.now() < capNs) {
        w.runUntil(w.now() + 25 * kMs, [&w] {
            quantap::sourcesink::halListen(&w.slot());
            return false;
        });
        if (heardNs == 0 && captureHasSourceRange(w, startAt, w.sourceFrames(), kNewToneHz) != 0) {
            heardNs = w.now();
        }
    }
    w.capture(false);
    QUANTAP_NATIVE_EXPECT_EQ(captureHasSourceRange(w, oldFrom, stopAt, kToneHz), 0);
    QUANTAP_NATIVE_EXPECT(heardNs != 0);
    const double recoveryMs = heardNs != 0 ? static_cast<double>(heardNs - stepNs) * 1e-6 : -1.0;
    const double limitMs = static_cast<double>(lead) * 1e3 / k441 + 75.0;
    std::fprintf(stderr, "playback-sim stop then start: new audio %.0f ms (limit %.0f ms)\n", recoveryMs, limitMs);
    QUANTAP_NATIVE_EXPECT(heardNs - stepNs <= static_cast<uint64_t>(1e9 * static_cast<double>(lead) / k441) + 75 * kMs);
    expectLiveAt(w, k441);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimSameFormatRestartTests) {
    testSameFormatTrackSwitchDropsOldTrack();
    testStopStartDropsOldPosition();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr int kL = 8;
constexpr uint64_t kPlayNs = 1500 * kMs;
constexpr double kSeekTTFABoundSec = 0.05;

void testSameRateSeekKeepsFillAndMovesPlayhead() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.startDSP = 1;
    cfg.multiplier = kL;
    cfg.tapFrames = 512;
    cfg.filterLength = quantap_dsp_sinc_tap_length_default();
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    const double egress = k441 * static_cast<double>(kL);
    listenUntilLive(w, egress, kPlayNs);
    w.runUntil(w.now() + 4000 * kMs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return w.probe().goodHalfPeriods() > 0;
    });
    QUANTAP_NATIVE_EXPECT(w.probe().goodHalfPeriods() > 0);
    if (w.slot().facts.lockedHz < quantap_pcm_min_rate()) w.slot().facts.lockedHz = k441;
    quantap::sourcesink::slotLoopState(&w.slot()).parkHz = w.slot().facts.lockedHz;
    quantap::sourcesink::slotArmOpeningFillAt(&w.slot(), w.slot().facts.lockedHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotKeepsOpeningFill(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(w.path()), 0);
    const uint64_t resets = dspDiag(w).resetRequests;
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 30.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    quantap::sourcesink::musicState(&w.slot()).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    quantap::sourcesink::musicState(&w.slot()).postLockClockArmed = 1;
    quantap::sourcesink::musicState(&w.slot()).postLockSeekTries = 1;
    quantap::sourcesink::musicState(&w.slot()).postLockSpliceStep = 0;
    quantap::sourcesink::musicState(&w.slot()).postLockRestartNs = 0;
    quantap::sourcesink::musicState(&w.slot()).postLockSeekNs = 0;
    w.slot().facts.cadenceMatches = 1;
    const int zeroBefore = quantap_sourcesink_test_play_from_zero_count();
    const int goodAtSeek = w.probe().goodHalfPeriods();
    const size_t idx = w.probe().actionCount();
    w.act("same-rate-seek", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::halRestartTrackFromZeroAfterHunt(&s);
    });
    QUANTAP_NATIVE_EXPECT_EQ(spt::accepting(w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dspDiag(w).ingestOn, 1);
    w.runUntil(w.now() + 50 * kMs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return false;
    });
    QUANTAP_NATIVE_EXPECT(w.probe().goodHalfPeriods() > goodAtSeek);
    QUANTAP_NATIVE_EXPECT_EQ(spt::accepting(w.slot()), 1);
    w.runUntil(w.now() + 1000 * kMs, [&w] {
        quantap::sourcesink::halRestartTrackFromZeroAfterHunt(&w.slot());
        quantap::sourcesink::halListen(&w.slot());
        return quantap::sourcesink::musicState(&w.slot()).playFromZeroCause == quantapPlayFromZeroCauseNone;
    });
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_from_zero_count() > zeroBefore);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_is_player_at_zero(
                              1, quantap_sourcesink_test_play_from_zero_position(), 0.25) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(w.path()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotKeepsOpeningFill(&w.slot()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dspDiag(w).resetRequests, resets);
    expectLiveAt(w, egress);
    w.runUntil(w.now() + 1000 * kMs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return false;
    });
    expectHealthy(w, "same-rate seek");
    expectTTFA(w, idx, kSeekTTFABoundSec, "same-rate seek");
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimSameRateSeekTests) {
    testSameRateSeekKeepsFillAndMovesPlayhead();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using namespace quantap::playback_sim;

constexpr uint64_t kTickNs = 16 * kMs;
constexpr uint64_t kNever = UINT64_MAX;

using Samples = std::vector<SilenceHooks::Sample>;

uint64_t tapPeriodNs(const Config& cfg) {
    return static_cast<uint64_t>(static_cast<double>(cfg.tapFrames) * 1e9 / cfg.mixHz) + 1;
}

uint64_t firstKind(const Samples& s, int kind, uint64_t fromNs) {
    for (const auto& x : s)
        if (x.t >= fromNs && x.v.kind == kind) return x.t;
    return kNever;
}

void expectOnly(const Samples& s, int kind, uint64_t fromNs, uint64_t toNs, const char* what,
                std::source_location where = std::source_location::current()) {
    int seen = 0;
    for (const auto& x : s) {
        if (x.t < fromNs || x.t > toNs) continue;
        seen += 1;
        if (x.v.kind != kind) {
            char msg[200];
            std::snprintf(msg, sizeof(msg), "%s: kind %d sub %d at t=%.3f ms, want %d", what, x.v.kind, x.v.sub,
                          static_cast<double>(x.t) * 1e-6, kind);
            quantap::native_test::expectFailed(where, msg);
            return;
        }
    }
    QUANTAP_NATIVE_EXPECT(seen > 0);
}

void expectNever(const Samples& s, int kind, const char* what,
                 std::source_location where = std::source_location::current()) {
    const uint64_t t = firstKind(s, kind, 0);
    if (t == kNever) return;
    char msg[160];
    std::snprintf(msg, sizeof(msg), "%s: kind %d at t=%.3f ms", what, kind, static_cast<double>(t) * 1e-6);
    quantap::native_test::expectFailed(where, msg);
}

void expectWithin(uint64_t t, uint64_t lo, uint64_t hi, const char* what,
                  std::source_location where = std::source_location::current()) {
    std::fprintf(stderr, "playback-sim %s at %.1f ms (window %.1f..%.1f)\n", what, static_cast<double>(t) * 1e-6,
                 static_cast<double>(lo) * 1e-6, static_cast<double>(hi) * 1e-6);
    if (t >= lo && t <= hi) return;
    quantap::native_test::expectFailed(where, what);
}

void expectStartClears(World& w, const Samples& s, uint64_t untilNs, const char* what) {
    const uint64_t clear = static_cast<uint64_t>(w.probe().ttfaSeconds(0) * 1e9) + 300 * kMs + kTickNs;
    for (const auto& x : s) {
        if (x.t > untilNs) break;
        const int want = x.t > clear ? quantapSilenceKindNone : x.v.kind == quantapSilenceKindSwitching ? x.v.kind
                                                                                                        : quantapSilenceKindNone;
        if (x.v.kind != want) {
            char msg[200];
            std::snprintf(msg, sizeof(msg), "%s: kind %d at t=%.3f ms during start", what, x.v.kind,
                          static_cast<double>(x.t) * 1e-6);
            quantap::native_test::expectFailed(std::source_location::current(), msg);
            return;
        }
    }
}

void testSteadyPlayIsNoneThenPaused() {
    Config cfg;
    World w(cfg);
    w.silence().trace(w.now(), kTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(3000 * kMs);
    expectStartClears(w, w.silence().samples, 3000 * kMs, "S3 steady");
    w.silence().musicRunning = false;
    w.runUntil(4000 * kMs);
    const Samples& s = w.silence().samples;
    const uint64_t paused = firstKind(s, quantapSilenceKindPaused, 3000 * kMs);
    expectWithin(paused, 3300 * kMs, 3300 * kMs + kTickNs, "S3 paused shows");
    expectOnly(s, quantapSilenceKindPaused, paused, 4000 * kMs, "S3 paused holds");
    QUANTAP_NATIVE_EXPECT_EQ(s.back().v.card, quantapSilenceCardSource);
    w.silence().musicRunning = true;
    w.runUntil(5000 * kMs);
    expectOnly(w.silence().samples, quantapSilenceKindNone, 4000 * kMs + 1, 5000 * kMs, "S3 play resumes");
}

void testTapStallIsNoInput() {
    Config cfg;
    World w(cfg);
    w.silence().trace(w.now(), kTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    const uint64_t stall = 1500 * kMs;
    w.runUntil(stall);
    w.silence().tapStalled = true;
    w.runUntil(3500 * kMs);
    const Samples& s = w.silence().samples;
    expectStartClears(w, s, stall, "S4 before stall");
    const uint64_t b = firstKind(s, quantapSilenceKindNoInput, stall);
    expectWithin(b, stall + 1000 * kMs, stall + tapPeriodNs(cfg) + kTickNs + 1000 * kMs + kTickNs, "S4 no input shows");
    expectOnly(s, quantapSilenceKindNone, stall + 1, b - 1, "S4 debounce");
    expectOnly(s, quantapSilenceKindNoInput, b, 3500 * kMs, "S4 no input holds");
    QUANTAP_NATIVE_EXPECT_EQ(s.back().v.card, quantapSilenceCardSource);
    QUANTAP_NATIVE_EXPECT_EQ(s.back().v.tone, quantapSilenceToneOrange);
    const uint64_t resume = 3500 * kMs;
    w.act("tap resume", [&w](Slot&) { w.silence().tapStalled = false; });
    w.runUntil(5500 * kMs);
    // DAC re-primes first, so no-input holds until first audio + 300 ms exit.
    const double reprime = w.probe().ttfaSeconds(1);
    const uint64_t clear = firstKind(w.silence().samples, quantapSilenceKindNone, resume);
    QUANTAP_NATIVE_EXPECT(reprime > 0);
    std::fprintf(stderr, "playback-sim S4 resume: first audio after %.1f ms\n", reprime * 1e3);
    expectWithin(clear, resume + 300 * kMs, resume + static_cast<uint64_t>(reprime * 1e9) + kTickNs + 300 * kMs + kTickNs,
                 "S4 clears");
    expectOnly(w.silence().samples, quantapSilenceKindNoInput, b, clear - 1, "S4 holds until sound");
    expectOnly(w.silence().samples, quantapSilenceKindNone, clear, 5500 * kMs, "S4 after resume");
    expectNever(w.silence().samples, quantapSilenceKindLost, "S4");
}

void testZerosAreDigitalSilence() {
    Config cfg;
    World w(cfg);
    w.silence().trace(w.now(), kTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    const uint64_t zeros = 1500 * kMs;
    w.runUntil(zeros);
    w.silence().sourceZero = true;
    const uint64_t tone = zeros + 3000 * kMs;
    w.runUntil(tone);
    w.silence().sourceZero = false;
    w.runUntil(tone + 1500 * kMs);
    const Samples& s = w.silence().samples;
    expectStartClears(w, s, zeros, "S5 before zeros");
    const uint64_t a2 = firstKind(s, quantapSilenceKindZeros, zeros);
    expectWithin(a2, zeros + 2000 * kMs - tapPeriodNs(cfg), zeros + 2000 * kMs + kTickNs, "S5 zeros shows");
    expectOnly(s, quantapSilenceKindNone, zeros + 1, a2 - 1, "S5 short zeros");
    expectOnly(s, quantapSilenceKindZeros, a2, tone, "S5 zeros holds");
    expectOnly(s, quantapSilenceKindNone, tone + tapPeriodNs(cfg), tone + 1500 * kMs, "S5 tone resumes");
    expectNever(s, quantapSilenceKindNoInput, "S5");
    expectNever(s, quantapSilenceKindLost, "S5");
}

void runLostAfterSettle(void (*breakIt)(World&), int sub, int card, int skip, const char* what) {
    Config cfg;
    cfg.mixHz = 88200.0;
    cfg.multiplier = 8;
    cfg.startDSP = 1;
    World w(cfg);
    w.silence().trace(w.now(), kTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    expectHeadroom(w, "S7 start 705.6k");
    auto* dspIn = static_cast<const QuantapPCMRing*>(w.slot().hal.ingressRing);
    breakIt(w);
    w.runUntil(4000 * kMs);
    QuantapTapPathIOHealth io0{};
    quantap_tap_path_copy_io_health(w.path(), &io0);
    const uint64_t in0 = quantap_pcm_ring_total_written(dspIn);
    w.runUntil(5000 * kMs);
    QuantapTapPathIOHealth io1{};
    quantap_tap_path_copy_io_health(w.path(), &io1);
    QUANTAP_NATIVE_EXPECT(io1.callbacks > io0.callbacks);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_total_written(dspIn), in0);
    const Samples& s = w.silence().samples;
    const uint64_t cap = 2000 * kMs;
    expectOnly(s, quantapSilenceKindSwitching, quantap_silence_enter_ns(quantapSilenceKindSwitching) + kTickNs,
               cap - 1, what);
    const uint64_t c = firstKind(s, quantapSilenceKindLost, cap);
    expectWithin(c, cap + 1000 * kMs, cap + 1000 * kMs + kTickNs, what);
    expectOnly(s, quantapSilenceKindLost, c, 5000 * kMs, what);
    expectNever(s, quantapSilenceKindNoInput, what);
    const QuantapSilenceVerdict v = s.back().v;
    QUANTAP_NATIVE_EXPECT_EQ(v.sub, sub);
    QUANTAP_NATIVE_EXPECT_EQ(v.card, card);
    QUANTAP_NATIVE_EXPECT_EQ(v.skip, skip);
    QUANTAP_NATIVE_EXPECT_EQ(v.tone, quantapSilenceToneOrange);
}

void testUnbrokenPlayFeedsDSPInput() {
    Config cfg;
    cfg.mixHz = 88200.0;
    cfg.multiplier = 8;
    cfg.startDSP = 1;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    auto* dspIn = static_cast<const QuantapPCMRing*>(w.slot().hal.ingressRing);
    w.runUntil(4000 * kMs);
    const uint64_t in0 = quantap_pcm_ring_total_written(dspIn);
    w.runUntil(5000 * kMs);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_total_written(dspIn) > in0);
}

void testIngestOffSourceDroppedAfterSettle() {
    runLostAfterSettle([](World& w) { SilenceHooks::breakIngest(w.path()); }, quantapSilenceSubSource,
                       quantapSilenceCardSource, 1, "S7 ingest off");
}

void testDivertedIngressStarvesDSPAfterSettle() {
    runLostAfterSettle([](World& w) { w.silence().divertIngress(w.path()); }, quantapSilenceSubDSPNoInput,
                       quantapSilenceCardDSP, 0, "S7 DSP starved");
}

} // namespace

QUANTAP_NATIVE_TEST_SELF_SHARDED(PlaybackSimSilenceTests) {
    const int start = quantap::native_test::failureCount();
    void (*const cases[])() = {
        &testSteadyPlayIsNoneThenPaused,
        &testTapStallIsNoInput,
        &testZerosAreDigitalSilence,
        &testUnbrokenPlayFeedsDSPInput,
        &testIngestOffSourceDroppedAfterSettle,
        &testDivertedIngressStarvesDSPAfterSettle,
    };
    for (auto fn : cases) {
        if (quantap::native_test::claimSelfShardCase()) {
            fn();
        }
    }
    return quantap::native_test::failureCount() - start;
}

} // namespace sub_3
