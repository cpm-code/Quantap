#pragma once

#include "NativeTestAssert.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "PCMRingBridge.h"
#include "PlaybackSimProbe.hpp"
#include "PlaybackSimWorld.hpp"
#include "DSPBlockX.h"
#include "LivePipelineBridge.h"

#include <cstdio>
#include <source_location>
#include <vector>

namespace quantap::playback_sim {

inline void expectClean(World& w, const Violation& v, const char* scenario,
                        std::source_location where = std::source_location::current()) {
    if (!v.hit) return;
    char msg[320];
    std::snprintf(msg, sizeof(msg), "%s: %s at t=%.3f ms", scenario, v.what.c_str(), static_cast<double>(v.tNs) * 1e-6);
    quantap::native_test::expectFailed(where, msg);
    w.probe().dumpTail(stderr);
}

inline void expectHealthy(World& w, const char* scenario) {
    expectClean(w, w.probe().offPitch(), scenario);
    expectClean(w, w.probe().silence(), scenario);
    expectClean(w, w.rateSplit(), scenario);
    QUANTAP_NATIVE_EXPECT_EQ(w.barrierTimeouts(), 0);
}

constexpr double kHeadroomSlack = 2.0;

/// Compare the last DSP block's measured work to twice the ingress budget.
/// Skip when DSP is off or no block has run yet.
inline void expectHeadroom(World& w, const char* scenario) {
    const Slot& s = w.slot();
    if (s.settings.dspOn == 0 || s.hal.dspRun == nullptr) return;
    QuantapDSPChrome chrome{};
    quantap_dsp_run_copy_display(s.hal.dspRun, &chrome);
    const double used = static_cast<double>(chrome.widenNs + chrome.peqNs + chrome.renderNs + chrome.limitNs +
                                            chrome.packNs);
    if (used <= 0.0) return;
    const int frames = s.dspKernel.blockFrames > 0 ? s.dspKernel.blockFrames : 512;
    const double tap = chrome.tapRate >= quantap_pcm_min_rate() ? chrome.tapRate : s.facts.lockedHz;
    const double budget = quantap_live_pipeline_block_budget_ns(tap, frames);
    const double ratio = budget > 0.0 ? used / budget : 1.0e9;
    std::fprintf(stderr,
                 "playback-sim headroom %s: used=%.0f ns budget=%.0f ns ratio=%.4f slack=%.0f tap=%.0f frames=%d\n",
                 scenario, used, budget, ratio, kHeadroomSlack, tap, frames);
    QUANTAP_NATIVE_EXPECT(used < budget * kHeadroomSlack);
}

inline void expectTTFA(World& w, size_t action, double boundSeconds, const char* scenario) {
    const double ttfa = w.probe().ttfaSeconds(action);
    std::fprintf(stderr, "playback-sim %s: action %zu first audio after %.1f ms\n", scenario, action, ttfa * 1e3);
    QUANTAP_NATIVE_EXPECT(ttfa > 0);
    QUANTAP_NATIVE_EXPECT(ttfa <= boundSeconds);
}

inline void expectBitPerfectUntil(World& w, uint64_t endNs) {
    constexpr uint64_t kCaptureNs = 100 * kMs;
    w.runUntil(endNs - kCaptureNs);
    w.capture(true);
    w.runUntil(endNs);
    w.capture(false);
    QUANTAP_NATIVE_EXPECT(w.bitPerfectFrames() > 0);
}

inline void expectLiveAt(World& w, double hz) {
    quantap::sourcesink::Slot& s = w.slot();
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&s).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.facts.gridPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT(w.maxHandoffPolls() < 80);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::session_path_test::accepting(s), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::halEgressRate(&s), hz);
    QUANTAP_NATIVE_EXPECT_EQ(s.hal.unitRunning, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lastClock(), hz);
}

inline void expectOneRateProgram(World& w, double hz) {
    const Counts d = w.sinceAction();
    QUANTAP_NATIVE_EXPECT_EQ(d.clocks, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d.programs, 1);
    QUANTAP_NATIVE_EXPECT(d.starts <= 1);
    QUANTAP_NATIVE_EXPECT_NEAR(w.lastClock(), hz);
}

constexpr uint64_t kSilenceTickNs = 16 * kMs;

struct Trace {
    bool on = false;
    uint64_t actionNs = 0;
    double ttfa = 0;
    std::vector<SilenceHooks::Sample> samples;
};

inline void expectOnlySwitching(const Trace& t, const char* scenario) {
    int switching = 0;
    uint64_t lastSwitch = 0;
    for (const auto& s : t.samples) {
        const bool allowed = s.v.kind == quantapSilenceKindNone || s.v.kind == quantapSilenceKindSwitching;
        if (!allowed) {
            char msg[200];
            std::snprintf(msg, sizeof(msg), "%s: silence kind %d sub %d at t=%.3f ms", scenario, s.v.kind, s.v.sub,
                          static_cast<double>(s.t) * 1e-6);
            quantap::native_test::expectFailed(std::source_location::current(), msg);
            return;
        }
        if (s.v.kind == quantapSilenceKindSwitching && s.t >= t.actionNs) {
            switching += 1;
            lastSwitch = s.t;
        }
    }
    const uint64_t clearBy = t.actionNs + static_cast<uint64_t>(t.ttfa * 1e9) + 300 * kMs + kSilenceTickNs;
    std::fprintf(stderr, "playback-sim %s: first audio +%.1f ms, switching %d ticks, last at +%.1f ms (clear by +%.1f ms)\n",
                 scenario, t.ttfa * 1e3, switching, switching > 0 ? static_cast<double>(lastSwitch - t.actionNs) * 1e-6 : 0.0,
                 static_cast<double>(clearBy - t.actionNs) * 1e-6);
    const bool longEnough = t.ttfa * 1e9 >= static_cast<double>(quantap_silence_enter_ns(quantapSilenceKindSwitching) + kSilenceTickNs);
    QUANTAP_NATIVE_EXPECT_EQ(switching > 0, longEnough);
    QUANTAP_NATIVE_EXPECT(lastSwitch <= clearBy);
    QUANTAP_NATIVE_EXPECT(!t.samples.empty());
    if (!t.samples.empty()) QUANTAP_NATIVE_EXPECT_EQ(t.samples.back().v.kind, quantapSilenceKindNone);
}

/// Expects None/Switching (or Paused until Switching enters after resume) clearing by first audio + exit.
inline void expectSwitchingThenNone(const std::vector<SilenceHooks::Sample>& samples, uint64_t checkNs, uint64_t actionNs,
                                    double ttfa, const char* scenario, bool resumed = false) {
    QUANTAP_NATIVE_EXPECT(ttfa > 0);
    QUANTAP_NATIVE_EXPECT(!samples.empty());
    const uint64_t clearBy = actionNs + static_cast<uint64_t>(std::max(ttfa, 0.0) * 1e9) + 300 * kMs + kSilenceTickNs;
    for (const auto& s : samples) {
        if (s.t < checkNs) continue;
        const bool held = s.v.kind == quantapSilenceKindSwitching || (resumed && s.v.kind == quantapSilenceKindPaused);
        const bool ok = s.v.kind == quantapSilenceKindNone || (held && s.t <= clearBy);
        if (!ok) {
            char msg[200];
            std::snprintf(msg, sizeof(msg), "%s: silence kind %d sub %d at t=%.3f ms (clear by %.3f ms)", scenario, s.v.kind,
                          s.v.sub, static_cast<double>(s.t) * 1e-6, static_cast<double>(clearBy) * 1e-6);
            quantap::native_test::expectFailed(std::source_location::current(), msg);
            return;
        }
    }
}

inline void keepTrace(World& w, Trace* trace) {
    if (trace == nullptr) return;
    trace->ttfa = w.probe().ttfaSeconds(1);
    trace->samples = w.silence().samples;
}

inline void ghostPack(World& w, const QuantapTapPathPlan& oldPlan, double mixHz) {
    const int frames = w.config().tapFrames;
    std::vector<float> left(frames), right(frames);
    for (int i = 0; i < frames; ++i) {
        left[i] = sourceSample(static_cast<uint64_t>(i), mixHz, mixHz);
        right[i] = -left[i];
    }
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    abl.list.mNumberBuffers = 2;
    const auto bytes = static_cast<UInt32>(frames * sizeof(float));
    abl.list.mBuffers[0] = {1, bytes, left.data()};
    abl.second = {1, bytes, right.data()};
    QuantapTapPathPlan plan = oldPlan;
    plan.cadenceWord = nullptr;
    quantap_tap_path_test_use_plan_once(&plan);
    // Save/restore cadence state so replaying a ghost buffer doesn't skew the cadence window.
    QuantapTapPath* path = w.path();
    const uint64_t cadenceHostNs = path->cadenceHostNs;
    const int cadenceFrames = path->cadenceFrames;
    const int cadenceCallbacks = path->cadenceCallbacks;
    quantapTapPathConsume(path, &abl.list);
    quantap_tap_path_wait_side(path);
    path->cadenceHostNs = cadenceHostNs;
    path->cadenceFrames = cadenceFrames;
    path->cadenceCallbacks = cadenceCallbacks;
}

inline void expectGhostRefused(World& w) {
    QUANTAP_NATIVE_EXPECT_EQ(w.path()->ioWriteSkip.load(std::memory_order_relaxed), quantapTapWriteSkipStaleGen);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.egressRing)) > 0);
}

inline QuantapDSPRunPipelineDiag dspDiag(World& w) {
    QuantapDSPRunPipelineDiag d{};
    if (auto* run = static_cast<QuantapDSPRun*>(w.slot().hal.dspRun)) {
        quantap_dsp_run_pipeline_diag(run, &d);
    }
    return d;
}

inline void listenUntilLive(World& w, double egress, uint64_t boundNs) {
    w.runUntil(w.now() + boundNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return dspDiag(w).blocks > 0 && quantap::sourcesink::session_path_test::accepting(w.slot()) != 0 &&
               quantap::sourcesink::session_path_test::ringAvail(w.slot().hal.egressRing) > 0;
    });
    expectLiveAt(w, egress);
}

inline void coldStart(World& w, uint64_t steadyNs = 1000 * kMs) {
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    w.runUntil(3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    w.runUntil(w.now() + steadyNs);
}

} // namespace quantap::playback_sim
