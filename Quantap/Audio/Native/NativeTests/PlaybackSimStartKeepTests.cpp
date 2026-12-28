#include "NativeTestAssert.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkClockTest.h"
#include "PlaybackSimExpect.hpp"
#include "PlaybackSimWorld.hpp"

#include "DSPBlockX.h"

namespace sub_PlaybackSimGhostPackTests {

namespace {

using namespace quantap::playback_sim;
using quantap::sourcesink::Slot;

constexpr double k96 = 96000.0;
constexpr double k192 = 192000.0;
constexpr uint64_t kSteadyNs = 300 * kMs;
constexpr uint64_t kAfterNs = 1500 * kMs;

void testS8aGhostPackAfterDSPOn() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.multiplier = 8;
    cfg.startDSP = 0;
    cfg.tapFrames = 512;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(kSteadyNs);
    expectLiveAt(w, k96);
    const QuantapTapPathPlan oldPlan = w.path()->plan.writerView();
    w.act("dsp-on", [](Slot& s) {
        s.settings.dspOn = 1;
        s.settings.multiplier = 8;
        quantap::sourcesink::halConfigureDSP(&s);
    });
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0);
    w.runUntil(w.now() + 1000 * kMs, [&w] { return quantap::sourcesink::musicState(&w.slot()).liveRateHandoff == 0; });
    ghostPack(w, oldPlan, k96);
    expectGhostRefused(w);
    w.runUntil(w.now() + kAfterNs);
    expectHealthy(w, "S8a ghost pack after dsp-on");
    expectLiveAt(w, 768000.0);
}

void testS8bGhostPackAfterHop() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.fileHz = k96;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    w.runUntil(3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    w.runUntil(w.now() + 1000 * kMs);
    expectLiveAt(w, k96);
    const QuantapTapPathPlan oldPlan = w.path()->plan.writerView();
    w.setFileHz(k192);
    w.act("hop", [](Slot& s) { quantap::sourcesink::halHuntStepTo(&s, k192, 0); });
    w.runUntil(w.now() + 3000 * kMs, [&w] { return quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0; });
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::musicState(&w.slot()).liveRateHandoff != 0);
    ghostPack(w, oldPlan, k96);
    expectGhostRefused(w);
    w.runUntil(w.now() + 3000 * kMs, [&w] { return w.huntLocked() && quantap_hal_rate_matches(w.lockedHz(), k192) != 0; });
    w.runUntil(w.now() + kAfterNs);
    expectLiveAt(w, k192);
    expectHealthy(w, "S8b ghost pack after hop");
}

void testSteadyPlayRefusesNothing() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.multiplier = 8;
    cfg.startDSP = 1;
    cfg.tapFrames = 512;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    w.runUntil(kAfterNs);
    expectLiveAt(w, 768000.0);
    const uint64_t before = quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.egressRing)) +
                            quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.ingressRing));
    w.runUntil(w.now() + kAfterNs);
    const uint64_t after = quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.egressRing)) +
                           quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.ingressRing));
    QUANTAP_NATIVE_EXPECT_EQ(after, before);
    expectHealthy(w, "I-gen steady");
}

} // namespace

int runPlaybackSimGhostPackTests() {
    const int start = quantap::native_test::failureCount();
    testS8aGhostPackAfterDSPOn();
    testS8bGhostPackAfterHop();
    testSteadyPlayRefusesNothing();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PlaybackSimGhostPackTests

namespace {

using namespace quantap::playback_sim;
namespace spt = quantap::sourcesink::session_path_test;

constexpr double k96 = 96000.0;
constexpr int kL = 8;
constexpr uint64_t kPlayNs = 1500 * kMs;
constexpr uint64_t kStallNs = 1500 * kMs;

int gAssemble = 0;

void countAssemble(void*, int point) {
    if (point == quantap::sourcesink::kConfigureOnAssembled) {
        gAssemble += 1;
    }
}

void testIngestOnAfterKeepWipeIsNotTheBridgeThenKeepAURecovers() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.startDSP = 1;
    cfg.multiplier = kL;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    const double egress = k96 * static_cast<double>(kL);
    listenUntilLive(w, egress, kPlayNs);
    quantap_sourcesink_test_set_interleave(countAssemble, nullptr);
    gAssemble = 0;
    w.act("keep-wipe", [](Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStart;
        quantap::sourcesink::slotLoopState(&s).playing = 1;
        quantap::sourcesink::halCloseFeed(&s, "open", true);
        if (auto* run = s.hal.dspRun) {
            quantap_dsp_run_set_ingest(run, 1);
        }
        quantap::sourcesink::halListen(&s);
    });
    w.runUntil(w.now() + kStallNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return false;
    });
    QUANTAP_NATIVE_EXPECT_EQ(gAssemble, 0);
    w.act("keep-au", [](Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStart;
        quantap::sourcesink::slotLoopState(&s).playing = 1;
        quantap::sourcesink::halConfigureDSP(&s);
        quantap::sourcesink::halListen(&s);
    });
    QUANTAP_NATIVE_EXPECT(gAssemble > 0);
    w.runUntil(w.now() + kPlayNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return dspDiag(w).blocks > 0 && spt::ringAvail(w.slot().hal.egressRing) > 0;
    });
    QUANTAP_NATIVE_EXPECT(dspDiag(w).blocks > 0);
    QUANTAP_NATIVE_EXPECT(spt::ringAvail(w.slot().hal.egressRing) > 0);
}

void testStartKeepOpenThenListenFillsEgress() {
    Config cfg;
    cfg.mixHz = k96;
    cfg.startDSP = 1;
    cfg.multiplier = kL;
    World w(cfg);
    QUANTAP_NATIVE_EXPECT(w.start());
    const double egress = k96 * static_cast<double>(kL);
    listenUntilLive(w, egress, kPlayNs);
    const int clocks = quantap_sourcesink_test_clock_count();
    const uint64_t blocks = dspDiag(w).blocks;
    QUANTAP_NATIVE_EXPECT(blocks > 0);
    gAssemble = 0;
    quantap_sourcesink_test_set_interleave(countAssemble, nullptr);
    w.act("keep-open", [](Slot& s) {
        quantap::sourcesink::slotLoopState(&s).job = quantap::sourcesink::Job::kStart;
        quantap::sourcesink::slotLoopState(&s).playing = 1;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halOpenDAC(&s), 0);
    });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    QUANTAP_NATIVE_EXPECT_EQ(gAssemble, 0);
    w.runUntil(w.now() + kPlayNs, [&w] {
        quantap::sourcesink::halListen(&w.slot());
        return dspDiag(w).blocks > 0 && spt::accepting(w.slot()) != 0 &&
               spt::ringAvail(w.slot().hal.egressRing) > 0;
    });
    QUANTAP_NATIVE_EXPECT(dspDiag(w).blocks > 0);
    QUANTAP_NATIVE_EXPECT(spt::ringAvail(w.slot().hal.egressRing) > 0);
    expectLiveAt(w, egress);
}

} // namespace

int runPlaybackSimStartKeepTestsBase() {
    const int start = quantap::native_test::failureCount();
    if (quantap::native_test::claimSelfShardCase()) {
        testIngestOnAfterKeepWipeIsNotTheBridgeThenKeepAURecovers();
    }
    if (quantap::native_test::claimSelfShardCase()) {
        testStartKeepOpenThenListenFillsEgress();
    }
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST_SELF_SHARDED(PlaybackSimStartKeepTests) {
    if (runPlaybackSimStartKeepTestsBase() != 0) return 1;
    if (sub_PlaybackSimGhostPackTests::runPlaybackSimGhostPackTests() != 0) return 1;
    return 0;
}
