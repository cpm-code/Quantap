#include "PlayPathFacts.h"
#include "MixClockWriteExecutionBridge.h"
#include "MixPlaybackBridge.h"
#include <limits>
#include "NativeTestAssert.hpp"
#include "PolicyTables.h"

namespace {

void testDSPEndpointReconcile() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(1, 1, 0, 0, 0, 0, 1, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_endpoint_reconcile_action(0, 1, 0, 0, 0, 0, 1, 0),
        quantapDSPEndpointRestoreOnFromStore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(0, 1, 0, 1, 0, 0, 1, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(0, 1, 0, 0, 1, 0, 1, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_endpoint_reconcile_action(1, 1, 1, 0, 0, 0, 1, 0),
        quantapDSPEndpointSessionOffPreserveStore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(0, 1, 1, 0, 0, 0, 1, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(0, 1, 0, 0, 0, 1, 1, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_endpoint_reconcile_action(0, 1, 0, 0, 0, 0, 0, 0), quantapDSPEndpointKeep);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_endpoint_reconcile_action(0, 1, 0, 0, 0, 0, 0, 1),
        quantapDSPEndpointRestoreOnFromStore);
}

void testEgressClockReason() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonHuntPlay), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonColdStart), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonPipeReadyOn), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonPipeReadyOff), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonReadyOutput), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_stays_silent(quantapEgressReasonVolumeWire), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonVolumeWire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonPipeReadyOff), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonPipeReadyOn), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonReadyOutput), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonHuntPlay), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_egress_clock_clock_only(quantapEgressReasonColdStart), 0);
}

void testLocalDACRetarget() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_should_stop_for_device_change(10, 20, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_should_stop_for_device_change(10, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_should_stop_for_device_change(0, 20, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_should_stop_for_device_change(10, 10, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_should_stop_for_device_change(10, 20, 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(0, kPCMRate48000, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(1, 100.0, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(1, kPCMRate48000, 100.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(1, kPCMRate48000, 48000.4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(1, kPCMRate48000, 48001.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_nominal_lags_pipe(1, kPCMRate44100, kPCMRate48000), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_may_reopen_clock_only(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_may_reopen_clock_only(1), 0);
}

void testDigitallySilentFade() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(1, 0, 0, 0.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(1, 1, 0, 1.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(1, 1, 10, 0.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(1, 1, 10, 1.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(0, 1, 10, 1.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_digitally_silent_with_fade(1, 0, 10, 1.0f), 1);
}

void testLocalDACEndpointVolume() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_apply(0, 0.5), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_apply(1, 0.0 / 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_apply(1, 1.0 / 0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_apply(1, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_apply(1, 0.5), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_write(0.5, 0.5), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_write(0.5, 0.5004), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_write(0.5, 0.5006), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_endpoint_volume_should_write(0.0, 1.0), 1);
}

void testLocalDACClockMatch() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_rate_matches_pipe(0.0, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_rate_matches_pipe(kPCMRate48000, 100.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_rate_matches_pipe(kPCMRate48000, 48000.4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_rate_matches_pipe(kPCMRate48000, 48001.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_rate_matches_pipe(kPCMRate44100, kPCMRate48000), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_format_matches(kPCMRate48000, 24, 2, 0, kPCMRate48000, 24, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_format_matches(kPCMRate48000, 24, 2, 0, 48000.4, 24, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_format_matches(kPCMRate48000, 24, 2, 0, 48001.0, 24, 2, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_format_matches(kPCMRate48000, 16, 2, 0, kPCMRate48000, 24, 2, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_format_matches(kPCMRate48000, 24, 2, 0, kPCMRate48000, 24, 2, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_ring_matches_play_format(
            0, kPCMRate48000, 24, 2, 0, kPCMRate48000, 24, 2, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_local_dac_ring_matches_play_format(1, kPCMRate48000, 24, 2, 0, 100.0, 24, 2, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_ring_matches_play_format(
            1, kPCMRate48000, 24, 2, 0, kPCMRate48000, 24, 2, 0),
        1);
}

void testDACRetargetGeneration() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_retarget_should_abort(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_retarget_should_abort(1, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_retarget_should_abort(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_retarget_should_abort(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_should_abort((uint64_t)-1, (uint64_t)-1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_should_abort((uint64_t)-1, 0, 0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobDeviceList, quantapDACRetargetJobDeviceList),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobDeviceList, quantapDACRetargetJobDACPick),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobDeviceList, quantapDACRetargetJobPipeRetarget),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobDACPick, quantapDACRetargetJobDeviceList),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobDACPick, quantapDACRetargetJobPipeRetarget),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobPipeRetarget, quantapDACRetargetJobDeviceList),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobPipeRetarget, quantapDACRetargetJobDACPick),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_retarget_supersedes(
            quantapDACRetargetJobPipeRetarget, quantapDACRetargetJobPipeRetarget),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_retarget_supersedes(-1, 0), 0);
}

} // namespace

int runMixPlaybackBridgePolicyTestsMore();

QUANTAP_NATIVE_TEST(MixPlaybackBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testDSPEndpointReconcile();
    testEgressClockReason();
    testLocalDACRetarget();
    testDigitallySilentFade();
    testLocalDACEndpointVolume();
    testLocalDACClockMatch();
    testDACRetargetGeneration();
    int failures = quantap::native_test::failureCount() - start;
    if (runMixPlaybackBridgePolicyTestsMore() != 0) return 1;
    return failures;
}

namespace more_section {

namespace {

void testWriteMixClockRefreshNominalDecide() {
    struct Row {
        int path;
        int match;
        int hasDevice;
        int mayRefresh;
        int expect;
    };
    static constexpr Row kRows[] = {
        {quantapMixPathDisplayTimer, 1, 1, 0, 0},
        {quantapMixPathDisplayTimer, 1, 0, 0, 1},
        {quantapMixPathDisplayTimer, 1, 1, 1, 1},
        {quantapMixPathStartIngest, 1, 1, 0, 1},
        {0, 0, 1, 0, 1},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_write_mix_clock_may_refresh_nominal(
                row.path, row.match, row.hasDevice, row.mayRefresh),
            row.expect);
    }
}

} // namespace

int runMixPlaybackBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testWriteMixClockRefreshNominalDecide();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runMixPlaybackBridgePolicyTestsMore() { return more_section::runMixPlaybackBridgePolicyTestsMore(); }
