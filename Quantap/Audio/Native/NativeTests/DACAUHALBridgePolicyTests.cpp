#include "NativeTestAssert.hpp"
#include "DACAUHALBridge.h"
#include "OutputPolicyBridge.h"

#include <CoreAudio/AudioHardware.h>
#include "AudioDeadlinePolicy.h"

#include <cmath>

namespace {

void testLiveDACAUHALPolicies() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_want_integer_client(0, 0), 1);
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

int runDACAUHALBridgePolicyTestsMore();

QUANTAP_NATIVE_TEST(DACAUHALBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testLiveDACAUHALPolicies();
    testDACVolumeModeDecide();
    testUnknownDACUSBWarning();
    testCanStartTap();
    testBalanceCommitDecide();
    if (runDACAUHALBridgePolicyTestsMore() != 0) return 1;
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

} // namespace

int runDACAUHALBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testVolumeWriteDecide();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDACAUHALBridgePolicyTestsMore() { return more_section::runDACAUHALBridgePolicyTestsMore(); }
