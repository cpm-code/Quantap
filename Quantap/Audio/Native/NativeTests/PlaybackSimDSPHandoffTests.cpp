#include "NativeTestAssert.hpp"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"
#include "MixPlaybackBridge.h"
#include "SourceToSinkInternal.hpp"
#include "PipeReadyHandoffSession.h"
#include "SessionExecutionPlayPath.h"
#include "DSPKernelBridge.h"
#include "SourceToSinkClockTest.h"
#include <cstdio>
#include "PlaybackSimFirstPlaySupport.hpp"
#include <chrono>

namespace sub_0 {
namespace {

using namespace quantap::playback_sim;
using quantap::sourcesink::Slot;

constexpr double k96 = 96000.0;
constexpr double k768 = 768000.0;
constexpr int kL = 8;
constexpr uint64_t kSteadyNs = 300 * kMs;
constexpr uint64_t kAfterNs = 1500 * kMs;
constexpr uint64_t kAssembleNs = 200 * kMs;
constexpr uint64_t kOffTailNs = 50 * kMs;
constexpr double kTTFABoundSeconds = 0.5;

uint64_t runDSPOnMidPlay(int tapFrames, Trace* trace = nullptr) {
    Config cfg;
    cfg.mixHz = k96;
    cfg.multiplier = kL;
    cfg.startDSP = 0;
    cfg.tapFrames = tapFrames;
    World w(cfg);
    if (trace != nullptr) w.silence().trace(w.now(), kSilenceTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    expectBitPerfectUntil(w, kSteadyNs);
    expectLiveAt(w, k96);
    expectTTFA(w, 0, kTTFABoundSeconds, "S1 start");
    size_t staleEgress = 0;
    if (trace != nullptr) trace->actionNs = w.now();
    w.act(
        "dsp-on",
        [](Slot& s) {
            s.settings.dspOn = 1;
            s.settings.multiplier = kL;
            quantap::sourcesink::halConfigureDSP(&s);
        },
        quantap::sourcesink::kConfigureOnAssembled, kAssembleNs);
    QUANTAP_NATIVE_EXPECT(w.hookFired());
    staleEgress = w.hookEgressBytes();
    QUANTAP_NATIVE_EXPECT(staleEgress > 0);
    int sawHandoff = 0;
    w.runUntil(w.now() + kAfterNs, [&w, &sawHandoff] {
        if (quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0) {
            QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhaseHandingOff);
            sawHandoff = 1;
        }
        return false;
    });
    QUANTAP_NATIVE_EXPECT(sawHandoff != 0);
    expectHealthy(w, "S1 dsp-on 96k->768k");
    expectTTFA(w, 1, kTTFABoundSeconds, "S1 dsp-on");
    expectLiveAt(w, k768);
    expectOneRateProgram(w, k768);
    expectHeadroom(w, "S1 dsp-on 96k->768k");
    keepTrace(w, trace);
    return w.probe().digest();
}

uint64_t runDSPOffMidPlay(int tapFrames, Trace* trace = nullptr) {
    Config cfg;
    cfg.mixHz = k96;
    cfg.multiplier = kL;
    cfg.startDSP = 1;
    cfg.tapFrames = tapFrames;
    World w(cfg);
    if (trace != nullptr) w.silence().trace(w.now(), kSilenceTickNs);
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(kSteadyNs);
    expectLiveAt(w, k768);
    expectHeadroom(w, "S2 start 768k");
    expectTTFA(w, 0, kTTFABoundSeconds, "S2 start");
    if (trace != nullptr) trace->actionNs = w.now();
    w.act(
        "dsp-off",
        [](Slot& s) {
            s.settings.dspOn = 0;
            quantap::sourcesink::halConfigureDSP(&s);
        },
        quantap::sourcesink::kConfigureOffWiped, kOffTailNs);
    QUANTAP_NATIVE_EXPECT(w.hookFired());
    QUANTAP_NATIVE_EXPECT(w.hookIngressBytes() > 0);
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0);
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhaseHandingOff);
    expectBitPerfectUntil(w, w.now() + kAfterNs);
    expectHealthy(w, "S2 dsp-off 768k->96k");
    expectTTFA(w, 1, kTTFABoundSeconds, "S2 dsp-off");
    expectLiveAt(w, k96);
    expectOneRateProgram(w, k96);
    keepTrace(w, trace);
    return w.probe().digest();
}

void testSilenceBridgeReplaysDSPSwitches() {
    for (int frames : {512, 2048}) {
        if (!quantap::native_test::claimSelfShardCase()) continue;
        Trace on;
        const uint64_t onDigest = runDSPOnMidPlay(frames, &on);
        QUANTAP_NATIVE_EXPECT_EQ(onDigest, runDSPOnMidPlay(frames));
        expectOnlySwitching(on, frames == 512 ? "S6 S1 tap=512" : "S6 S1 tap=2048");
        Trace off;
        const uint64_t offDigest = runDSPOffMidPlay(frames, &off);
        QUANTAP_NATIVE_EXPECT_EQ(offDigest, runDSPOffMidPlay(frames));
        expectOnlySwitching(off, frames == 512 ? "S6 S2 tap=512" : "S6 S2 tap=2048");
    }
}

void testDSPOnMidPlayNoStaleAudio() {
    for (int frames : {512, 2048}) {
        if (!quantap::native_test::claimSelfShardCase()) continue;
        const uint64_t a = runDSPOnMidPlay(frames);
        const uint64_t b = runDSPOnMidPlay(frames);
        std::fprintf(stderr, "playback-sim S1 tap=%d digest=%016llx\n", frames, static_cast<unsigned long long>(a));
        QUANTAP_NATIVE_EXPECT_EQ(a, b);
    }
}

void testDSPOffMidPlayNoStaleAudio() {
    for (int frames : {512, 2048}) {
        if (!quantap::native_test::claimSelfShardCase()) continue;
        const uint64_t a = runDSPOffMidPlay(frames);
        const uint64_t b = runDSPOffMidPlay(frames);
        std::fprintf(stderr, "playback-sim S2 tap=%d digest=%016llx\n", frames, static_cast<unsigned long long>(b));
        QUANTAP_NATIVE_EXPECT_EQ(a, b);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_SELF_SHARDED(PlaybackSimDSPHandoffTests) {
    const int start = quantap::native_test::failureCount();
    testDSPOnMidPlayNoStaleAudio();
    testDSPOffMidPlayNoStaleAudio();
    testSilenceBridgeReplaysDSPSwitches();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::playback_sim;
using quantap::sourcesink::Slot;
namespace spt = quantap::sourcesink::session_path_test;

// Live AudioObjectIDs reuse small IDs (78 is VoiceOver AX Speech on test Mac).
constexpr uint32_t kOtherDAC = 65536;
constexpr uint64_t kPlayNs = 1500 * kMs;
constexpr uint64_t kPeakNs = 200 * kMs;
constexpr float kVolume = 0.25f;

void setSoftwareVolume(World& w, float gain) {
    w.act("volume", [gain](Slot& s) {
        QuantapDACVolumeRequest req{};
        req.mode = quantapDACVolumeSoftware;
        req.pcmGain = gain;
        req.scalar = gain;
        (void)quantap_control_dac_set_volume(s.control, &req);
    });
    w.runUntil(w.now() + 100 * kMs);
}

double peakOver(World& w, uint64_t ns) {
    w.capture(true);
    w.runUntil(w.now() + ns);
    w.capture(false);
    return w.capturedPeak();
}

void expectLevel(double peak, float gain, const char* what) {
    std::fprintf(stderr, "playback-sim device %s: peak %.4f (tone at volume %.4f)\n", what, peak, kToneAmp * gain);
    QUANTAP_NATIVE_EXPECT(peak > kToneAmp * gain * 0.9);
    QUANTAP_NATIVE_EXPECT(peak < kToneAmp * gain * 1.05);
}

void setUSBVolume(World& w) {
    w.act("usb-volume", [](Slot& s) {
        QuantapDACVolumeRequest req{};
        req.mode = quantapDACVolumeHardware;
        req.pcmGain = 1.f;
        req.scalar = 0.5f;
        req.rangeLoDb = -60.f;
        req.rangeHiDb = 0.f;
        req.stages = 1;
        (void)quantap_control_dac_set_volume(s.control, &req);
    });
    w.runUntil(w.now() + 100 * kMs);
}

float playAtVolume(World& w, bool usb = false) {
    if (usb) {
        setUSBVolume(w);
    } else {
        setSoftwareVolume(w, kVolume);
    }
    const float gain = usb ? 1.f : kVolume;
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(kPlayNs);
    expectLevel(peakOver(w, kPeakNs), gain, "before");
    return gain;
}

void holdForSwitch(World& w, const char* label) {
    w.act(label, [](Slot& s) { (void)quantap_control_dac_enter_silent_frames(s.control, quantap_mix_hunt_fade_out_frames()); });
    w.runUntil(w.now() + 100 * kMs);
    QUANTAP_NATIVE_EXPECT(peakOver(w, kPeakNs) == 0.0);
}

// Mode switch from USB skips PCM level while control holds.
void restartOn(World& w, uint32_t device, const char* what, float gain = kVolume) {
    w.act("stop", [](Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStop;
        quantap::sourcesink::slotLoopState(&s).sub = quantap::sourcesink::JobSub::kInit;
        quantap::sourcesink::stopStep(&s);
    });
    w.runUntil(w.now() + 100 * kMs);
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::slotLoopState(&w.slot()).job != quantap::sourcesink::Job::kStop);
    w.capture(true);
    w.act("start", [device](Slot& s) {
        s.settings.outputDevice = device;
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStart;
        quantap::sourcesink::slotLoopState(&s).playing = 1;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halOpenDAC(&s), 0);
        quantap::sourcesink::halListen(&s);
    });
    w.runUntil(w.now() + kPlayNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return spt::accepting(w.slot()) == 1 && spt::ringAvail(w.slot().hal.egressRing) > 0;
    });
    w.runUntil(w.now() + kPeakNs);
    w.capture(false);
    const Slot& s = w.slot();
    QUANTAP_NATIVE_EXPECT_EQ(s.hal.output, device);
    QUANTAP_NATIVE_EXPECT_EQ(s.hal.unitRunning, 1);
    QUANTAP_NATIVE_EXPECT_EQ(spt::accepting(w.slot()), 1);
    expectLevel(w.capturedPeak(), gain, what);
    setSoftwareVolume(w, 2 * kVolume);
    expectLevel(peakOver(w, kPeakNs), 2 * kVolume, "volume after");
}

void runUnplugThenReplug(bool usb, int dsp = 0) {
    Config cfg;
    cfg.startDSP = dsp;
    if (dsp != 0) {
        cfg.multiplier = 8;
    }
    World w(cfg);
    const float gain = playAtVolume(w, usb);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(1, 0, 1, 0, 0), quantapHALMonitorRefreshUnplug);
    holdForSwitch(w, "unplug");
    w.setDACGone(true);
    w.runUntil(w.now() + 1000 * kMs);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(w.slot().control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget == 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(1, 1, 1, 0, 1), quantapHALMonitorRefreshReplug);
    w.setDACGone(false);
    holdForSwitch(w, "replug");
    restartOn(w, spt::kOut, "replug", gain);
}

void runOtherDACAppears(bool usb, int dsp = 0) {
    Config cfg;
    cfg.startDSP = dsp;
    if (dsp != 0) {
        cfg.multiplier = 8;
    }
    World w(cfg);
    const float gain = playAtVolume(w, usb);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(0, 0, 1, 1, 1), quantapHALMonitorRefreshPreferredAppear);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(spt::kOut, kOtherDAC), 1);
    holdForSwitch(w, "other-dac");
    restartOn(w, kOtherDAC, "other DAC", gain);
}

void testUnplugHoldsThenReplugRecovers() {
    runUnplugThenReplug(false);
    runUnplugThenReplug(true);
    runUnplugThenReplug(false, 1);
}

void testOtherDACAppearsRetargets() {
    runOtherDACAppears(false);
    runOtherDACAppears(true);
    runOtherDACAppears(false, 1);
}

void testUSBStopStartThenSoftwareSwitch() {
    World w(Config{});
    const float gain = playAtVolume(w, true);
    restartOn(w, spt::kOut, "usb stop-start", gain);
}

// Software switch after a bypassed reopen must still land at slider level.
template <typename Reopen>
void runReopenThenSoftwareSwitch(const char* what, Reopen reopen) {
    World w(Config{});
    (void)playAtVolume(w, true);
    holdForSwitch(w, what);
    w.act(what, reopen);
    w.runUntil(w.now() + 300 * kMs);
    expectLevel(peakOver(w, kPeakNs), 1.f, what);
    setSoftwareVolume(w, kVolume);
    expectLevel(peakOver(w, kPeakNs), kVolume, "software after reopen");
}

void testHuntReopenThenSoftwareSwitch() {
    runReopenThenSoftwareSwitch("hunt reopen", [](Slot& s) {
        quantap_dac_deadline_snap_gain(s.hal.deadline, quantap::sourcesink::halVolumeGain(&s));
        quantap::sourcesink::halReopenEgress(&s);
    });
}

void testPipeReadyRestoreThenSoftwareSwitch() {
    runReopenThenSoftwareSwitch("pipe-ready restore", [](Slot& s) {
        QuantapSessionExecutionPlayBindings path{};
        path.deadline = s.hal.deadline;
        quantap_play_path_publish(&path);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_finish_restore(0), 1);
        quantap_play_path_publish(nullptr);
    });
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimDeviceLossTests) {
    testUnplugHoldsThenReplugRecovers();
    testOtherDACAppearsRetargets();
    testUSBStopStartThenSoftwareSwitch();
    testHuntReopenThenSoftwareSwitch();
    testPipeReadyRestoreThenSoftwareSwitch();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k441 = kPCMRate44100;
constexpr double k48 = kPCMRate48000;
constexpr double kEgress441 = 705600.0;
constexpr double kEgress48 = 768000.0;
// DAC open after remaining group delay (112 ms measured; 150 ms fails wiped fill).
constexpr double kDACOpenSec = 0.15;

void testConfirmedDifferentRateSkipKeepsNewRateFill() {
    Config cfg;
    cfg.mixHz = k441;
    cfg.fileHz = k441;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.startDSP = 1;
    cfg.multiplier = 16;
    cfg.tapFrames = 512;
    cfg.filterLength = quantap_dsp_sinc_tap_length_default();
    World w(cfg);
    w.silence().trace(0, kSilenceTickNs);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 4.2, 1);
    coldStart(w);
    expectLiveAt(w, kEgress441);

    const int clocksAtKick = quantap_sourcesink_test_clock_count();
    const uint64_t kickAt = w.now();
    w.setFileHz(k48);
    w.act("skip-48", [](quantap::sourcesink::Slot& s) {
        quantap::sourcesink::halMusicPlayKickApply(&s, k48);
    });
    QUANTAP_NATIVE_EXPECT_EQ(spt::accepting(w.slot()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).openingFillArmed, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::musicState(&w.slot()).openingFillHz, k48);
    QUANTAP_NATIVE_EXPECT(w.slot().facts.lockedHz < quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.gridPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocksAtKick);

    w.runUntil(w.now() + 4000 * kMs, [&w] {
        return w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), k48) != 0;
    });
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    const uint64_t lockAt = w.now();
    const double huntSec = static_cast<double>(lockAt - kickAt) * 1e-9;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).openingFillArmed, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::musicState(&w.slot()).openingFillHz, k48);
    QUANTAP_NATIVE_EXPECT_EQ(spt::accepting(w.slot()), 0);
    std::fprintf(stderr, "playback-sim different-rate skip: hunt=%.1f ms fillHz=%.0f\n", huntSec * 1e3,
                 quantap::sourcesink::musicState(&w.slot()).openingFillHz);

    const size_t lockIdx = w.probe().actionCount();
    w.act("48 lock", [](quantap::sourcesink::Slot&) {});
    w.runUntil(w.now() + 2500 * kMs);
    expectLiveAt(w, kEgress48);
    expectHealthy(w, "different-rate skip");
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&w.slot()).openingFillArmed, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::musicState(&w.slot()).openingFillHz, k48);
    // Mute from lock is remaining 1M-tap delay + DAC open; from skip it is full delay + open.
    const double groupDelaySec =
        static_cast<double>(quantap_dsp_sinc_tap_length_default() - 1) / (2.0 * kEgress48);
    const double lockBound = (groupDelaySec > huntSec ? groupDelaySec - huntSec : 0.0) + kDACOpenSec;
    const double kickBound = (huntSec > groupDelaySec ? huntSec : groupDelaySec) + kDACOpenSec;
    expectTTFA(w, lockIdx, lockBound, "different-rate skip lock");
    // Probe stamps newest action, so skip TTFA is hunt + lock wait.
    const double kickTTFA = huntSec + w.probe().ttfaSeconds(lockIdx);
    std::fprintf(stderr, "playback-sim different-rate skip: first audio %.1f ms after kick, hunt=%.1f ms\n",
                 kickTTFA * 1e3, huntSec * 1e3);
    QUANTAP_NATIVE_EXPECT(kickTTFA > 0);
    QUANTAP_NATIVE_EXPECT(kickTTFA <= kickBound);
    const auto rates = spt::clockRates();
    for (size_t i = static_cast<size_t>(clocksAtKick); i < rates.size(); ++i) {
        QUANTAP_NATIVE_EXPECT(quantap_hal_rate_matches(rates[i], kEgress441) == 0);
    }
    // L=16 output is interpolated, so expectHealthy and clock log check leaks.
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimDifferentRateSkipTests) {
    testConfirmedDifferentRateSkipKeepsNewRateFill();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using namespace quantap::playback_sim;

constexpr double kRates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};

constexpr Scenario kScenarios[] = {
    {"cold first play", Step::kNone, 0, 0},
    {"music paused then resumed", Step::kPause, kAfterFirstAudio, 0},
    {"re-hunt 300 ms after lock", Step::kRehunt, 300 * kMs, 1},
    {"re-hunt 20 ms after lock", Step::kRehunt, 20 * kMs, 1},
    {"play from zero", Step::kNone, 0, 1},
    {"double configure 19 ms apart", Step::kDoubleConfigure, 0, 0},
    {"re-hunt via another rate", Step::kRehuntVia, 300 * kMs, 1},
    {"same-format restart in steady play", Step::kRestartGhost, 1000 * kMs, 0},
    {"same-format restart at first audio", Step::kRestartGhost, kAfterFirstAudio, 0},
    {"second lock + DSP reset requests", Step::kRehunt, 20 * kMs, 1, kDrainResets},
    {"second lock + ingest-off pass", Step::kRehunt, 20 * kMs, 1, kDrainIngestOff},
    {"second lock + double configure", Step::kRehunt, 20 * kMs, 1, kDrainConfigure},
    {"second lock + resets + ingest-off", Step::kRehunt, 20 * kMs, 1, kDrainResets | kDrainIngestOff},
};

} // namespace

QUANTAP_NATIVE_TEST_SELF_SHARDED(PlaybackSimFirstPlayTests) {
    const int start = quantap::native_test::failureCount();
    const auto t0 = std::chrono::steady_clock::now();
    int ran = 0;
    for (const Scenario& sc : kScenarios) {
        const auto ts = std::chrono::steady_clock::now();
        for (double hz : kRates) {
            for (int bits : {16, 24}) {
                for (int dspOn : {1, 0}) {
                    if ((sc.step == Step::kDoubleConfigure || sc.drain != 0) && dspOn == 0) continue;
                    if (!quantap::native_test::claimSelfShardCase()) continue;
                    Case c{&sc, hz, dspOn, bits, {}};
                    std::snprintf(c.tuple, sizeof(c.tuple), "%s | src %.1f kHz/%d-bit | %s | DAC %.1f kHz", sc.name,
                                  hz * 1e-3, bits, dspOn != 0 ? "DSP on" : "bit-perfect", dacHz(hz, dspOn) * 1e-3);
                    const int before = quantap::native_test::failureCount();
                    runFirstPlayCase(c);
                    ++ran;
                    if (quantap::native_test::failureCount() != before) {
                        std::fprintf(stderr, "playback-sim first play FAILED: %s\n", c.tuple);
                    }
                }
            }
        }
        std::fprintf(stderr, "playback-sim first play: [%s] %.1f s\n", sc.name,
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - ts).count());
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::fprintf(stderr, "playback-sim first play: %d cases in %.1f s\n", ran, secs);
    return quantap::native_test::failureCount() - start;
}

} // namespace sub_3
