#include "MixPlaybackBridge.h"

#include <cmath>
#include <limits>
#include "GridHuntListen.h"
#include "AudioDeadlinePolicy.h"
#include "NativeTestAssert.hpp"

namespace {

void testHALTransportWireless() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_transport_is_wireless(0x626C7565u), 1); // blue
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_transport_is_wireless(0x626C6561u), 1); // blea
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_transport_is_wireless(0x61697270u), 1); // airp
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_transport_is_wireless(0x75736220u), 0); // usb
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_transport_is_wireless(0u), 0);
}

void testHALRateMatches() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(kPCMRate48000, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(kPCMRate48000, 48000.4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(kPCMRate48000, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(kPCMRate48000, 48001.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(NAN, NAN), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(INFINITY, INFINITY), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(NAN, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_rate_matches(INFINITY, kPCMRate44100), 0);
}

void testHALLoopbackSortPreferred() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_sort_rank(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_sort_rank(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_sort_rank(0, 0), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_channels_preferred(2, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_channels_preferred(2, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_loopback_channels_preferred(0, 0), 0);
}

void testHALNameLoopbackClassify() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback(nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("Zoom Audio", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("zoom", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("Microsoft Teams Audio", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("Teams Audio Device", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("Philips Hue Sync", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("BlackHole 2ch", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_excluded_loopback("Quantap Virtual", 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_name_is_loopback_driver("BlackHole 2ch", "uid"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_name_is_loopback_driver("Other", "blackhole-uid"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_name_is_loopback_driver("Built-in", "builtin"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_name_is_loopback_driver("", ""), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole 16ch", "x", 16, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole 2ch", "x", 2, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole 16ch", "x", 2, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole 16ch", "2ch", 16, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole 2-ch", "x", 16, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("BlackHole", "2 ch uid", 16, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_loopback_is_preferred("Zoom", "blackhole", 2, 2), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_device_is_wireless("USB DAC", 0x75736220u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_device_is_wireless("AirPods Pro", 0x75736220u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_device_is_wireless("My Bluetooth Speaker", 0x75736220u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_device_is_wireless("USB DAC", 0x626C7565u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_builtin("USB DAC", 0x626C746Eu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_builtin("Studio Speakers", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_builtin("MacBook Pro Speakers", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_builtin("Built-in Output", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_wireless("Living Room AirPlay", 0x75736220u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_display("USB DAC", 0x68646D69u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_display("USB DAC", 0x64707274u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_display("HDMI", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_display("DisplayPort", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_is_display("USB DAC", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("USB DAC", 0x75736220u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("USB DAC", 0x68646D69u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("USB DAC", 0x626C7565u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("Mac mini Speakers", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_adopt_replacement(4, 1), 0);
}

} // namespace

void testLocalDACPackedSampleRateAndLane() {
    const double floor = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(1, kPCMRate705600, kPCMRate44100) == kPCMRate705600);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(0, kPCMRate705600, kPCMRate44100) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(1, 0.0, kPCMRate44100) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(1, floor - 1.0, kPCMRate48000) == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(1, floor, kPCMRate48000) == floor);
    QUANTAP_NATIVE_EXPECT(
        quantap_local_dac_packed_sample_rate(1, std::numeric_limits<double>::quiet_NaN(), kPCMRate44100) ==
        kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_packed_sample_rate(1, 96000.0, 0.0) == 96000.0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(kPCMRate44100, kPCMRate705600), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(705600.0, 705600.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(kPCMRate44100, 44100.4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(kPCMRate44100, 44101.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(kPCMRate44100, 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(0.0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_shows_lane_rate(floor - 1.0, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_shows_lane_rate(std::numeric_limits<double>::quiet_NaN(), 96000.0), 0);
}

void testLocalDACPipeBitDepthAndRingChannels() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_pipe_bit_depth(0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_pipe_bit_depth(16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_pipe_bit_depth(24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_ring_channels(0), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_ring_channels(1), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_ring_channels(2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_ring_channels(8), 8);
}

void testSoftwareVolumeRampAndFadeDefault() {
    QUANTAP_NATIVE_EXPECT(quantap_software_volume_ramp_seconds() == 0.02);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_fade_default_seconds() == 0.015);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_volume_handoff_delay_seconds() == 0.20);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_pcm_release_max_attempts() == 16);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_pcm_release_retry_seconds() == 0.05);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_physical_settle_poll_seconds() == 0.02);
}

void testTapShellWaitPlan() {
    double ioTimeout = -1.0;
    uint64_t ioPoll = 0, cadencePoll = 0;
    int rateAttempts = -1, slowLogMs = -1;
    quantap_tap_shell_wait_plan(
        &ioTimeout, &ioPoll, &cadencePoll, &rateAttempts, &slowLogMs);
    QUANTAP_NATIVE_EXPECT(ioTimeout == 90.0);
    QUANTAP_NATIVE_EXPECT(ioPoll == 250ull * 1000ull * 1000ull);
    QUANTAP_NATIVE_EXPECT(cadencePoll == 50ull * 1000ull * 1000ull);
    QUANTAP_NATIVE_EXPECT(rateAttempts == 40);
    QUANTAP_NATIVE_EXPECT(slowLogMs == 500);
}

void testLocalDACEndpointStoreMutation() {
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_endpoint_store_may_touch(1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_endpoint_store_may_touch(0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_endpoint_store_may_set(1, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_endpoint_store_may_set(1, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_endpoint_store_may_set(0, 1) == 0);
}

void testLocalDACOversampleArmMutation() {
    double mix = -1.0;
    int allow = -1;
    quantap_local_dac_oversample_arm_off_plan(0.0, &mix, &allow);
    QUANTAP_NATIVE_EXPECT(mix == 0.0);
    QUANTAP_NATIVE_EXPECT(allow == 0);
    quantap_local_dac_oversample_arm_off_plan(kPCMRate44100, &mix, &allow);
    QUANTAP_NATIVE_EXPECT(mix == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(allow == 0);
    quantap_local_dac_oversample_arm_off_plan(48000.4, &mix, &allow);
    QUANTAP_NATIVE_EXPECT(mix == quantap_sanitized_rate(48000.4, quantap_pcm_min_rate()));
    QUANTAP_NATIVE_EXPECT(allow == 0);
    mix = -1.0;
    allow = -1;
    quantap_local_dac_oversample_arm_on_plan(&mix, &allow);
    QUANTAP_NATIVE_EXPECT(mix == 0.0);
    QUANTAP_NATIVE_EXPECT(allow == 1);
}

void testMixCadenceWaitPollDecide() {
    QUANTAP_NATIVE_EXPECT(quantap_mix_cadence_wait_poll_nanoseconds() == 50ull * 1000ull * 1000ull);
    QUANTAP_NATIVE_EXPECT(quantap_mix_cadence_wait_poll(1, 1, 0, 0, 0) == quantapMixCadenceWaitAbort);
    QUANTAP_NATIVE_EXPECT(quantap_mix_cadence_wait_poll(0, 0, 0, 0, 0) == quantapMixCadenceWaitAbort);
    QUANTAP_NATIVE_EXPECT(
        quantap_mix_cadence_wait_poll(0, 1, 1, 0, 0) == quantapMixCadenceWaitYieldToHunt);
    QUANTAP_NATIVE_EXPECT(
        quantap_mix_cadence_wait_poll(0, 1, 0, 1, 0) == quantapMixCadenceWaitComplete);
    QUANTAP_NATIVE_EXPECT(
        quantap_mix_cadence_wait_poll(0, 1, 0, 0, 1) == quantapMixCadenceWaitComplete);
    QUANTAP_NATIVE_EXPECT(
        quantap_mix_cadence_wait_poll(0, 1, 0, 0, 0) == quantapMixCadenceWaitKeepWaiting);
}

void testCancelledWaitStepDecide() {
    QUANTAP_NATIVE_EXPECT(quantap_cancelled_wait_step(0) == quantapCancelledWaitProceed);
    QUANTAP_NATIVE_EXPECT(quantap_cancelled_wait_step(1) == quantapCancelledWaitStop);
}

void testMixCadenceWaitMissWhy() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate44100, kPCMRate44100, kPCMRate44100, 0, 0, 0.0),
        quantapMixCadenceMissIONotArmed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate44100, kPCMRate44100, kPCMRate44100, 1, 1, 0.0),
        quantapMixCadenceMissCadenceLost);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate44100, kPCMRate44100, 0.0, 0, 1, 0.0),
        quantapMixCadenceMissCadenceUnset);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate44100, kPCMRate48000, kPCMRate44100, 0, 1, 0.0),
        quantapMixCadenceMissMixNotAtWant);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate48000, kPCMRate48000, kPCMRate44100, 0, 1, 0.0),
        quantapMixCadenceMissTapBehind);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate44100, kPCMRate44100, kPCMRate48000, 0, 1, 0.0),
        quantapMixCadenceMissTapAhead);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_cadence_wait_miss_why(kPCMRate48000, kPCMRate48000, kPCMRate48000, 0, 1, kPCMRate44100),
        quantapMixCadenceMissTapBehind);
}

void testLocalDACIsRenderingRate() {
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_is_rendering_rate(0, kPCMRate44100, kPCMRate44100) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_is_rendering_rate(1, kPCMRate44100, kPCMRate44100) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_is_rendering_rate(1, kPCMRate44100, kPCMRate48000) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_local_dac_is_rendering_rate(1, 0.0, kPCMRate44100) == 0);
}

void testMixCadenceWaitBudgetPolls() {
    const double want = kPCMRate44100;
    const int need = quantap_grid_hunt_lock_confirm_needed(want);
    const double window = quantap_grid_hunt_cadence_window_seconds(want);
    const double expect = window * static_cast<double>(need > 0 ? need : 1);
    const double budget44 = quantap_mix_cadence_wait_budget_seconds(want);
    QUANTAP_NATIVE_EXPECT(budget44 == expect);
    QUANTAP_NATIVE_EXPECT(budget44 > 0.0);
    const double step =
        static_cast<double>(quantap_mix_cadence_wait_poll_nanoseconds()) / 1000000000.0;
    const int expectPolls = static_cast<int>(std::ceil(budget44 / step));
    const int polls44 = quantap_mix_cadence_wait_max_polls(want);
    QUANTAP_NATIVE_EXPECT(polls44 == (expectPolls > 1 ? expectPolls : 1));
    QUANTAP_NATIVE_EXPECT(polls44 >= 1);
    QUANTAP_NATIVE_EXPECT(
        quantap_mix_cadence_wait_budget_seconds(0.0) == budget44);
    QUANTAP_NATIVE_EXPECT(quantap_mix_cadence_wait_max_polls(0.0) == polls44);
    QUANTAP_NATIVE_EXPECT(quantap_mix_cadence_wait_max_polls(192000.0) >= 1);
}

namespace sub_MixPlaybackBridgeDevicePickPolicyTestsMore {
int runMixPlaybackBridgeDevicePickPolicyTestsMore();
}

QUANTAP_NATIVE_TEST(MixPlaybackBridgeDevicePickPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testHALTransportWireless();
    testHALRateMatches();
    testHALLoopbackSortPreferred();
    testHALNameLoopbackClassify();
    testLocalDACPackedSampleRateAndLane();
    testLocalDACPipeBitDepthAndRingChannels();
    testSoftwareVolumeRampAndFadeDefault();
    testTapShellWaitPlan();
    testLocalDACEndpointStoreMutation();
    testLocalDACOversampleArmMutation();
    testMixCadenceWaitPollDecide();
    testCancelledWaitStepDecide();
    testLocalDACIsRenderingRate();
    testMixCadenceWaitMissWhy();
    testMixCadenceWaitBudgetPolls();
    if (sub_MixPlaybackBridgeDevicePickPolicyTestsMore::runMixPlaybackBridgeDevicePickPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_MixPlaybackBridgeDevicePickPolicyTestsMore {
namespace {

void testLocalDACDSPOffGateDecide() {
    double rate = -1.0;
    int blocked = -1;
    quantap_local_dac_dsp_off_gated_rate(0.0, 0, kPCMRate44100, &rate, &blocked);
    QUANTAP_NATIVE_EXPECT(rate == 0.0);
    QUANTAP_NATIVE_EXPECT(blocked == 0);
    quantap_local_dac_dsp_off_gated_rate(kPCMRate705600, 1, kPCMRate44100, &rate, &blocked);
    QUANTAP_NATIVE_EXPECT(rate == 705600.0);
    QUANTAP_NATIVE_EXPECT(blocked == 0);
    quantap_local_dac_dsp_off_gated_rate(kPCMRate44100, 0, 0.0, &rate, &blocked);
    QUANTAP_NATIVE_EXPECT(rate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(blocked == 0);
    quantap_local_dac_dsp_off_gated_rate(kPCMRate705600, 0, kPCMRate44100, &rate, &blocked);
    QUANTAP_NATIVE_EXPECT(rate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(blocked == 1);
    quantap_local_dac_dsp_off_gated_rate(705600.0, 0, 0.0, &rate, &blocked);
    QUANTAP_NATIVE_EXPECT(rate == 705600.0);
    QUANTAP_NATIVE_EXPECT(blocked == 1);

    int followed = -1;
    quantap_local_dac_dsp_off_follow_pack_rate(kPCMRate705600, kPCMRate44100, 0, &rate, &followed);
    QUANTAP_NATIVE_EXPECT(rate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(followed == 1);
    quantap_local_dac_dsp_off_follow_pack_rate(kPCMRate44100, kPCMRate48000, 0, &rate, &followed);
    QUANTAP_NATIVE_EXPECT(rate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(followed == 0);
    quantap_local_dac_dsp_off_follow_pack_rate(kPCMRate705600, kPCMRate44100, 1, &rate, &followed);
    QUANTAP_NATIVE_EXPECT(rate == 705600.0);
    QUANTAP_NATIVE_EXPECT(followed == 0);
    quantap_local_dac_dsp_off_follow_pack_rate(705600.0, 0.0, 0, &rate, &followed);
    QUANTAP_NATIVE_EXPECT(rate == 705600.0);
    QUANTAP_NATIVE_EXPECT(followed == 0);
}

void testDSPPipeGenerationCommitDecide() {
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_prepare(3, 3, 0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_prepare(3, 3, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_prepare(3, 4, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_on(5, 5, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_on(5, 5, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_pipe_may_commit_on(5, 6, 1) == 0);
}

void testIdleLocalDACArmAndDSPToggleDefer() {
    const int claimRows[][4] = {
        {1, 0, 0, 1},
        {1, 1, 0, 1},
        {1, 0, 1, 1},
        {1, 1, 1, 1},
        {0, 0, 0, 0},
        {0, 1, 0, 1},
        {0, 0, 1, 1},
        {0, 1, 1, 1},
    };
    for (const auto& row : claimRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_idle_local_dac_arm_should_claim(row[0], row[1], row[2]), row[3]);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_idle_local_dac_arm_may_write_clock(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_idle_local_dac_arm_may_write_clock(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_toggle_live_buffer_should_defer_shrink(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_toggle_live_buffer_should_defer_shrink(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_toggle_live_buffer_should_defer_shrink(0, 1, 1), 0);
}

void testLocalDACDSPOffRefusePlan() {
    int mayEmit = 0;
    int emitBlock = 0;
    quantap_local_dac_dsp_off_refuse_plan(0, 0, 0, &mayEmit, &emitBlock);
    QUANTAP_NATIVE_EXPECT_EQ(mayEmit, 0);
    QUANTAP_NATIVE_EXPECT_EQ(emitBlock, 0);
    quantap_local_dac_dsp_off_refuse_plan(1, 0, 0, &mayEmit, &emitBlock);
    QUANTAP_NATIVE_EXPECT_EQ(mayEmit, 1);
    QUANTAP_NATIVE_EXPECT_EQ(emitBlock, 0);
    quantap_local_dac_dsp_off_refuse_plan(0, 1, 0, &mayEmit, &emitBlock);
    QUANTAP_NATIVE_EXPECT_EQ(mayEmit, 1);
    QUANTAP_NATIVE_EXPECT_EQ(emitBlock, 1);
    quantap_local_dac_dsp_off_refuse_plan(0, 0, 1, &mayEmit, &emitBlock);
    QUANTAP_NATIVE_EXPECT_EQ(mayEmit, 1);
    QUANTAP_NATIVE_EXPECT_EQ(emitBlock, 1);
}
} // namespace

int runMixPlaybackBridgeDevicePickPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testLocalDACDSPOffGateDecide();
    testDSPPipeGenerationCommitDecide();
    testIdleLocalDACArmAndDSPToggleDefer();
    testLocalDACDSPOffRefusePlan();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_MixPlaybackBridgeDevicePickPolicyTestsMore
