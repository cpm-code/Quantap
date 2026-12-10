#include "NativeTestAssert.hpp"
#include "DACAUHALDoor.h"
#include "OutputPolicyDoor.h"

#include <CoreAudio/AudioHardware.h>
#include "AudioDeadlinePolicy.h"

#include <cmath>

namespace {

void testRebuildAndLatch() {
    struct Row {
        int a;
        int b;
        int c;
        int d;
        int expect;
    };
    static constexpr Row kMode[] = {
        {1, 0, 1, 0, quantapDACAUHALRebuildAdoptInPlace},
        {1, 1, 1, 0, quantapDACAUHALRebuildNone},
        {1, 1, 0, 1, quantapDACAUHALRebuildNone},
        {1, 1, 1, 1, quantapDACAUHALRebuildAdoptInPlace},
    };
    for (const auto& row : kMode) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dac_auhal_volume_mode_switch(row.a, row.b, row.c, row.d), row.expect);
    }

    static constexpr Row kLatchRestart[] = {{1, 0, 0, 0, 1}, {0, 1, 0, 0, 1}, {0, 0, 0, 0, 0}};
    for (const auto& row : kLatchRestart) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_volume_latch_restarts_client(row.a, row.b), row.expect);
    }
    const int changed = quantapDACVolumeLatchPipeChanged;
    const int restarts = quantapDACVolumeLatchRestartsClient;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_volume_latch_plan(1, 24, 1, 24, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_volume_latch_plan(1, 24, 1, 24, 1), restarts);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_volume_latch_plan(0, 24, 1, 24, 0), changed | restarts);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_volume_latch_plan(1, 24, 1, 32, 0), changed | restarts);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(0), 0);
}

void testPhysicalAndSkip() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_physical_needs_restamp(0, 0, 24, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_physical_needs_restamp(1, 16, 24, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_physical_needs_restamp(1, 24, 24, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_physical_needs_restamp(1, 24, 24, 0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_clock_write_when_already_set(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_writes_clock_after_unit_stopped(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_writes_clock_after_unit_stopped(0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_adopt_stop_when_already_rendering(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_play_when_already_rendering(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_accepts_pcm_after_play(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_accepts_pcm_after_play(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_mute_stop_when_already_stopped(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_mute_stop_when_already_stopped(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_may_park_silent_resume(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_may_park_silent_resume(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_allows_soft_reopen_play(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_allows_soft_reopen_play(0), 0);
}

void testSettledAndInteger() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_settled_play_action(1, 1, 0, 0), quantapDACSettledOpenEgressOnly);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_settled_play_action(0, 1, 0, 0), quantapDACSettledSoftReopen);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_settled_play_action(0, 0, 1, 0), quantapDACSettledStaySilent);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_settled_play_action(0, 0, 0, 1), quantapDACSettledStaySilent);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_settled_play_action(0, 0, 0, 0), quantapDACSettledFullAdopt);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(0, 0), 1);

    const double minR = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_declined_usb_restart(1, 1, 0, 0, minR, minR), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_skips_declined_usb_restart(1, 1, 0, 0, kPCMRate705600, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_skips_declined_usb_restart(0, 1, 0, 0, 0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_clears_integer_decline(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_clears_integer_decline(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_clears_integer_decline_on_ready_commit(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_records_integer_decline(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_records_integer_decline(1, 1, 0), 0);
}

void testForceIntegerRetry() {
    struct Row {
        int a, b, c, d, e;
        double rate;
        int mul;
        double out;
        int expect;
    };
    static constexpr Row kRows[] = {
        {1, 1, 0, 0, 0, kPCMRate44100, 0, kPCMRate44100, 0},
        {1, 0, 1, 1, 0, kPCMRate44100, 0, kPCMRate44100, 0},
        {1, 0, 1, 0, 0, kPCMRate44100, 0, kPCMRate44100, 1},
        {1, 0, 0, 0, 0, kPCMRate44100, 2, kPCMRate44100, 0},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_dac_auhal_force_integer_retry(row.b, row.c, row.d, row.rate, row.mul, row.out),
            row.expect);
    }
}

void testIntegerRetryPlan() {
    const int go = quantapDACIntegerRetryClearDecline | quantapDACIntegerRetryForceRestart;
    const int align = go | quantapDACIntegerRetryAlignRing;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_integer_retry_plan(1, 1, 0, 0, 0, kPCMRate44100, 0, kPCMRate44100, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_integer_retry_plan(1, 0, 1, 1, 0, kPCMRate44100, 0, kPCMRate44100, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_integer_retry_plan(1, 0, 1, 0, 0, kPCMRate44100, 0, kPCMRate44100, kPCMRate44100, kPCMRate44100), go);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_integer_retry_plan(1, 0, 1, 0, 0, kPCMRate48000, 0, kPCMRate48000, kPCMRate44100, kPCMRate48000), align);
}

void testClaimAndPlay() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_dac_writes_clock(1, 1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_dac_writes_clock(0, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_dac_writes_clock(1, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_dac_writes_clock(1, 1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_dac_writes_clock(1, 0, 0, 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_claim_dac_stops_unit(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_claim_dac_stops_unit(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_volume_mode_may_restamp_physical(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_volume_mode_may_restamp_physical(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(0, 1, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(1, 1, 1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(1, 1, 1, 1, 0), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(1, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(1, 0, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_switch_restamp_action(1, 1, 1, 0, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_output_play(0, 1), quantapDACAUHALRebuildMintNewUnit);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_output_play(1, 1), quantapDACAUHALRebuildAdoptInPlace);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_output_play(1, 0), quantapDACAUHALRebuildMintNewUnit);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_loopback_start(1), quantapDACAUHALRebuildAdoptInPlace);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_loopback_start(0), quantapDACAUHALRebuildMintNewUnit);
}

void testDACVolumeModeDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_mode_resolved(0, 1, 0, 0), quantapDACVolumeModeSoftware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_mode_resolved(1, 0, 0, 0), quantapDACVolumeModeSoftware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_mode_resolved(1, 1, 1, 0), quantapDACVolumeModeSoftware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_mode_resolved(1, 1, 1, 1), quantapDACVolumeModeHardware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_mode_resolved(1, 1, 0, 0), quantapDACVolumeModeHardware);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mode_is_live(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mode_is_live(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mode_is_live(0, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_handoff(0, 1), quantapDACVolumeHandoffSoftwareToHardware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_handoff(1, 0), quantapDACVolumeHandoffHardwareToSoftware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_handoff(0, 0), quantapDACVolumeHandoffNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_handoff(1, 1), quantapDACVolumeHandoffNone);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_should_drop_session_pick(1, "a", 2, "a"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_should_drop_session_pick(1, "a", 1, "b"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_should_drop_session_pick(1, "a", 1, "a"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_should_drop_session_pick(0, "", 1, "a"), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_row(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_row(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_row(1, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_picker(0, 1), quantapDACVolumeModeHardware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_picker(1, 0), quantapDACVolumeModeHardware);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_picker(0, 0), quantapDACVolumeModeSoftware);
}

void testBalanceCommitDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_clamp(-80), -50);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_clamp(80), 50);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_clamp(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_clamp(-50), -50);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_clamp(50), 50);

    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_balance_pan_scalar(0) - 0.5f) < 1e-4f);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_balance_pan_scalar(-50) - 0.0f) < 1e-4f);
    QUANTAP_NATIVE_EXPECT(std::fabs(quantap_dac_balance_pan_scalar(50) - 1.0f) < 1e-4f);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_coalesce_ns(), 80000000ull);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_dac_balance_coalesce_seconds() - 0.08) < 1e-9);
    QUANTAP_NATIVE_EXPECT(quantap_dac_balance_coalesce_seconds() > 0.03);
    QUANTAP_NATIVE_EXPECT(quantap_dac_balance_coalesce_seconds() < 0.2);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_needs_commit(0, 10), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_needs_commit(10, 10), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_needs_commit(50, 80), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_balance_needs_commit(-50, 80), 1);
}

void testUnknownDACUSBWarning() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_warn(0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_warn(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_warn(1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_warn(1, 1, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_quiet_start(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_quiet_start(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_quiet_start(1, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_can_dont_warn_again(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_can_dont_warn_again(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_can_dont_warn_again(1, 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_remember(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_remember(1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_remember(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unknown_dac_should_remember(0, 1, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_allows_auto_select(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_allows_auto_select(0), 1);
}

void testCanStartTap() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(0, 0, 0, 0, 0, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 0, 0, 0, 0, 0, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(0, 1, 0, 0, 0, 0, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 0, 0, 0, 0, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 0, 0, 0, 0, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 0, 0, 1, 0, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 1, 0, 1, 0, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 1, 1, 1, 0, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 1, 1, 1, 0, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 0, 1, 0, 0, 1, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 0, 1, 0, 0, 1, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 0, 1, 0, 0, 1, 1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 1, 1, 0, 0, 1, 1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_output_policy_can_start_tap(1, 0, 1, 0, 1, 1, 1, 0, 0), 0);
}

} // namespace

int runDACAUHALDoorPolicyTestsMore();

QUANTAP_NATIVE_BELT(DACAUHALDoorPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testRebuildAndLatch();
    testPhysicalAndSkip();
    testSettledAndInteger();
    testForceIntegerRetry();
    testIntegerRetryPlan();
    testClaimAndPlay();
    testDACVolumeModeDecide();
    testUnknownDACUSBWarning();
    testCanStartTap();
    testBalanceCommitDecide();
    if (runDACAUHALDoorPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testVolumeWriteDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_chip_muted(0.0, 0, 0.005), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_chip_muted(0.01, 0, 0.005), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_chip_muted(0.01, 1, 0.005), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_write_plan(1, 0), quantapDACVolumeWritePlanVolumeMute);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_write_plan(0, 1), quantapDACVolumeWritePlanVolumeUnmute);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_write_plan(0, 0), quantapDACVolumeWritePlanVolume);
    // chipMuted wins over wasMuted
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_write_plan(1, 1), quantapDACVolumeWritePlanVolumeMute);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mute_needs_write(0, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mute_needs_write(1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mute_needs_write(1, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_mute_needs_write(1, 1, 0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_write(0, 0, -10), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_write(1, -10, -10), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_write(1, -10, -9.94f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_needs_write(1, -10, -9.96f), 0);

    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_dac_volume_bit_perfect_pcm_gain() - 1.0f) < 1e-6f);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_is_safe_to_release_pcm(0, 0, -10, 1.5f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_is_safe_to_release_pcm(1, -10, -10, 1.5f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_is_safe_to_release_pcm(1, -8, -10, 1.5f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_is_safe_to_release_pcm(1, -9, -10, 1.5f), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_hardware_volume_kind(0, 0, 1, 0), quantapDACHardwareVolumeKindNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_hardware_volume_kind(1, 1, 1, 0), quantapDACHardwareVolumeKindNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_hardware_volume_kind(1, 0, 1, 0), quantapDACHardwareVolumeKindUSBDAC);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_hardware_volume_kind(1, 0, 0, 1), quantapDACHardwareVolumeKindBuiltin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_hardware_volume_kind(1, 0, 0, 0), quantapDACHardwareVolumeKindDevice);
}

void testSilentAdoptTransaction() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_silent_switch_always_resume_accepting(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_silent_switch_settles_device_rate_before_resume(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_adopt_mutes_before_stop(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_adopt_settles_device_rate_before_start(), 1);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_dac_adopt_device_rate_settle_seconds() - 1.5) < 0.01);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_adopt_restores_playback_after_start(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_adopt_restores_playback_after_start(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_nests_integer_retry_inside_silent_switch(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_fades_software_gain_on_silent_resume(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_skips_restamp_when_clock_matched(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_heals_feature_unit_only_after_clock_write(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_heals_feature_unit_after_clock_write(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_adopt_heals_feature_unit_after_clock_write(1), 0);
}

} // namespace

int runDACAUHALDoorPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testVolumeWriteDecide();
    testSilentAdoptTransaction();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDACAUHALDoorPolicyTestsMore() { return more_section::runDACAUHALDoorPolicyTestsMore(); }
