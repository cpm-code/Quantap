#include "HostPipeSamplePolicyBridge.h"
#include "RendererCapabilitiesBridge.h"
#include "GridSessionBridge.h"
#include "PipeModeBridge.h"
#include "PolicyTables.h"
#include "TrackRateNotify.h"
#include "NativeTestAssert.hpp"

#include <cmath>

namespace {

void testFadeThenWipeFlag() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_fade_then_wipe_flag(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_fade_then_wipe_flag(1), 0);
}

void testLifecycleBlocksMatchesTapPolicy() {
    QuantapTapLifeSnap busy{};
    busy.tapHALBusy = 1;
    busy.tapInstalled = 1;
    const int wait =
        quantap_tap_lifecycle_action(quantapTapEventDSPPipeChange, busy);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_lifecycle_blocks(wait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_lifecycle_blocks(quantapTapActionIngestOnly), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_lifecycle_blocks(quantapTapActionDestroy), 1);
}

void testPackedPipeMixLiveUSBSets() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_mix_live_usb_sets(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_mix_live_usb_sets(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_rebuild_mix_live_usb_sets(0, 1), 0);
}

void testPipeModeHopSamplePolicy() {
    QuantapPipeModeHopSamplePolicyIn in{};
    in.huntPhase = quantapTrackRatePhaseIdle;
    in.streaming = 1;
    QuantapPipeModeHopSamplePolicyOut out{};
    quantap_pipe_mode_hop_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.holdsReadyUSB, 1);
}

void testPipeReadyHandoffInitialPolicy() {
    QuantapPipeReadyHandoffInitialPolicyIn in{};
    in.huntPhase = quantapTrackRatePhaseHunting;
    in.streaming = 1;
    in.dacLive = 1;
    QuantapPipeReadyHandoffInitialPolicyOut out{};
    quantap_pipe_ready_handoff_initial_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.present, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.holdsReadyUnmute, 1);
    in.huntPhase = quantapTrackRatePhasePlaying;
    quantap_pipe_ready_handoff_initial_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.holdsReadyUnmute, 0);
}

void testPackedPipeSamplePolicyFill() {
    QuantapPackedPipeRebuildSamplePolicyIn in{};
    in.life.tapInstalled = 1;
    in.usesLocalDAC = 1;
    in.isExclusive = 0;
    in.isLive = 0;
    in.huntPhase = quantapTrackRatePhaseIdle;
    in.streaming = 1;
    in.digitallySilent = 0;
    QuantapPackedPipeRebuildSamplePolicyOut out{};
    quantap_packed_pipe_rebuild_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.lifecycleBlocks, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.idleShouldClaim, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayWriteClock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.fadeThenWipe, 1);

    in.huntPhase = quantapTrackRatePhasePlaying;
    in.streaming = 0;
    in.digitallySilent = 1;
    quantap_packed_pipe_rebuild_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayWriteClock, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.fadeThenWipe, 0);
}

void testPipeCommitSamplePolicy() {
    QuantapPipeCommitSamplePolicyIn in{};
    in.pipeHz = kPCMRate44100;
    in.minRate = kPCMRate44100;
    in.pipeMatchesOutput = 1;
    in.dacEngaged = 0;
    QuantapPipeCommitSamplePolicyOut out{};
    quantap_pipe_commit_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.pipeHzOk, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.needsRebuild, 0);
    in.pipeMatchesOutput = 0;
    quantap_pipe_commit_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.needsRebuild, 1);
    in.pipeMatchesOutput = 1;
    in.dacEngaged = 1;
    in.clockMatchesPlayRate = 0;
    quantap_pipe_commit_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.needsRebuild, 1);
}

void testAlwaysBitPipeSamplePolicyFill() {
    QuantapDSPAlwaysBitPipeSamplePolicyIn in{};
    in.kind = quantapDSPAlwaysBitPipeKind24;
    in.wantOn = 1;
    in.always24 = 0;
    in.always32 = 1;
    in.dspOn = 1;
    in.bitExactDiagnostic = 1;
    in.isPreview = 0;
    QuantapDSPAlwaysBitPipeSamplePolicyOut out{};
    quantap_dsp_always_bit_pipe_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.blocked, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.isPreview, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.otherOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.unchanged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.rebuilds, quantap_dsp_always_bit_pipe_rebuilds(1, 1));

    in.kind = quantapDSPAlwaysBitPipeKind32;
    in.wantOn = 1;
    in.always32 = 1;
    in.always24 = 0;
    in.bitExactDiagnostic = 0;
    in.isPreview = 1;
    quantap_dsp_always_bit_pipe_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.blocked, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.isPreview, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.otherOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.unchanged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.rebuilds, quantap_dsp_always_bit_pipe_rebuilds(0, 1));
}

void testMultiplierModeSamplePolicyFill() {
    QuantapDSPMultiplierModeSamplePolicyIn in{};
    in.requestedMode = 99;
    in.currentMode = 4;
    in.isPreview = 0;
    QuantapDSPMultiplierModeSamplePolicyOut out{};
    quantap_dsp_multiplier_mode_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.clamped, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.changed, 1);
    in.requestedMode = 1;
    in.currentMode = 0;
    in.isPreview = 0;
    quantap_dsp_multiplier_mode_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.clamped, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.changed, 1);
    in.requestedMode = 4;
    in.currentMode = 4;
    quantap_dsp_multiplier_mode_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.changed, 0);
    in.isPreview = 1;
    quantap_dsp_multiplier_mode_sample_policy_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.isPreview, 1);
}

void testLocalDACEndpointPrefsDecideAllBranches() {
    QuantapLocalDACEndpointPrefsPlanOut out{};
    quantap_local_dac_endpoint_prefs_decide(nullptr, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noop, 1);

    QuantapLocalDACEndpointPrefsSamplePolicyIn in{};
    in.usesLocalDAC = 1;
    in.hasRow = 1;
    in.rowHasWire = 1;
    in.rowWireBits = 32;
    in.advertisedBits[0] = 24;
    in.advertisedCount = 1;
    in.packedPipeBits = 24;
    in.currentWire = 0;
    in.rowHasMode = 1;
    in.rowMode = 4;
    in.currentMode = 0;
    in.rowHasBits = 1;
    in.rowBits = 24;
    in.currentBits = 0;
    in.rowHasVolume = 1;
    in.rowVolume = 0.75;
    in.currentVolume = 0.25;
    in.safetyPercent = 60;
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeWire, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.nextWire, 24);
    QUANTAP_NATIVE_EXPECT_EQ(out.wireWidthBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeMode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.nextMode, 4);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeBits, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.nextBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeVolume, 1);
    QUANTAP_NATIVE_EXPECT(out.clampedVolume == 0.6);

    in.safetyPercent = 80;
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT(out.clampedVolume == 0.75);

    in.rowHasMode = 1;
    in.rowMode = 1;
    in.currentMode = 0;
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeMode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.nextMode, 1);

    in.rowVolume = 0.95;
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT(out.clampedVolume == 0.8);

    in.safetyPercent = 100;
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT(out.clampedVolume == 0.95);

    QuantapLocalDACEndpointPrefsSamplePolicyIn seedIn{};
    seedIn.usesLocalDAC = 1;
    seedIn.hasRow = 0;
    seedIn.hasGlobalDSP = 1;
    seedIn.globalDSP = 1;
    quantap_local_dac_endpoint_prefs_decide(&seedIn, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.seedRow, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.seedDSPEnabled, 1);

    seedIn.hasGlobalDSP = 0;
    seedIn.sessionDSP = 0;
    quantap_local_dac_endpoint_prefs_decide(&seedIn, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.seedRow, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.seedDSPEnabled, 0);
}

void testLocalDACEndpointPacked32WithoutAdvertised24() {
    QuantapLocalDACEndpointPrefsSamplePolicyIn in{};
    in.usesLocalDAC = 1;
    in.isPreview = 0;
    in.hasRow = 1;
    in.rowHasBits = 1;
    in.rowBits = 24;
    in.advertisedBits[0] = 32;
    in.advertisedBits[1] = 16;
    in.advertisedCount = 2;
    in.packedPipeBits = 32;
    in.currentBits = 0;
    in.currentWire = 24;
    QuantapLocalDACEndpointPrefsPlanOut out{};
    quantap_local_dac_endpoint_prefs_decide(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.writeBits, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.nextBits, 24);
}

void testAlwaysBitPipeDecideAllBranches() {
    QuantapDSPAlwaysBitPipePlanOut plan{};
    quantap_dsp_always_bit_pipe_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.blocked, 1);

    QuantapDSPAlwaysBitPipeSamplePolicyIn in{};
    in.kind = quantapDSPAlwaysBitPipeKind24;
    in.wantOn = 1;
    in.always24 = 0;
    in.always32 = 1;
    in.dspOn = 0;
    in.isPreview = 0;
    quantap_dsp_always_bit_pipe_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.blocked, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clearAlways32, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writeClearPrefs, 1);
    QUANTAP_NATIVE_EXPECT(plan.clearLog[0] != '\0');
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyMain, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.is24, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writeMainPrefs, 1);
    QUANTAP_NATIVE_EXPECT(plan.mainLog[0] != '\0');
    QUANTAP_NATIVE_EXPECT_EQ(plan.rebuilds, 1);

    in.kind = quantapDSPAlwaysBitPipeKind32;
    in.always24 = 1;
    in.always32 = 1;
    quantap_dsp_always_bit_pipe_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.clearAlways24, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.applyMain, 0);
}

} // namespace

int runHostPipeSamplePolicyBridgePolicyTestsMore();

QUANTAP_NATIVE_TEST(HostPipeSamplePolicyBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testFadeThenWipeFlag();
    testLifecycleBlocksMatchesTapPolicy();
    testPackedPipeMixLiveUSBSets();
    testPipeModeHopSamplePolicy();
    testPipeReadyHandoffInitialPolicy();
    testPackedPipeSamplePolicyFill();
    testPipeCommitSamplePolicy();
    testAlwaysBitPipeSamplePolicyFill();
    testMultiplierModeSamplePolicyFill();
    testLocalDACEndpointPrefsDecideAllBranches();
    testLocalDACEndpointPacked32WithoutAdvertised24();
    testAlwaysBitPipeDecideAllBranches();
    if (runHostPipeSamplePolicyBridgePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testDSPOutputBitsDecideAllBranches() {
    QuantapDSPOutputBitsPlanOut plan{};
    quantap_dsp_output_bits_decide(nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);

    QuantapDSPOutputBitsSamplePolicyIn in{};
    in.kind = quantapDSPOutputBitsKindFollow;
    in.followsSink = 1;
    quantap_dsp_output_bits_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 1);

    in.kind = quantapDSPOutputBitsKindHandoff;
    in.followsSink = 1;
    in.dspOn = 1;
    in.liveBits = 32;
    quantap_dsp_output_bits_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.handoffOnly, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rebuilds, 1);
    QUANTAP_NATIVE_EXPECT(plan.rebuildReason[0] != '\0');

    in.kind = quantapDSPOutputBitsKindSet;
    in.rendererMax = 32;
    in.pickBits = 32;
    in.currentBits = 24;
    in.advertisedHas32 = 1;
    in.wireFollowsInput = 0;
    in.physicalIs32 = 0;
    in.followsSink = 0;
    quantap_dsp_output_bits_decide(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.noop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.nextBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(plan.afterLiveBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(plan.writePrefs, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.widenWire, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.rebuilds, 1);
    QUANTAP_NATIVE_EXPECT(plan.logLine[0] != '\0');
}

void testAlwaysBitPipeRebuildsPolicy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_always_bit_pipe_rebuilds(1, 0), quantap_packed_always24_rebuilds(0));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_always_bit_pipe_rebuilds(0, 1), quantap_packed_always32_rebuilds(1));
}

void testGridHuntAndDACEngagedSamplePolicy() {
    int32_t hunt = -1;
    int32_t play = -1;
    int32_t handoff = -1;
    quantap_host_pipe_grid_hunt_session_fill(
        quantapTrackRatePhasePlaying, &hunt, &play, &handoff);
    QUANTAP_NATIVE_EXPECT_EQ(play, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_dac_engaged_from_flags(0, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_target_rate_ok(kPCMRate44100, kPCMRate44100), 1);
}

void testHandoffReenterSamplePolicy() {
    int32_t holds = -1;
    quantap_pipe_ready_handoff_reenter_sample_fill(quantapTrackRatePhaseHunting, &holds);
    QUANTAP_NATIVE_EXPECT_EQ(holds, quantap_grid_session_holds_until_lock(quantapTrackRatePhaseHunting));
}

} // namespace

int runHostPipeSamplePolicyBridgePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testDSPOutputBitsDecideAllBranches();
    testAlwaysBitPipeRebuildsPolicy();
    testGridHuntAndDACEngagedSamplePolicy();
    testHandoffReenterSamplePolicy();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runHostPipeSamplePolicyBridgePolicyTestsMore() { return more_section::runHostPipeSamplePolicyBridgePolicyTestsMore(); }
