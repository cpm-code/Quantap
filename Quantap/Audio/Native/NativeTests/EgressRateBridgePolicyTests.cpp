#include "NativeTestAssert.hpp"
#include "EgressRateBridge.h"
#include "DACDeadline.h"
#include "AudioDeadlinePolicy.h"

#include <cmath>

namespace {

void expectResolve(
    double wantHz,
    double mixHz,
    int dspOn,
    int multiplier,
    double expectHz,
    int expectSnapped) {
    double outHz = 0;
    int bits = 24;
    int ch = 2;
    int snapped = -1;
    quantap_egress_resolve(
        wantHz, 24, 2, mixHz, dspOn, multiplier, &outHz, &bits, &ch, &snapped);
    QUANTAP_NATIVE_EXPECT_NEAR(outHz, expectHz);
    QUANTAP_NATIVE_EXPECT_EQ(snapped, expectSnapped);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
}

void testEgressResolve() {
    struct Row {
        double want;
        double mix;
        int dsp;
        int mult;
        double expectHz;
        int snapped;
    };
    static constexpr Row kRows[] = {
        {kPCMRate705600, kPCMRate44100, 0, 1, kPCMRate44100, 1},
        {kPCMRate705600, kPCMRate44100, 1, 1, kPCMRate705600, 0},
        {kPCMRate96000, kPCMRate44100, 0, 1, kPCMRate96000, 0},
        {192000.0, 96000.0, 0, 1, 192000.0, 0},
        {kPCMRate352800, kPCMRate44100, 0, 1, kPCMRate44100, 1},
        {kPCMRate768000, kPCMRate48000, 0, 1, kPCMRate48000, 1},
        {kPCMRate88200, kPCMRate44100, 1, 1, kPCMRate88200, 0},
        {kPCMRate44100, kPCMRate44100, 1, 16, kPCMRate705600, 1},
        {kPCMRate705600, kPCMRate44100, 1, 16, kPCMRate705600, 0},
        {kPCMRate44100, kPCMRate44100, 1, 1, kPCMRate44100, 0},
    };
    for (const auto& row : kRows) {
        expectResolve(row.want, row.mix, row.dsp, row.mult, row.expectHz, row.snapped);
    }
}

void testEgressResolveReady() {
    double outHz = 0;
    int bits = 24;
    int ch = 2;
    int snapped = 0;
    quantap_egress_resolve_ready(
        kPCMRate192000, 24, 2, kPCMRate44100, kPCMRate44100, 0, 1, 1, &outHz, &bits, &ch, &snapped);
    QUANTAP_NATIVE_EXPECT_NEAR(outHz, kPCMRate44100);

    quantap_egress_resolve_ready(
        kPCMRate192000, 24, 2, kPCMRate44100, kPCMRate44100, 0, 0, 1, &outHz, &bits, &ch, &snapped);
    QUANTAP_NATIVE_EXPECT_NEAR(outHz, 192000.0);

    quantap_egress_resolve_ready(
        kPCMRate705600, 24, 2, kPCMRate705600, kPCMRate44100, 0, 1, 1, &outHz, &bits, &ch, &snapped);
    QUANTAP_NATIVE_EXPECT_NEAR(outHz, kPCMRate44100);

    quantap_egress_resolve_ready(
        kPCMRate96000, 24, 2, 0.0, kPCMRate44100, 0, 1, 1, &outHz, &bits, &ch, &snapped);
    QUANTAP_NATIVE_EXPECT_NEAR(outHz, 96000.0);
}

void testReadyOutputAndColdStart() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_ready_output_action(1, 0, 0), quantapReadyOutputIdleHint);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_ready_output_action(1, 0, 1), quantapReadyOutputPlayForce);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_ready_output_action(1, 1, 1), quantapReadyOutputPlaySoft);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_ready_output_action(0, 0, 1), quantapReadyOutputPlayForce);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_ready_output_action(0, 0, 0), quantapReadyOutputPlaySoft);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_must_forbid_cold_start(1, 705600.0, 705600.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_must_forbid_cold_start(1, kPCMRate705600, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_must_forbid_cold_start(0, 705600.0, 705600.0), 0);
}

void testWantAlreadyMatches() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_want_already_matches_resolve(
            kPCMRate44100, kPCMRate44100, 0, 1, 0, kPCMRate44100, 0, quantapDACClockProgram),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_want_already_matches_resolve(
            kPCMRate705600, kPCMRate44100, 0, 1, 1, kPCMRate44100, 1, quantapDACClockProgram),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_want_already_matches_resolve(
            kPCMRate44100, kPCMRate44100, 1, 16, 0, kPCMRate44100, 0, quantapDACClockProgram),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_want_already_matches_resolve(
            kPCMRate44100, kPCMRate44100, 0, 1, 0, kPCMRate44100, 0, quantapDACClockSkipReadyMatched),
        1);
}

void testClockDecisionAndMayProgram() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_clock_decision(
            quantapDACIOPhaseReady, 96000.0, 96000.0, 1,
            quantapDACDownstreamPresent, 0, 0),
        quantapDACClockSkipReadyMatched);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_clock_decision(
            quantapDACIOPhaseSettling, 96000.0, 96000.0, 0,
            quantapDACDownstreamPresent, 0, 0),
        quantapDACClockSkipSettlingSame);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_clock_decision(
            quantapDACIOPhaseReady, kPCMRate44100, kPCMRate44100, 0,
            quantapDACDownstreamPresent, kPCMRate44100, kPCMRate705600),
        quantapDACClockSkipMixPendingFinal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_clock_decision(
            quantapDACIOPhaseReady, kPCMRate44100, kPCMRate96000, 0,
            quantapDACDownstreamPresent, 0, 0),
        quantapDACClockProgram);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_may_program_egress(
            quantapDACIOPhaseSettling, 705600.0, 705600.0, 0, 0,
            quantapDACDownstreamPresent, kPCMRate44100, kPCMRate705600),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_may_program_egress(
            quantapDACIOPhaseReady, kPCMRate44100, kPCMRate705600, 0, 0,
            quantapDACDownstreamPresent, kPCMRate44100, kPCMRate705600),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dacio_should_skip_mix_pending_final(kPCMRate44100, kPCMRate44100, kPCMRate705600), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dacio_should_skip_mix_pending_final(kPCMRate44100, kPCMRate44100, kPCMRate44100), 0);
}

void testPhaseTransitionsAndGates() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dacio_after_mute_stop(), quantapDACIOPhaseReopening);

    int phase = -1;
    double target = -1;
    quantap_dacio_after_clock_program_began(96000.0, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseSettling);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 96000.0);

    quantap_dacio_after_settled(96000.0, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 96000.0);

    quantap_dacio_after_physical_settle(96000.0, 96000.0, 1, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    quantap_dacio_after_physical_settle(kPCMRate96000, kPCMRate44100, 1, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseSettling);
    quantap_dacio_after_physical_settle(96000.0, 0, 0, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseSettling);

    quantap_dacio_after_downstream_lost(&phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 0.0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dacio_already_settled(96000.0, 96000.0, quantapDACDownstreamPresent), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dacio_already_settled(96000.0, 96000.0, quantapDACDownstreamAbsent), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_park_silent_keep_auhal(
            quantapDACIOPhaseReady, 96000.0, quantapDACDownstreamPresent, 1),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_park_silent_keep_auhal(
            quantapDACIOPhaseSettling, 96000.0, quantapDACDownstreamPresent, 1),
        0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_mute_fade_on_pipe_adopt(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_mute_fade_on_pipe_adopt(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_fade_out_before_silent_hold(1, 0.1f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_should_fade_out_before_silent_hold(1, 0.0001f), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_may_restart_auhal(
            quantapDACIOPhaseSettling, 96000.0, 96000.0, 1, 1,
            quantapDACDownstreamPresent, 0, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dacio_may_restart_auhal(
            quantapDACIOPhaseReady, 96000.0, 96000.0, 0, 1,
            quantapDACDownstreamPresent, 0, 0),
        1);
}

void testDACIOPhaseLogicalStateOnDeadline() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    int phase = -1;
    double target = -1.0;
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 0.0);

    quantap_dac_deadline_io_phase_apply_mute_stop(deadline);
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReopening);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 0.0);

    quantap_dac_deadline_io_phase_apply_clock_program_began(deadline, 96000.0);
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseSettling);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 96000.0);

    quantap_dac_deadline_io_phase_apply_physical_settle(deadline, 96000.0, 96000.0, 1);
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 96000.0);

    quantap_dac_deadline_io_phase_apply_downstream_lost(deadline);
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReady);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 0.0);

    quantap_dac_deadline_destroy(deadline);
}

} // namespace

void testEgressSnapIsCoalesce() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_snap_is_coalesce(kPCMRate88200, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_snap_is_coalesce(kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_snap_is_coalesce(44100.4, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_snap_is_coalesce(44100.6, kPCMRate44100), 1);
}

int runEgressRateBridgePolicyTestsMore();

QUANTAP_NATIVE_TEST(EgressRateBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testEgressResolve();
    testEgressResolveReady();
    testReadyOutputAndColdStart();
    testWantAlreadyMatches();
    testClockDecisionAndMayProgram();
    testPhaseTransitionsAndGates();
    testDACIOPhaseLogicalStateOnDeadline();
    testEgressSnapIsCoalesce();
    if (runEgressRateBridgePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testEgressSessionPlayOrCoalesce() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_forces_program_when_ring_miss(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_forces_program_when_ring_miss(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_pending_os_final(kPCMRate44100, kPCMRate44100, kPCMRate705600), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_pending_os_final(kPCMRate705600, kPCMRate44100, kPCMRate705600), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_pending_os_final(kPCMRate44100, kPCMRate44100, kPCMRate44100), 0);
    int coalesceKind = -1;
    int forceReason = -1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_session_play_when_may_program_denied(
            kPCMRate44100, kPCMRate44100, kPCMRate705600, 1, 1, 1, &coalesceKind, &forceReason),
        quantapEgressSessionCoalesce);
    QUANTAP_NATIVE_EXPECT_EQ(coalesceKind, quantapEgressCoalescePendingOS);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_session_play_when_may_program_denied(
            kPCMRate705600, kPCMRate44100, kPCMRate705600, 1, 1, 1, &coalesceKind, &forceReason),
        quantapEgressSessionCoalesce);
    QUANTAP_NATIVE_EXPECT_EQ(coalesceKind, quantapEgressCoalesceOwnedR);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_session_play_when_may_program_denied(
            kPCMRate705600, kPCMRate44100, kPCMRate705600, 0, 1, 1, &coalesceKind, &forceReason),
        quantapEgressSessionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(forceReason, quantapEgressForceReasonClient);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_session_play_when_may_program_denied(
            kPCMRate705600, kPCMRate44100, kPCMRate705600, 1, 0, 1, &coalesceKind, &forceReason),
        quantapEgressSessionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(forceReason, quantapEgressForceReasonRendering);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_session_play_when_may_program_denied(
            kPCMRate705600, kPCMRate44100, kPCMRate705600, 1, 1, 0, &coalesceKind, &forceReason),
        quantapEgressSessionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(forceReason, quantapEgressForceReasonPhysical);

    int shouldPlay = 0;
    int pendingOS = 0;
    quantap_egress_session_play_or_coalesce(
        0,
        quantapDACIOPhaseReady,
        705600.0,
        705600.0,
        1,
        1,
        quantapDACDownstreamPresent,
        kPCMRate44100,
        705600.0,
        1,
        1,
        1,
        &shouldPlay,
        &pendingOS,
        &forceReason);
    QUANTAP_NATIVE_EXPECT_EQ(shouldPlay, 1);
    QUANTAP_NATIVE_EXPECT_EQ(forceReason, quantapEgressForceReasonNone);

    quantap_egress_session_play_or_coalesce(
        1,
        quantapDACIOPhaseSettling,
        705600.0,
        705600.0,
        0,
        0,
        quantapDACDownstreamPresent,
        kPCMRate44100,
        705600.0,
        1,
        1,
        1,
        &shouldPlay,
        &pendingOS,
        &forceReason);
    QUANTAP_NATIVE_EXPECT_EQ(shouldPlay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pendingOS, 0);

    quantap_egress_session_play_or_coalesce(
        1,
        quantapDACIOPhaseReady,
        kPCMRate44100,
        kPCMRate44100,
        1,
        1,
        quantapDACDownstreamPresent,
        kPCMRate44100,
        705600.0,
        1,
        1,
        1,
        &shouldPlay,
        &pendingOS,
        &forceReason);
    QUANTAP_NATIVE_EXPECT_EQ(shouldPlay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pendingOS, 1);

    quantap_egress_session_play_or_coalesce(
        1,
        quantapDACIOPhaseReady,
        705600.0,
        705600.0,
        1,
        0,
        quantapDACDownstreamPresent,
        kPCMRate44100,
        705600.0,
        0,
        1,
        1,
        &shouldPlay,
        &pendingOS,
        &forceReason);
    QUANTAP_NATIVE_EXPECT_EQ(shouldPlay, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pendingOS, 0);
    QUANTAP_NATIVE_EXPECT_EQ(forceReason, quantapEgressForceReasonClient);
}

} // namespace

int runEgressRateBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testEgressSessionPlayOrCoalesce();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runEgressRateBridgePolicyTestsMore() { return more_section::runEgressRateBridgePolicyTestsMore(); }
