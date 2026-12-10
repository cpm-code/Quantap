#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateDoor.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeCommitDispatchDoor.h"
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "ReadyOutputSession.h"
#include "PipeModeExecApply.h"
#include "PipeModeHopSession.h"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "NativeTestAssert.hpp"

namespace {

void testPipeModeExecPerformKindPredicates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_step(quantapPipeModeExecHostStepWaitSource), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_duty(quantapPipeModeExecHostDutyLogCommit), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_duty(quantapPipeModeExecHostStepMuteDone), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(quantapPipeModeExecHostStepMuteDone),
                             quantapHostPipePerformFamilyPipeModeExec);
}

void testHostPerformAndSampleRoutedGates() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_session_perform_routed(quantapPipeMuteSwitchHostHoldSilent), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_session_perform_routed(886), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_routed(quantapHostSamplePipelineHTTP), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_routed(999), 0);
}

void testHostSampleKindMapsToPerformFamily() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_family(quantapHostSamplePipeModeExecPrepare),
        quantapHostPipePerformFamilyPipeModeExec);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_family(quantapHostSamplePrepareTail),
        quantapHostPipePerformFamilyDSPPrepareCommit);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_family(999), quantapHostPipePerformFamilyUnknown);
}

void testSwiftNoOpPerformPredicates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyPipeMuteSwitch), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyReadyOutput), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyDSPTapClockAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyPipeReadyHandoff), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyEgress), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(quantapHostPipePerformFamilyPackedPipeRebuild), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeMuteSwitchHostFadeThenWipe), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPackedPipeRebuildHostAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPackedPipeRebuildHostAssignFormat), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPackedPipeRebuildHostApplyEffect), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapDSPPrepareCommitHostApplyEffect), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapDSPMultiplierHostApplyEffect), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostApplyEffect), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeModeHopHostApplyEffect), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeModeExecHostApplyPlan), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeReadyHandoffHostWaitDAC), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeReadyHandoffHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeReadyHandoffHostMonitoring), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeReadyHandoffHostReenter), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapReadyOutputHostAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostRebuild), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostLog), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostResolve), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapPipeCommitHostSample), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_action_is_swift_no_op(quantapReadyOutputHostHoldPlay), 1);
    for (int32_t noOp : {
             static_cast<int32_t>(quantapPipeCommitHostReconfigure),
             static_cast<int32_t>(quantapPipeCommitHostCommitPacked),
             static_cast<int32_t>(quantapPipeCommitHostNoteDefer),
             static_cast<int32_t>(quantapPipeCommitHostReenter),
             static_cast<int32_t>(quantapPipeCommitHostAssert),
             static_cast<int32_t>(quantapDSPPrepareCommitHostLogAbort),
             static_cast<int32_t>(quantapDSPPrepareCommitHostRestoreAbort),
             static_cast<int32_t>(quantapDSPPrepareCommitHostCommit),
             static_cast<int32_t>(quantapDSPMultiplierHostLog),
             static_cast<int32_t>(quantapPackedPipeRebuildHostReconfigure),
             static_cast<int32_t>(quantapPackedPipeRebuildHostDiscontinuity),
             static_cast<int32_t>(quantapPackedPipeRebuildHostLog),
             static_cast<int32_t>(quantapDSPTapClockAdoptHostMarkInFlight),
             static_cast<int32_t>(quantapDSPTapClockAdoptHostLog),
             static_cast<int32_t>(quantapDSPTapClockAdoptHostReconfigure),
             static_cast<int32_t>(quantapDSPTapClockAdoptHostClearInFlight),
             static_cast<int32_t>(quantapPipeModeExecHostStepMuteDone),
             static_cast<int32_t>(quantapPipeModeExecHostStepWaitSource),
             static_cast<int32_t>(quantapPipeModeExecHostStepRestoreReady),
             static_cast<int32_t>(quantapPipeModeExecHostStepPrepareOff),
             static_cast<int32_t>(quantapPipeModeExecHostStepPrepareOn),
             static_cast<int32_t>(quantapEgressHostLog),
             static_cast<int32_t>(quantapEgressHostNoteFinal),
             static_cast<int32_t>(quantapEgressHostHold),
             static_cast<int32_t>(quantapEgressHostHog),
             static_cast<int32_t>(quantapEgressHostRefresh),
             static_cast<int32_t>(quantapEgressHostHint),
             static_cast<int32_t>(quantapEgressHostGate),
         }) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_action_is_swift_no_op(noOp), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(noOp), -1);
    }
}

void testHostPipeSwiftDispatchIndices() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSamplePrepareMay),
        quantapHostPipeSampleDispatchPrepareMay);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSamplePrepareTail), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSamplePipeModeExec), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSamplePipeModeExecPrepare), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(999), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPackedPipeRebuildHostAssignFormat), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapPackedPipeRebuildHostApplyEffect),
        quantapHostPipePerformDispatchPackedPipeRebuild);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPipeModeExecHostDutyLogCommit), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPipeModeExecHostApplyPlan), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPipeModeHopHostUpdateProfile), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPipeModeHopHostApplyEffect), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_swift_dispatch_index(quantapPipeModeExecHostStepMuteDone), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapPipeMuteSwitchHostFadeThenWipe), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapDSPPrepareCommitHostApplyChain), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapDSPPrepareCommitHostApplyEffect),
        quantapHostPipePerformDispatchDSPPrepareCommit);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapDSPMultiplierHostClamp), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapDSPMultiplierHostApplyEffect),
        quantapHostPipePerformDispatchDSPMultiplier);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapPipeCommitHostAdoptMix), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_swift_dispatch_index(quantapPipeCommitHostApplyEffect),
        quantapHostPipePerformDispatchPipeCommit);
    // Retired remembered-chain (270–284) and clamp (521–524) duty ranges stay unrouted.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(275), quantapHostPipePerformFamilyUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(522), quantapHostPipePerformFamilyUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSampleReadyOutput), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantapHostPipeSampleDispatchCount, 14);
    QUANTAP_NATIVE_EXPECT_EQ(quantapHostPipePerformDispatchCount, 6);
}

void testHostPipeSampleExpectedKindForFamily() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_expected_kind_for_family(quantapHostPipePerformFamilyPipeMuteSwitch),
        quantapHostSampleMuteSwitch);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_expected_kind_for_family(quantapHostPipePerformFamilyDSPPrepareCommit),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_expected_kind_for_family(quantapHostPipePerformFamilyUnknown), 0);
}

void testHostPipeSampleVariantInFamily() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_variant_in_family(quantapHostSamplePrepareMay),
        quantapHostPipeSampleVariantPrepareMay);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_variant_in_family(quantapHostSamplePrepareTail),
        quantapHostPipeSampleVariantPrepareTail);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_variant_in_family(quantapHostSampleRestore),
        quantapHostPipeSampleVariantAuxRestore);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_variant_in_family(-1), quantapHostPipeSampleVariantUnknown);
}

void testHostPipePerformPipeModeExecLane() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_pipe_mode_exec_lane(quantapPipeModeExecHostDutyLogCommit), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_pipe_mode_exec_lane(quantapPipeModeExecHostStepMuteDone), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_pipe_mode_exec_lane(0), -1);
}

void testHostPerformRangesDoNotOverlap() {
    const int32_t probeIds[] = {101, 110, 190, 886, 899, 900, 906, 918, 922, 961};
    for (int32_t action : probeIds) {
        const int32_t family = quantap_host_pipe_perform_family(action);
        if (action == 101 || action == 110 || action == 886 || action == 899) {
            QUANTAP_NATIVE_EXPECT_EQ(family, quantapHostPipePerformFamilyUnknown);
            continue;
        }
        QUANTAP_NATIVE_EXPECT(family != quantapHostPipePerformFamilyUnknown);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HostPipeCommitPerformRoutePolicyTests) {
    testPipeModeExecPerformKindPredicates();
    testHostPerformAndSampleRoutedGates();
    testHostSampleKindMapsToPerformFamily();
    testSwiftNoOpPerformPredicates();
    testHostPipeSwiftDispatchIndices();
    testHostPipeSampleExpectedKindForFamily();
    testHostPipeSampleVariantInFamily();
    testHostPipePerformPipeModeExecLane();
    testHostPerformRangesDoNotOverlap();
}
