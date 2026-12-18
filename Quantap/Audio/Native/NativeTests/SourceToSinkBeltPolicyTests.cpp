#include "AudioDeadlinePolicy.h"
#include "DACAUHALDoor.h"
#include "Control.h"
#include "PlayPathFacts.h"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "SessionExecutionPlayPath.h"
#include "GridHuntListen.h"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "RendererCapabilitiesDoor.h"
#include "StartIngestExecutionDoor.h"

#include <string>

namespace {

constexpr double kGainSOS[10] = {1.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0};

QuantapToneBlob gainBlob(int sections, const char* kind) {
    QuantapToneBlob blob{};
    blob.sos = kGainSOS;
    blob.nSections = sections;
    blob.trimGain = 1;
    blob.kind = kind;
    return blob;
}

int32_t toneStale() {
    int32_t stale = -1;
    quantap_source_to_sink_tone_rate(&stale);
    return stale;
}

std::string toneKind(const QuantapToneEQ* eq) {
    QuantapToneStatus status{};
    quantap_tone_eq_status(eq, &status);
    return status.kind;
}

void testToneStagedBeforeArmLoadsAtArm() {
    const QuantapToneBlob blob = gainBlob(1, "sos 1");
    quantap_source_to_sink_stage_tone(&blob, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(toneStale(), 0);
    QuantapToneEQ* eq = quantap_tone_eq_create(kPCMRate44100, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_source_to_sink_tone_rate(nullptr), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(toneStale(), 0);
    QUANTAP_NATIVE_EXPECT(toneKind(eq) == "sos 1");
    quantap::sourcesink::halDetachTone(eq);
    QUANTAP_NATIVE_EXPECT(eq == nullptr);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_source_to_sink_tone_rate(nullptr), 0.0);
}

void testToneWrongRateWaitsForRedesign() {
    const QuantapToneBlob stale = gainBlob(1, "sos 1");
    quantap_source_to_sink_stage_tone(&stale, kPCMRate48000);
    QuantapToneEQ* eq = quantap_tone_eq_create(kPCMRate44100, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(toneStale(), 1);
    QUANTAP_NATIVE_EXPECT(toneKind(eq) == "bypass");
    const QuantapToneBlob redesign = gainBlob(2, "sos 2");
    quantap_source_to_sink_stage_tone(&redesign, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(toneStale(), 0);
    QUANTAP_NATIVE_EXPECT(toneKind(eq) == "sos 2");
    quantap::sourcesink::halDetachTone(eq);
    QUANTAP_NATIVE_EXPECT_EQ(toneStale(), 0);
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

int runSourceToSinkBeltPolicyTestsMore();

int runSourceToSinkBeltPolicyTests() {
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
    testToneStagedBeforeArmLoadsAtArm();
    testToneWrongRateWaitsForRedesign();
    if (runSourceToSinkBeltPolicyTestsMore() != 0) return 1;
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
    slot.parkHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
    slot.parkHz = 96000.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 8);
    slot.parkHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::appliedMultiplier(&slot), 16);
}

void testAppliedLCapsToLiveDACMax() {
    quantap::sourcesink::Slot slot;
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 0;
    slot.settings.endpointRate = kPCMRate44100;
    slot.settings.dacMaxRateHz = 768000;
    slot.parkHz = kPCMRate44100;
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
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[3], quantapStartIngestOpStartRenderer);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[4], quantapStartIngestOpWaitTapDSP);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[6], quantapStartIngestOpListenStart);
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

} // namespace

int runSourceToSinkBeltPolicyTestsMore() {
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
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSourceToSinkBeltPolicyTestsMore() { return more_section::runSourceToSinkBeltPolicyTestsMore(); }
