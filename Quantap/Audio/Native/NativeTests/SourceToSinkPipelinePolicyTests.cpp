#include "AudioDeadlinePolicy.h"
#include "DACAUHALBridge.h"
#include "Control.h"
#include "PlayPathFacts.h"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "MixHALBridge.h"
#include "MixHALFlow.h"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkInternalHAL.hpp"
#include "SourceToSinkStartInternal.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "SessionExecutionPlayPath.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "MixPlaybackBridge.h"
#include "OutputPolicyBridge.h"
#include "PolicyTables.h"
#include "RendererCapabilitiesBridge.h"
#include "StartIngestExecutionBridge.h"
#include "TapHALBridge.h"

#include <algorithm>
#include <cerrno>
#include <signal.h>
#include <string>
#include <unistd.h>

namespace {

int32_t findUnusedPID(int32_t start) {
    for (int32_t candidate = std::max<int32_t>(start, 40000); candidate < 99998; ++candidate) {
        if (kill(static_cast<pid_t>(candidate), 0) != 0 && errno == ESRCH) {
            return candidate;
        }
    }
    return 99997;
}

void testDSPMixLEgressLeadMatchesCapture() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_dac_egress_lead_frames(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_dac_egress_lead_frames(0), -1);
    const int parkLead = quantap_dsp_run_ingress_preroll_frames(kPCMRate44100);
    const int highHold = quantap_play_hold_samples(192000.0);
    const int mixLHold = quantap_play_hold_samples(705600.0);
    QUANTAP_NATIVE_EXPECT(parkLead > 0);
    QUANTAP_NATIVE_EXPECT(highHold > parkLead);
    QUANTAP_NATIVE_EXPECT(mixLHold > highHold);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_ingress_preroll_frames(kPCMRate44100), parkLead);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_min_egress_bytes(16, 8), 512 * 16 * 8 * 3);
}

void testSourceToSinkMayProgramDACOnlyAfterUpstreamLock() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(1.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_may_program_dac(88200.0), 1);
}

void testSourceToSinkSoftOffDSPArmGates() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_may_configure_dsp_feeder(0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_may_configure_dsp_feeder(0, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_may_configure_dsp_feeder(1, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_min_egress_bytes(1, 4), 512 * 4 * 3);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_dsp_egress_ring_ceiling_bytes(16, 8, 0, kPCMRate48000),
        quantap_sourcesink_listen_min_egress_bytes(16, 8));
    const int one = quantap_dac_play_block_lead_frames(4096, 16) * 8;
    QUANTAP_NATIVE_EXPECT_EQ(one, 4096 * 16 * 8);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_dsp_egress_ring_ceiling_bytes(16, 8, 4096, kPCMRate48000),
        quantap_sourcesink_listen_min_egress_bytes(16, 8) + quantapDACEgressPlayableBlocks * one + one);
    const int one192 = quantap_dac_play_block_lead_frames(4096, 4) * 8;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_dsp_egress_ring_ceiling_bytes(4, 8, 4096, kPCMRate192000),
        quantap_sourcesink_listen_min_egress_bytes(4, 8) + 4 * quantapDACEgressPlayableBlocks * one192 + one192);
}

void testSourceToSinkDeadlineContainerFollowsAUClient() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_container_bytes(4, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_container_bytes(0, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_bits(32, 16), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_bits(0, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_grid_bits(32, 24), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_grid_bits(0, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_grid_bits(32, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_aligned_high(0, 4, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_deadline_client_aligned_high(0, 2, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_deadline_grid_aligned_high(8, 24),
        quantap_dsp_egress_deadline_aligned_high(8, 24));
}

void testSourceToSinkListenSkipsRetargetOnceAUIsUp() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_retarget_au(), 0);
}

void testSourceToSinkAUWantIntegerClient() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_au_want_integer_client(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_au_want_integer_client(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_au_want_integer_client(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_au_want_integer_client(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_au_want_integer_client(0), quantap_dac_auhal_want_integer_client(0, 0));
}

void testMusicPlayKickSkipsMixParkWhileLockedLive() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park(1, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park(1, kPCMRate44100, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park(0, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_music_play_kick_may_mix_park(1, 0.0, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, 192000.0, 192000.0, 192000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, 192000.0, 192000.0, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(1, kPCMRate192000, kPCMRate192000, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_music_play_kick_may_mix_park_at(0, 192000.0, 192000.0, 192000.0), 1);
}

void testDSPDeadlinePackedEgressNeedsEgressRingNotIngress() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_dsp_deadline_packed_egress(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_dsp_deadline_packed_egress(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_dsp_deadline_packed_egress(1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_dsp_deadline_packed_egress(0, 1, 1), 0);
}

void testVUPeaksEmptyWithoutSlot() {
    float tapL = 1.f;
    float tapR = 1.f;
    float dspL = 1.f;
    float dspR = 1.f;
    int32_t dspOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_take_vu_peaks(&tapL, &tapR, &dspL, &dspR, &dspOn), 0);
    QUANTAP_NATIVE_EXPECT_EQ(tapL == 1.f ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_take_vu_peaks(nullptr, nullptr, nullptr, nullptr, nullptr), 0);
}

} // namespace

int runSourceToSinkPipelinePolicyTestsMore();

int runSourceToSinkPipelinePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testDSPMixLEgressLeadMatchesCapture();
    testSourceToSinkMayProgramDACOnlyAfterUpstreamLock();
    testSourceToSinkSoftOffDSPArmGates();
    testSourceToSinkDeadlineContainerFollowsAUClient();
    testSourceToSinkListenSkipsRetargetOnceAUIsUp();
    testSourceToSinkAUWantIntegerClient();
    testMusicPlayKickSkipsMixParkWhileLockedLive();
    testDSPDeadlinePackedEgressNeedsEgressRingNotIngress();
    testVUPeaksEmptyWithoutSlot();
    if (runSourceToSinkPipelinePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testVirtualBusyStartQueuesKick() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControlSessionPayload start{};
    start.op = quantapControlSessionStart;
    start.dspOn = 0;
    start.endpointRate = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &start), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 1);
    // Second Start while busy must still arm a pending kick (not drop).
    start.dspOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &start), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 1);
    for (int i = 0; i < 16 && quantap_source_to_sink_busy(control) != 0; ++i) {
        quantap_control_pump(control, 8);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 0);
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionDSPOn, 1);
    quantap_control_destroy(control);
}

void testAutoLFromDACMax() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(0, kPCMRate44100, kPCMIntRate705600, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(0, kPCMRate44100, 0, 1), 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(0, kPCMRate44100, kPCMIntRate88200, 1), 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(0, kPCMRate192000, kPCMIntRate192000, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(16, kPCMRate44100, kPCMIntRate705600, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(8, kPCMRate44100, kPCMIntRate705600, 1), 8);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_resolve_multiplier(4, kPCMRate44100, kPCMIntRate705600, 1), 4);
    // FiiO 768k max: 44.1 → ×16 (705.6k), 96 → ×8, 192 → ×4; manual is capped.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(0, kPCMRate44100, kPCMIntRate768000, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(0, kPCMRate96000, kPCMIntRate768000, 1), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(0, kPCMRate192000, kPCMIntRate768000, 1), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(16, kPCMRate96000, kPCMIntRate768000, 1), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(4, kPCMRate96000, kPCMIntRate768000, 1), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(16, kPCMRate96000, 0, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(1, kPCMRate44100, kPCMIntRate768000, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(1, kPCMRate96000, kPCMIntRate768000, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_resolve_multiplier(1, kPCMRate44100, 0, 1), 1);
}

void testAppliedLFollowsHuntPark() {
    quantap::sourcesink::Slot slot;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 0;
    slot.settings.endpointRate = kPCMRate44100;
    slot.settings.dacMaxRateHz = 768000;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
    quantap::sourcesink::slotLoopState(&slot).parkHz = 96000.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 8);
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
}

void testAppliedLCapsToLiveDACMax() {
    quantap::sourcesink::Slot slot;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 0;
    slot.settings.endpointRate = kPCMRate44100;
    slot.settings.dacMaxRateHz = 768000;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    slot.hal.liveDACMaxHz = 96000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 2);
    slot.hal.liveDACMaxHz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
    slot.hal.liveDACMaxHz = 768000;
    slot.settings.dacMaxRateHz = 192000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 4);
    slot.settings.dacMaxRateHz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
}

void testIntegerClientBlockReasons() {
    using quantap::sourcesink::integerClientBlock;
    const char* overMax = integerClientBlock(1536000.0, 768000, 1, 0);
    QUANTAP_NATIVE_EXPECT(overMax != nullptr && std::string_view(overMax) == "rate-over-max");
    const char* timeout = integerClientBlock(768000.0, 768000, 0, 0);
    QUANTAP_NATIVE_EXPECT(timeout != nullptr && std::string_view(timeout) == "rate-timeout");
    const char* refused = integerClientBlock(768000.0, 768000, 1, 1);
    QUANTAP_NATIVE_EXPECT(refused != nullptr && std::string_view(refused) == "int-refused");
    QUANTAP_NATIVE_EXPECT(integerClientBlock(768000.0, 768000, 1, 0) == nullptr);
    QUANTAP_NATIVE_EXPECT(integerClientBlock(1536000.0, 0, 1, 0) == nullptr);
}

void testStartOwnsDACAfterHuntLock() {
    QuantapStartIngestExecutionPlan plan{};
    quantap_start_ingest_execution_plan_write(quantapTapActionIngestOnly, quantapStartParkSkipPreserveLock, 96000.0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[3], kStartIngestOpStartRenderer);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[4], kStartIngestOpWaitTapDSP);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[6], kStartIngestOpListenStart);
}

void testHuntStepMixPlanMaySetNominal() {
    const QuantapMixClockPlanC start =
        quantap_mix_clock_plan_for_path(quantapMixPathStartIngest, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(start.authority, quantapMixAuthorityNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_clock_authority_may_set(start.authority), 0);

    const QuantapMixClockPlanC hunt =
        quantap_mix_clock_plan_for_path(quantapMixPathGridHunt, 0, 0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt.authority, quantapMixAuthorityGridHunt);
    QUANTAP_NATIVE_EXPECT(quantap_mix_clock_authority_may_set(hunt.authority) != 0);
}

void testStepArmKeepsTriedMask() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_arm(
        hunt, quantapGridHuntStateHunting, kPCMRate44100, kPCMRate44100, 0, 1, 1, 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tried_mask(hunt), 0u);
    const uint32_t afterReject =
        quantap_grid_hunt_mask_insert(quantap_grid_hunt_tried_mask(hunt), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(afterReject != 0u);
    quantap_grid_hunt_set_tried_mask(hunt, afterReject);

    quantap_grid_hunt_arm(
        hunt, quantapGridHuntStateHunting, kPCMRate48000, kPCMRate48000, 0, 2, 2, 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tried_mask(hunt), 0u);
    const double wipedNext = quantap_grid_hunt_next_candidate(kPCMRate48000, 0);
    QUANTAP_NATIVE_EXPECT(wipedNext >= 1.0);

    quantap_grid_hunt_set_tried_mask(hunt, afterReject);
    const uint32_t keep = quantap_grid_hunt_tried_mask(hunt);
    quantap_grid_hunt_arm(
        hunt, quantapGridHuntStateHunting, kPCMRate48000, kPCMRate48000, keep, 3, 3, 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tried_mask(hunt), keep);
    const double keptNext = quantap_grid_hunt_next_candidate(kPCMRate48000, keep);
    QUANTAP_NATIVE_EXPECT(quantap_hal_rate_matches(keptNext, kPCMRate44100) == 0);
    quantap_grid_hunt_destroy(hunt);
}

void testStopLeavesMixDefault() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_stop_restores_system_default(), 0);
}

void testTapCreateMutedDumpStream0() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_tap_create_muted(), 1);
}

void testHuntMixRouteNeverClocksTheDAC() {
    quantap::sourcesink::Slot slot{};
    slot.hal.mixDevice = 41;
    slot.hal.output = 77;
    const QuantapMixClockRoute route = quantap::sourcesink::halMixRoute(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(route.loopback, 41u);
    QUANTAP_NATIVE_EXPECT_EQ(route.outputDevice, 41u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_mix_hal_writes_local_dac(1, route.musicSharesLocalDAC), 0);
    slot.hal.mixDevice = 0; // no Mix dump: Music plays on the DAC itself
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halMixRoute(&slot).outputDevice, 77u);
}

void testPidStillMusicKeepsLiveAndFixturePids() {
    const int32_t dead[] = {0, -1, -4242, -99999};
    for (int32_t pid : dead) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::pidStillMusic(pid), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::pidStillMusic(static_cast<int32_t>(getpid())), 0);
    const int32_t p0 = findUnusedPID(40000);
    const int32_t p1 = findUnusedPID(p0 + 1);
    const int32_t p2 = findUnusedPID(p1 + 1);
    const int32_t missing[] = {p0, p1, p2};
    for (int32_t pid : missing) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::pidStillMusic(pid), 1);
    }
    const int32_t live = quantap::sourcesink::musicPID();
    if (live > 0) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::pidStillMusic(live), 1);
    }
}

void fillMixHALMap() {
    for (uint32_t device = 1; device <= 8; ++device) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
    }
}

void testPublishKeepsPlanWhenTapFormatGetFails() {
    for (double parkHz : kPCMRates) {
        QuantapTapPath* path = quantap_tap_path_create();
        QUANTAP_NATIVE_EXPECT(path != nullptr);
        if (path == nullptr) return;
        QuantapTapPathPlan plan{};
        plan.mixRate = parkHz;
        plan.tapRate = parkHz;
        plan.outRate = parkHz;
        plan.dspRate = parkHz;
        plan.channels = 2;
        plan.planar = 0;
        plan.isFloat = 0;
        plan.bits = 24;
        plan.containerBytes = 3;
        quantap_tap_path_set_plan(path, &plan);
        quantap::sourcesink::Slot slot{};
        slot.hal.path = path;
        slot.hal.tap = 0xFFFFFFFEu;
        quantap::sourcesink::slotLoopState(&slot).parkHz = parkHz;
        quantap::sourcesink::halPublish(&slot);
        const QuantapTapPathPlan published = path->plan.writerView();
        QUANTAP_NATIVE_EXPECT_EQ(published.isFloat, 0);
        QUANTAP_NATIVE_EXPECT_EQ(published.bits, 24);
        QUANTAP_NATIVE_EXPECT_EQ(published.containerBytes, 3);
        quantap_tap_path_destroy(path);
    }
}

void testArmAndParkFailWhenAggregateClockMisses() {
    for (double parkHz : kPCMRates) {
        quantap::sourcesink::Slot arm{};
        arm.hal.aggregate = 0xFFFFFFFEu;
        arm.hal.handoff = reinterpret_cast<QuantapTapHandoff*>(&arm);
        quantap::sourcesink::slotLoopState(&arm).parkHz = parkHz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halArm(&arm), 1);
        QUANTAP_NATIVE_EXPECT_EQ(arm.hal.ioArmed, 0);

        quantap::sourcesink::Slot park{};
        park.hal.aggregate = 0xFFFFFFFEu;
        quantap::sourcesink::slotLoopState(&park).parkHz = parkHz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halPark(&park), 0);
    }
}

void testRefreshKeepsMixWhenDeviceListCopyFails() {
    static constexpr uint32_t kMixIds[] = {41u, 42u, 73u};
    for (uint32_t mix : kMixIds) {
        for (double held : kPCMRates) {
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
            quantap::sourcesink::Slot slot{};
            slot.hal.mixDevice = mix;
            slot.hal.mixHz = held;
            slot.settings.outputDevice = 77;
            quantap_mix_hal_test_set_copy_device_ids_fails(1);
            quantap::sourcesink::halRefresh(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixDevice, mix);
            QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.mixHz, held);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testRefreshAndLaunchKeepMixWhenNameCopyFails() {
    static constexpr uint32_t kMixIds[] = {9001u, 9002u, 9003u};
    for (uint32_t mix : kMixIds) {
        for (double held : kPCMRates) {
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
            quantap::sourcesink::Slot unbound{};
            unbound.settings.outputDevice = 77;
            unbound.hal.output = 77;
            quantap_mix_hal_test_set_name_copy_fails(1);
            quantap::sourcesink::halRefresh(&unbound);
            QUANTAP_NATIVE_EXPECT_EQ(unbound.hal.mixDevice, 0u);
            quantap_mix_hal_test_set_name_copy_fails(0);
            quantap_mix_hal_test_enable(0);

            using namespace quantap::sourcesink::session_path_test;
            enableHarness();
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
            quantap_mix_hal_test_set_default(77);
            quantap::sourcesink::Slot slot{};
            bindHarnessLoop(slot);
            slot.settings.loopbackDevice = mix;
            slot.settings.outputDevice = 77;
            slot.hal.output = 77;
            quantap_mix_hal_test_set_name_copy_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halLaunchRoute(&slot), 0);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixDevice, mix);
            quantap_mix_hal_test_set_name_copy_fails(0);
            disableHarness();
        }
    }
}

void testMixRouteUsesProcessObjectNotPid() {
    const int32_t p0 = findUnusedPID(40000);
    const int32_t p1 = findUnusedPID(p0 + 1);
    const int32_t p2 = findUnusedPID(p1 + 1);
    const int32_t pids[] = {p0, p1, p2};
    static constexpr uint32_t kProcesses[] = {91u, 92u, 93u};
    for (int i = 0; i < 3; ++i) {
        quantap::sourcesink::Slot slot{};
        slot.hal.pid = pids[i];
        slot.hal.process = kProcesses[i];
        slot.hal.mixDevice = 41;
        const QuantapMixClockRoute route = quantap::sourcesink::halMixRoute(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(route.tapProcessID, kProcesses[i]);
        QUANTAP_NATIVE_EXPECT(route.tapProcessID != static_cast<uint32_t>(pids[i]));
    }
}

void testArmFailsWhenStartFailsEvenIfDeviceReportsRunning() {
    for (double parkHz : kPCMRates) {
        quantap_tap_hal_test_enable(1);
        quantap_tap_hal_test_set_start_fails(1);
        quantap_tap_hal_test_set_running(1);
        QuantapTapPath* path = quantap_tap_path_create();
        QUANTAP_NATIVE_EXPECT(path != nullptr);
        if (path == nullptr) {
            quantap_tap_hal_test_enable(0);
            return;
        }
        quantap::sourcesink::Slot slot{};
        slot.hal.aggregate = 41;
        slot.hal.handoff = reinterpret_cast<QuantapTapHandoff*>(&slot);
        slot.hal.path = path;
        quantap::sourcesink::slotLoopState(&slot).parkHz = parkHz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halArm(&slot), 1);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.ioArmed, 0);
        quantap_tap_hal_test_set_start_fails(0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halArm(&slot), 0);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.ioArmed, 1);
        quantap_tap_path_destroy(path);
        quantap_tap_hal_test_enable(0);
    }
}

void testReusedSlotDropsPreviousHuntLock() {
    using namespace quantap::sourcesink::session_path_test;
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        enableHarness();
        LiveSessionSlot first;
        if (!first.claimLive() || first.slot == nullptr) {
            first.release();
            disableHarness();
            return;
        }
        initLockedSlot(*first.slot, 1, locked, mixMultiplier(locked));
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(*first.slot), 0);
        QUANTAP_NATIVE_EXPECT_NEAR(first.slot->facts.lockedHz, locked);
        shutdownSlot(*first.slot);
        first.release();

        LiveSessionSlot next;
        if (!next.claimLive() || next.slot == nullptr) {
            next.release();
            disableHarness();
            return;
        }
        QUANTAP_NATIVE_EXPECT_EQ(next.slot->facts.lockedHz, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(next.slot).parkHz, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(next.slot->facts.gridPhase, 0);
        next.release();
        disableHarness();
    }
}

void testRefreshKeepsFactsWhenDefaultOrRunningGetFails() {
    static constexpr uint32_t kMixIds[] = {41u, 42u, 73u};
    static constexpr uint32_t kOutIds[] = {7u, 11u, 19u};
    for (uint32_t mix : kMixIds) {
        for (uint32_t out : kOutIds) {
            for (double held : kPCMRates) {
                quantap_mix_hal_test_enable(1);
                quantap_tap_hal_test_enable(1);
                QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
                quantap_mix_hal_test_set_default(out);
                quantap::sourcesink::Slot slot{};
                slot.hal.mixDevice = mix;
                slot.hal.mixHz = held;
                slot.hal.output = out;
                slot.hal.aggregate = mix;
                slot.facts.ioRunning = 1;
                quantap_tap_hal_test_set_running(1);
                quantap_mix_hal_test_set_default_get_fails(1);
                quantap::sourcesink::halRefresh(&slot);
                QUANTAP_NATIVE_EXPECT_EQ(slot.hal.output, out);
                QUANTAP_NATIVE_EXPECT_EQ(slot.facts.ioRunning, 1);
                quantap_mix_hal_test_set_default_get_fails(0);
                quantap_tap_hal_test_set_running_get_fails(1);
                slot.facts.ioRunning = 1;
                quantap::sourcesink::halRefresh(&slot);
                QUANTAP_NATIVE_EXPECT_EQ(slot.facts.ioRunning, 1);
                quantap_tap_hal_test_set_running_get_fails(0);
                quantap_tap_hal_test_set_running(0);
                quantap::sourcesink::halRefresh(&slot);
                QUANTAP_NATIVE_EXPECT_EQ(slot.facts.ioRunning, 0);
                quantap_tap_hal_test_enable(0);
                quantap_mix_hal_test_enable(0);
            }
        }
    }
}

void testLaunchAndKickFailWhenDefaultRouteFails() {
    using namespace quantap::sourcesink::session_path_test;
    static constexpr uint32_t kMixIds[] = {41u, 42u, 73u};
    for (uint32_t mix : kMixIds) {
        for (double held : kPCMRates) {
            enableHarness();
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
            quantap_mix_hal_test_set_default(77);
            quantap_mix_hal_test_set_default_fails(1);
            quantap::sourcesink::Slot slot{};
            bindHarnessLoop(slot);
            slot.hal.mixDevice = mix;
            slot.settings.outputDevice = 77;
            slot.hal.output = 77;
            QUANTAP_NATIVE_EXPECT_EQ(halLaunchRoute(&slot), 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.musicGraphKicked, 0);
            slot.hal.musicGraphKicked = 0;
            halKickMusicOutputGraph(&slot, 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.musicGraphKicked, 0);
            quantap_mix_hal_test_set_copy_device_ids_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(halLaunchRoute(&slot), 1);
            quantap_mix_hal_test_set_copy_device_ids_fails(0);
            quantap_mix_hal_test_set_default_fails(0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(mix, held), noErr);
            quantap_mix_hal_test_set_name(mix, "BlackHole 2ch");
            slot.hal.mixDevice = mix;
            slot.hal.musicGraphKicked = 0;
            halKickMusicOutputGraph(&slot, 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.musicGraphKicked, 1);
            disableHarness();
        }
    }
}

void testStealAndRestoreDefaultFailClosed() {
    static constexpr uint32_t kMixIds[] = {41u, 42u, 73u};
    static constexpr uint32_t kOutIds[] = {7u, 11u, 19u};
    for (uint32_t mix : kMixIds) {
        for (uint32_t out : kOutIds) {
            quantap_mix_hal_test_enable(1);
            quantap_mix_hal_test_set_default(out);
            quantap::sourcesink::Slot slot{};
            slot.hal.mixDevice = mix;
            slot.hal.output = out;
            quantap_mix_hal_test_set_default_get_fails(1);
            quantap::sourcesink::halStealDefault(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.didStealDefault, 0);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixKickAfterSteal, 0);
            quantap_mix_hal_test_set_default_get_fails(0);
            quantap_mix_hal_test_set_default_fails(1);
            quantap::sourcesink::halStealDefault(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.didStealDefault, 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.savedDefaultOutput, out);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixKickAfterSteal, 0);
            uint32_t current = 0;
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
                noErr);
            QUANTAP_NATIVE_EXPECT_EQ(current, out);

            quantap_mix_hal_test_set_default_fails(0);
            quantap::sourcesink::halStealDefault(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixKickAfterSteal, 1);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
                noErr);
            QUANTAP_NATIVE_EXPECT_EQ(current, mix);

            quantap_mix_hal_test_set_default_fails(1);
            quantap::sourcesink::halRestoreDefault(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.didStealDefault, 1);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.savedDefaultOutput, out);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
                noErr);
            QUANTAP_NATIVE_EXPECT_EQ(current, mix);

            quantap_mix_hal_test_set_default_fails(0);
            quantap::sourcesink::halRestoreDefault(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.didStealDefault, 0);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.savedDefaultOutput, 0u);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.output, out);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
                noErr);
            QUANTAP_NATIVE_EXPECT_EQ(current, out);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testMixParkFailLeavesMonitorUnparked() {
    for (double parkHz : kPCMRates) {
        quantap_mix_hal_test_enable(1);
        fillMixHALMap();
        quantap::sourcesink::Slot slot{};
        slot.hal.mixDevice = 41;
        quantap::sourcesink::slotLoopState(&slot).parkHz = parkHz;
        slot.hal.mixHz = 0;
        slot.hal.monitorMixParked = 0;
        quantap::sourcesink::halEnsureMixPark(&slot, "monitor");
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.monitorMixParked, 0);
        QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.mixHz, 0.0);
        quantap_mix_hal_test_enable(0);
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(41, kPCMRate48000), noErr);
        slot.hal.monitorMixParked = 0;
        slot.hal.mixHz = 0;
        quantap::sourcesink::halEnsureMixPark(&slot, "monitor");
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.monitorMixParked, 1);
        QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.mixHz, parkHz);
        quantap_mix_hal_test_enable(0);
    }
}

void testLocalDACUnplugHoldsOffVirtualMixDSPRebuild() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(0, 7, 7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(1, 0, 7), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(1, 7, 7), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(1, 42, 7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_local_dac_waiting_for_device(1, 42, 0), 0);

    quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 1);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    auto& ls = quantap::sourcesink::slotLoopState(slot);
    ls.parkHz = kPCMRate48000;
    ls.job = quantap::sourcesink::Job::kMonitor;
    ls.playing = 0;
    ls.pendingMonitor = 0;
    slot->facts.lockedHz = kPCMRate48000;
    slot->hal.mixDevice = 7;
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::ensureHALRing(slot, &quantap::sourcesink::HAL::egressRing) != nullptr);

    auto postSettings = [&](uint32_t outDev, uint32_t dacMaxHz, int32_t dspOn) {
        QuantapControlSessionPayload p{};
        p.op = quantapControlSessionSettings;
        p.dspOn = dspOn;
        p.multiplier = 0;
        p.endpointRate = kPCMRate48000;
        p.endpointBits = 24;
        p.dspOutputCeilingBits = 32;
        p.outputDevice = outDev;
        p.loopbackDevice = 7;
        p.dacMaxRateHz = dacMaxHz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &p), 1);
        quantap_control_pump(control, 8);
    };

    QuantapLivePipelineKernelSnap snap{};
    snap.filterLength = 16384;
    snap.multiplier = 16;
    snap.blockFrames = 512;
    slot->dspKernel = snap;
    slot->dspKernelStaged = 1;
    postSettings(42, 768000, 1);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 16);
    const uint64_t initialRunID = slot->hal.dspRunID;
    QUANTAP_NATIVE_EXPECT(initialRunID != 0);

    // Unplug (out=0) and virtual-mix fallback (out=mix) must hold off 2x DSP rebuild (settings + waitTap).
    postSettings(0, 0, 1);
    ls.opSub = quantap::sourcesink::OpSub::kReady;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::waitTap(slot), quantap::sourcesink::Yield::kOpDone);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspRunID, initialRunID);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 16);
    postSettings(7, 96000, 1);
    ls.opSub = quantap::sourcesink::OpSub::kReady;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::waitTap(slot), quantap::sourcesink::Yield::kOpDone);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspRunID, initialRunID);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 16);

    // Same 768 kHz DAC returning reuses 16x DSP; 192 kHz DAC rebuilds directly 16x->4x.
    postSettings(99, 768000, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspRunID, initialRunID);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 16);
    postSettings(100, 192000, 1);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRunID != initialRunID);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 4);

    // DSP off while unplugged still tears down; remote mode (usesLocalDAC=0) is never held off.
    postSettings(0, 0, 0);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);
    quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    postSettings(0, 192000, 1);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slot->hal.dspMultiplier, 4);

    quantap::sourcesink::halTeardownDSP(slot, true);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 1);
}

} // namespace

int runSourceToSinkPipelinePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testVirtualBusyStartQueuesKick();
    testAutoLFromDACMax();
    testAppliedLFollowsHuntPark();
    testAppliedLCapsToLiveDACMax();
    testIntegerClientBlockReasons();
    testStartOwnsDACAfterHuntLock();
    testHuntStepMixPlanMaySetNominal();
    testStepArmKeepsTriedMask();
    testStopLeavesMixDefault();
    testTapCreateMutedDumpStream0();
    testHuntMixRouteNeverClocksTheDAC();
    testPidStillMusicKeepsLiveAndFixturePids();
    testPublishKeepsPlanWhenTapFormatGetFails();
    testArmAndParkFailWhenAggregateClockMisses();
    testMixParkFailLeavesMonitorUnparked();
    testRefreshKeepsMixWhenDeviceListCopyFails();
    testMixRouteUsesProcessObjectNotPid();
    testArmFailsWhenStartFailsEvenIfDeviceReportsRunning();
    testReusedSlotDropsPreviousHuntLock();
    testRefreshAndLaunchKeepMixWhenNameCopyFails();
    testRefreshKeepsFactsWhenDefaultOrRunningGetFails();
    testLaunchAndKickFailWhenDefaultRouteFails();
    testStealAndRestoreDefaultFailClosed();
    testLocalDACUnplugHoldsOffVirtualMixDSPRebuild();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSourceToSinkPipelinePolicyTestsMore() { return more_section::runSourceToSinkPipelinePolicyTestsMore(); }
