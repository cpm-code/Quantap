#include "NativeTestAssert.hpp"
#include "DSPBlockXInternal.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "DSPBlock.h"
#include "PCMRingBridge.h"
#include <thread>
#include <unistd.h>
#include <vector>
#include "DSPBlockX.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "PipeMuteSwitchSession.h"
#include "SessionExecutionPlayPath.h"

namespace sub_0 {
void testLiveRateHandoffDefersOnlyMidPlayRateChange() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_defer(1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_defer(1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_defer(0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_defer(1, 0, 0), 0);
    // (hadRun, keepsAU, playing, startJob) -> feed restart kind, ingest on
    struct FeedRow {
        int hadRun, keeps, playing, start, kind, ingest;
    };
    const FeedRow feedRows[] = {
        {1, 1, 1, 0, quantapDSPFeedKeepAU, 1},
        {1, 1, 0, 0, quantapDSPFeedKeepAU, 1},
        {1, 1, 1, 1, quantapDSPFeedKeepAU, 0},
        {1, 0, 1, 0, quantapDSPFeedLiveHandoff, 1},
        {0, 0, 1, 0, quantapDSPFeedLiveHandoff, 1},
        {1, 0, 1, 1, quantapDSPFeedRestartAU, 0},
        {1, 0, 0, 0, quantapDSPFeedRestartAU, 1},
        {0, 0, 0, 0, quantapDSPFeedFresh, 1},
        {0, 0, 1, 1, quantapDSPFeedFresh, 0},
        {0, 1, 0, 0, quantapDSPFeedKeepAU, 1},
    };
    for (const FeedRow& r : feedRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_feed_restart_kind(r.hadRun, r.keeps, r.playing, r.start), r.kind);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_feed_ingest_on(r.playing, r.start), r.ingest);
    }
}

void testLiveRateHandoffProgramsOnceAtLockedPrimedRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_program(0.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_program(kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_program(1.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_program(kPCMRate44100, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(kPCMRate44100), 1);
}

void testStartKeepKindAndNominal() {
    const double mixL = quantap_sourcesink_locked_egress_hz(96000.0, 1, 8);
    QUANTAP_NATIVE_EXPECT_NEAR(mixL, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_feed_keeps_au(1, 1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_feed_restart_kind(1, 1, 1, 1), quantapDSPFeedKeepAU);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_should_set_nominal(mixL, mixL), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_should_set_nominal(96000.0, mixL), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_feed_keeps_au(0, 1, 1, 0), 0);
}

void testLiveRateHandoffSkipsSetNominalWhenRateUnchanged() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(kPCMRate44100, kPCMRate705600), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(0.0, 705600.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_should_set_nominal(705600.0, 0.0), 0);
}

void testSameRateRunningClientDoesNotRestart() {
    const double rate = 705600.0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, rate, rate, rate, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, rate, rate, rate, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(0, rate, rate, rate, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, 768000.0, 768000.0, rate, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, rate, 768000.0, rate, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, rate, 0.0, rate, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_live_rate_handoff_restarts_client(1, rate, rate, rate, 1, 1), 1);
}

void testLiveRateHandoffGoesLiveWhenPrimedNotBefore() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_go_live(0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_go_live(0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_go_live(1, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_go_live(0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_may_go_live(1, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
}

void testLiveRateHandoffPrimeFloorMatchesListen() {
    const int need = quantap_sourcesink_listen_min_egress_bytes(16, 8);
    QUANTAP_NATIVE_EXPECT_EQ(need, 512 * 16 * 8 * 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_egress_primed(0, 16, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_egress_primed(need - 1, 16, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_live_rate_handoff_egress_primed(need, 16, 8), 1);
}

void testKeepOpeningFillArmedAtLockedRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_keep_opening_fill(0, 96000.0, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_keep_opening_fill(1, 0.0, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_keep_opening_fill(1, 96000.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_keep_opening_fill(1, kPCMRate96000, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_keep_opening_fill(1, 96000.0, 96000.0), 1);
}

void testKeepOpeningFillThroughHuntAtParkRate() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(1, kPCMRate44100, 0.0, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(1, kPCMRate44100, 0.0, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(1, kPCMRate44100, 0.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(0, kPCMRate44100, 0.0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(1, kPCMRate44100, kPCMRate48000, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_keep_opening_fill_at(1, kPCMRate44100, kPCMRate44100, kPCMRate44100), 1);
}

QUANTAP_NATIVE_TEST_VOID(SourceToSinkLiveHandoffPolicyTests) {
    testLiveRateHandoffDefersOnlyMidPlayRateChange();
    testStartKeepKindAndNominal();
    testLiveRateHandoffProgramsOnceAtLockedPrimedRate();
    testLiveRateHandoffSkipsSetNominalWhenRateUnchanged();
    testSameRateRunningClientDoesNotRestart();
    testLiveRateHandoffGoesLiveWhenPrimedNotBefore();
    testLiveRateHandoffPrimeFloorMatchesListen();
    testKeepOpeningFillArmedAtLockedRate();
    testKeepOpeningFillThroughHuntAtParkRate();
}

} // namespace sub_0

namespace sub_1 {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void goLive(Slot& slot, int dspOn) {
    initLockedSlot(slot, dspOn);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn));
    primeEgress(slot, kOldMark);
    publishCadence(slot, quantap::sourcesink::slotLoopState(&slot).parkHz);
    halListen(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    expectClockCount(1);
}

void testScrubWipesStaleNoReprogram(int dspOn) {
    enableHarness();
    LiveSessionSlot live;
    if (!live.claimLive()) {
        live.release();
        disableHarness();
        return;
    }
    Slot& slot = *live.slot;
    goLive(slot, dspOn);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    holdAndWipe(slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    expectClockCount(1);
    primeEgress(slot, kNewMark);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    expectClockCount(1);
    shutdownSlot(slot);
    live.release();
    disableHarness();
}

void testGaplessSameRateNoReprogram(int dspOn) {
    enableHarness();
    Slot slot{};
    goLive(slot, dspOn);
    const size_t before = ringAvail(slot.hal.egressRing);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park(1, slot.facts.lockedHz, quantap::sourcesink::slotLoopState(&slot).parkHz), 0);
    fillMarker(slot.hal.egressRing, kNewMark, 2048);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > before);
    expectClockCount(1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    shutdownSlot(slot);
    disableHarness();
}

void testHuntLadderNoDACUntilLock(int dspOn, double locked) {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, dspOn, 0.0);
    slot.facts.lockedHz = 0;
    slot.facts.cadenceMatches = 0;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kLock44;
    fillMarker(slot.hal.egressRing, kHuntMark, 8192);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectClockCount(0);
    quantap::sourcesink::slotLoopState(&slot).parkHz = kLock48;
    fillMarker(slot.hal.egressRing, kHuntMark, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectClockCount(0);
    QUANTAP_NATIVE_EXPECT(ringAvail(slot.hal.egressRing) > 0);
    slot.facts.lockedHz = locked;
    slot.facts.measuredHz = locked;
    slot.facts.cadenceMatches = 1;
    quantap::sourcesink::slotLoopState(&slot).parkHz = locked;
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    expectSingleClock(lockedEgress(dspOn, locked));
    if (dspOn != 0) {
        expectNoClockAt(locked);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    shutdownSlot(slot);
    disableHarness();
}

void testJumpSameRateWipesNoReprogram(int dspOn) {
    enableHarness();
    LiveSessionSlot live;
    if (!live.claimLive()) {
        live.release();
        disableHarness();
        return;
    }
    Slot& slot = *live.slot;
    goLive(slot, dspOn);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park(1, slot.facts.lockedHz, quantap::sourcesink::slotLoopState(&slot).parkHz), 0);
    holdAndWipe(slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    expectClockCount(1);
    primeEgress(slot, kNewMark);
    expectClockCount(1);
    shutdownSlot(slot);
    live.release();
    disableHarness();
}

void testJumpDifferentRateProgramsOnceAfterNewLock(int dspOn) {
    enableHarness();
    LiveSessionSlot live;
    if (!live.claimLive()) {
        live.release();
        disableHarness();
        return;
    }
    Slot& slot = *live.slot;
    goLive(slot, dspOn);
    holdAndWipe(slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(slot.hal.egressRing)), 0);
    expectClockCount(1);
    slot.facts.lockedHz = 0;
    slot.facts.cadenceMatches = 0;
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halStartRenderer(&slot)), static_cast<int>(Yield::kPaused));
    expectClockCount(1);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.facts.lockedHz = kLock48;
    slot.facts.measuredHz = kLock48;
    slot.facts.cadenceMatches = 1;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kLock48;
    if (dspOn != 0) {
        slot.settings.dspOn = 1;
        slot.settings.multiplier = kL;
    }
    if (halDSPNeedsConfigure(&slot) != 0) {
        halConfigureDSP(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 1);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        primeEgress(slot, kNewMark);
        if (quantap::sourcesink::musicState(&slot).liveRateHandoff != 0) {
            halStepLiveRateHandoff(&slot);
        }
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), 2);
    QUANTAP_NATIVE_EXPECT_NEAR(clockRates().back(), lockedEgress(dspOn, kLock48));
    if (dspOn != 0) {
        expectNoClockAt(kLock48);
    }
    shutdownSlot(slot);
    live.release();
    disableHarness();
}

void testConcurrentConfigureDoesNotLeaveAWipingRun() {
    enableHarness();
    Slot slot{};
    initLockedSlot(slot, 1, 96000.0, 16);
    slot.dspKernelStaged = 1;
    slot.dspKernel.blockFrames = 512;
    slot.dspKernel.filterLength = 4096;
    std::thread first([&] { halConfigureDSP(&slot); });
    std::thread second([&] { halConfigureDSP(&slot); });
    first.join();
    second.join();
    QUANTAP_NATIVE_EXPECT(slot.hal.dspRun != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.ingressRing != nullptr);
    auto* run = slot.hal.dspRun;
    auto* ring = slot.hal.ingressRing;
    quantap_dsp_run_set_ingest(run, 1);
    std::vector<uint8_t> block(4096 * 8, 0x5a);
    for (int i = 0; i < 16; ++i) {
        QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_write(
                                  ring, block.data(), static_cast<intptr_t>(block.size())) == block.size());
    }
    usleep(50000);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_available(ring) > 0);
    shutdownSlot(slot);
    disableHarness();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkLivePathLeakSessionTests) {
    testScrubWipesStaleNoReprogram(0);
    testScrubWipesStaleNoReprogram(1);
    testGaplessSameRateNoReprogram(0);
    testGaplessSameRateNoReprogram(1);
    testHuntLadderNoDACUntilLock(0, kLock44);
    testHuntLadderNoDACUntilLock(1, kLock44);
    testHuntLadderNoDACUntilLock(0, kLock48);
    testHuntLadderNoDACUntilLock(1, kLock48);
    testJumpSameRateWipesNoReprogram(0);
    testJumpSameRateWipesNoReprogram(1);
    testJumpDifferentRateProgramsOnceAfterNewLock(0);
    testJumpDifferentRateProgramsOnceAfterNewLock(1);
    testConcurrentConfigureDoesNotLeaveAWipingRun();
}

} // namespace sub_1

namespace sub_2 {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

constexpr int kMarkBytes = 256;

// A live slot with a hunt whose egress is open, plus pack / HTTP / renderer rings.
struct WipeRig {
    QuantapControl* control = nullptr;
    Slot* slot = nullptr;
    QuantapPCMRing* pack = nullptr;
    QuantapPCMRing* http = nullptr;
    QuantapPCMRing* renderer = nullptr;
    QuantapDACDeadline* bound = nullptr;

    bool arm() {
        quantap_play_path_clear();
        quantap_source_to_sink_test_clear_slots();
        control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        slot = control != nullptr ? claim(control) : nullptr;
        QUANTAP_NATIVE_EXPECT(slot != nullptr);
        if (slot == nullptr) return false;
        initLockedSlot(*slot, 1, kLock48, 8);
        slot->hal.ingressRing = halEnsureRing(nullptr);
        slot->hal.deadline = quantap_dac_deadline_create();
        slot->hal.dspRun = quantap_dsp_run_create();
        auto* hunt = quantap_grid_hunt_create();
        slot->hal.hunt = hunt;
        if (hunt != nullptr) {
            quantap_grid_hunt_set_proven_rate(hunt, kLock48);
            quantap_grid_hunt_open_egress(hunt);
        }
        pack = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
        http = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
        renderer = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
        bound = quantap_dac_deadline_create();
        const bool ok = slot->hal.ingressRing != nullptr && slot->hal.egressRing != nullptr &&
                        slot->hal.deadline != nullptr && slot->hal.dspRun != nullptr && hunt != nullptr &&
                        pack != nullptr && http != nullptr && renderer != nullptr && bound != nullptr;
        QUANTAP_NATIVE_EXPECT(ok);
        if (ok) {
            QUANTAP_NATIVE_EXPECT_EQ(audioLockEgressOpened(), 1);
            fillMarker(slot->hal.ingressRing, 'I', kMarkBytes);
            fillMarker(slot->hal.egressRing, 'E', kMarkBytes);
            fillMarker(pack, 'P', kMarkBytes);
            fillMarker(http, 'H', kMarkBytes);
            fillMarker(renderer, 'R', kMarkBytes);
        }
        return ok;
    }

    int slotPreroll() const {
        return slot->hal.deadline->prerollEpoch.load(std::memory_order_acquire);
    }

    int boundPreroll() const { return bound->prerollEpoch.load(std::memory_order_acquire); }

    uint64_t dspResets() const {
        QuantapDSPRunPipelineDiag diag{};
        quantap_dsp_run_pipeline_diag(slot->hal.dspRun, &diag);
        return diag.resetRequests;
    }

    void expectAllRingsEmpty() const {
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(slot->hal.ingressRing), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(slot->hal.egressRing), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(pack), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(http), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(renderer), 0);
    }

    bool huntOpen() const { return audioLockEgressOpened() == 1; }

    QuantapSessionExecutionPlayBindings bindings() const {
        QuantapSessionExecutionPlayBindings b{};
        b.deadline = bound;
        b.packRing = pack;
        b.httpRing = http;
        b.rendererRing = renderer;
        return b;
    }

    void teardown() {
        quantap_play_path_clear();
        quantap_source_to_sink_test_clear_slots();
        slot = nullptr;
        if (control != nullptr) quantap_control_destroy(control);
        control = nullptr;
        for (QuantapPCMRing* ring : {pack, http, renderer}) quantap_pcm_ring_storage_destroy(ring);
        pack = http = renderer = nullptr;
        quantap_dac_deadline_destroy(bound);
        bound = nullptr;
    }
};

void testBridgeNewGenerationKeepsHuntOpen() {
    WipeRig rig;
    if (rig.arm()) {
        const int slotPre = rig.slotPreroll();
        const int boundPre = rig.boundPreroll();
        const uint64_t resets = rig.dspResets();
        QuantapPlayPathWipe wipe{};
        wipe.packRing = rig.pack;
        wipe.httpRing = rig.http;
        wipe.rendererRing = rig.renderer;
        wipe.deadline = rig.bound;
        quantap_source_to_sink_wipe_play_path(&wipe, "test");
        rig.expectAllRingsEmpty();
        QUANTAP_NATIVE_EXPECT(rig.slotPreroll() > slotPre);
        QUANTAP_NATIVE_EXPECT(rig.boundPreroll() > boundPre);
        QUANTAP_NATIVE_EXPECT(rig.huntOpen());
        QUANTAP_NATIVE_EXPECT_EQ(rig.dspResets(), resets);
    }
    rig.teardown();
}

void testBridgeSilenceSlotClosesHuntAndResetsDSP() {
    WipeRig rig;
    if (rig.arm()) {
        const uint64_t resets = rig.dspResets();
        QuantapPlayPathWipe wipe{};
        wipe.rendererRing = rig.renderer;
        wipe.silenceSlot = 1;
        quantap_source_to_sink_wipe_play_path(&wipe, "test");
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(rig.slot->hal.egressRing), 0);
        QUANTAP_NATIVE_EXPECT_EQ((int)ringAvail(rig.renderer), 0);
        QUANTAP_NATIVE_EXPECT(!rig.huntOpen());
        QUANTAP_NATIVE_EXPECT(rig.dspResets() > resets);
    }
    rig.teardown();
    quantap_source_to_sink_wipe_play_path(nullptr, nullptr);
}

void testHuntEgressWipeClearsRendererRing() {
    WipeRig rig;
    if (rig.arm()) {
        const int boundPre = rig.boundPreroll();
        const uint64_t resets = rig.dspResets();
        const QuantapSessionExecutionPlayBindings b = rig.bindings();
        quantap_session_execution_wipe_hunt_egress_rings(&b);
        rig.expectAllRingsEmpty();
        QUANTAP_NATIVE_EXPECT(rig.boundPreroll() > boundPre);
        QUANTAP_NATIVE_EXPECT(!rig.huntOpen());
        QUANTAP_NATIVE_EXPECT(rig.dspResets() > resets);
    }
    rig.teardown();
}

QuantapPipeMuteSwitchSession gMuteFacts{};

void sampleMute(void*, int32_t kind, void* facts) {
    if (kind == quantapHostSampleMuteSwitch) {
        *static_cast<QuantapPipeMuteSwitchSession*>(facts) = gMuteFacts;
        return;
    }
    hostPipeCommitFillNestedDefaults(kind, facts);
}

void testMuteSwitchWipeStartsNewGeneration() {
    WipeRig rig;
    if (rig.arm()) {
        const int slotPre = rig.slotPreroll();
        gMuteFacts = QuantapPipeMuteSwitchSession{};
        gMuteFacts.dacEngaged = 1;
        gMuteFacts.isStreaming = 1;
        gMuteFacts.fadeThenWipe = 1;
        gMuteFacts.packRing = rig.pack;
        gMuteFacts.httpRing = rig.http;
        gMuteFacts.rendererRing = rig.renderer;
        QuantapHostPipeCommitCallbacks cb = {};
        cb.sample = sampleMute;
        cb.perform = hostPipeCommitLogPerform;
        hostPipeCommitInstall(cb);
        HostPipeCommitTestLog log;
        quantap_pipe_mute_switch_flow(&log);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostFadeThenWipe);
        rig.expectAllRingsEmpty();
        QUANTAP_NATIVE_EXPECT(rig.slotPreroll() > slotPre);
        QUANTAP_NATIVE_EXPECT(rig.huntOpen());
        hostPipeCommitInstall(QuantapHostPipeCommitCallbacks{});
    }
    rig.teardown();
}

void testMixFollowMuteClosesEgressThenWipes() {
    WipeRig rig;
    if (rig.arm()) {
        const int slotPre = rig.slotPreroll();
        const int boundPre = rig.boundPreroll();
        quantap_dac_deadline_set_egress_accepting(rig.bound, 1);
        const QuantapSessionExecutionPlayBindings b = rig.bindings();
        quantap_play_path_publish(&b);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_mute_fade_wipe(nullptr), 1);
        rig.expectAllRingsEmpty();
        QUANTAP_NATIVE_EXPECT_EQ(rig.bound->loadTransport().egressAccepting, 0);
        QUANTAP_NATIVE_EXPECT(rig.slotPreroll() > slotPre);
        QUANTAP_NATIVE_EXPECT(rig.boundPreroll() > boundPre);
        QUANTAP_NATIVE_EXPECT(rig.huntOpen());
    }
    rig.teardown();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkPlayPathWipeBridgePolicyTests) {
    testBridgeNewGenerationKeepsHuntOpen();
    testBridgeSilenceSlotClosesHuntAndResetsDSP();
    testHuntEgressWipeClearsRendererRing();
    testMuteSwitchWipeStartsNewGeneration();
    testMixFollowMuteClosesEgressThenWipes();
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

} // namespace sub_2
