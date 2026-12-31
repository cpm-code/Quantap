#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeCommitDispatchBridge.h"
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "ReadyOutputSession.h"
#include "PipeModeExecApply.h"
#include "PipeModeHopSession.h"
#include "PipeMuteSwitchSession.h"
#include "GridHuntInternal.hpp"
#include "PipeReadyHandoffSession.h"
#include "NativeTestAssert.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

void testPipeModeExecPerformKindPredicates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_step(quantapPipeModeExecHostStepWaitSource), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_duty(quantapPipeModeExecHostDutyLogCommit), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_is_pipe_mode_exec_duty(quantapPipeModeExecHostStepMuteDone), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(quantapPipeModeExecHostStepMuteDone),
                             kHostPipePerformFamilyPipeModeExec);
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
        kHostPipePerformFamilyPipeModeExec);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_family(quantapHostSamplePrepareTail),
        kHostPipePerformFamilyDSPPrepareCommit);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_family(999), kHostPipePerformFamilyUnknown);
}

void testSwiftNoOpPerformPredicates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyPipeMuteSwitch), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyReadyOutput), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyDSPTapClockAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyPipeReadyHandoff), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyEgress), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_perform_family_is_swift_no_op(kHostPipePerformFamilyPackedPipeRebuild), 0);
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
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(275), kHostPipePerformFamilyUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_perform_family(522), kHostPipePerformFamilyUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_swift_dispatch_index(quantapHostSampleReadyOutput), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantapHostPipeSampleDispatchCount, 14);
    QUANTAP_NATIVE_EXPECT_EQ(quantapHostPipePerformDispatchCount, 6);
}

void testHostPipeSampleExpectedKindForFamily() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_expected_kind_for_family(kHostPipePerformFamilyPipeMuteSwitch),
        quantapHostSampleMuteSwitch);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_expected_kind_for_family(kHostPipePerformFamilyDSPPrepareCommit),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_expected_kind_for_family(kHostPipePerformFamilyUnknown), 0);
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

void testPublishedMultiplierSampleKeepsTakenMusic() {
    QuantapDSPMultiplierSampleEnableIn enable{};
    enable.sessionOn = 1;
    QuantapDSPMultiplierApplySampleIn apply{};
    apply.musicHz = 44'100.0;
    apply.modeTyped = 1;
    apply.currentMultiplier = 1;
    quantap_host_pipe_publish_multiplier(0, 44'100.0, 16, 2, &enable, &apply);
    quantap_dsp_multiplier_apply(nullptr, 96'000.0, 24, 2, 0);
    QuantapDSPMultiplierSession session{};
    session.op = quantapDSPMultiplierHostSampleApply;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_from_published(nullptr, quantapHostSampleDSPMultiplier, &session), 1);
    double hz = 0;
    int32_t bits = 0;
    int32_t channels = 0;
    int32_t reconfigure = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_copy_multiplier_music(&hz, &bits, &channels, &reconfigure), 1);
    QUANTAP_NATIVE_EXPECT(hz == 96'000.0);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(channels, 2);
    QuantapDSPMultiplierSession again{};
    again.op = quantapDSPMultiplierHostSampleApply;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_from_published(nullptr, quantapHostSampleDSPMultiplier, &again), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_copy_multiplier_music(&hz, &bits, &channels, &reconfigure), 1);
    QUANTAP_NATIVE_EXPECT(hz == 96'000.0);
    quantap_host_pipe_publish_multiplier(0, 0, 0, 0, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_copy_multiplier_music(&hz, &bits, &channels, &reconfigure), 0);
}

void testPublishedHostSampleFillsRestoreFacts() {
    QuantapRestoreFacts published{};
    published.huntPhase = 3;
    published.streaming = 1;
    published.gain = 0.5f;
    quantap_host_pipe_publish_restore(&published);
    QuantapRestoreFacts copied{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_from_published(nullptr, quantapHostSampleRestore, &copied), 1);
    QUANTAP_NATIVE_EXPECT_EQ(copied.huntPhase, 3);
    QUANTAP_NATIVE_EXPECT_EQ(copied.streaming, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(copied.gain, 0.5f);
    quantap_host_pipe_publish_restore(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_sample_from_published(nullptr, quantapHostSampleRestore, &copied), 0);
}

void testPublishedHostSampleFillsPrepareMuteAndReady() {
    QuantapHostPipePrepareMayFacts may{};
    may.currentGeneration = 7;
    may.sessionDSPOn = 1;
    quantap_host_pipe_publish_prepare_may(&may);
    QuantapDSPPrepareCommitSession prepare{};
    prepare.kind = quantapDSPPrepareCommitKindOn;
    prepare.jobGeneration = 7;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePrepareMay, &prepare), 1);
    QUANTAP_NATIVE_EXPECT_EQ(prepare.currentGeneration, (uint64_t)7);
    QUANTAP_NATIVE_EXPECT_EQ(prepare.sessionOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(prepare.mayCommit, 1);
    quantap_host_pipe_publish_prepare_may(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePrepareMay, &prepare), 0);

    QuantapHostPipePrepareAfterFacts after{};
    after.sessionOn = 1;
    after.isStreaming = 1;
    after.gridPhase = 0;
    after.onPipeMatches = 1;
    after.onTargetHz = 96'000.0;
    after.offTargetHz = 44'100.0;
    after.minRate = 44'100.0;
    quantap_host_pipe_publish_prepare_after(&after);
    QuantapDSPPrepareCommitSession afterSession{};
    afterSession.kind = quantapDSPPrepareCommitKindOn;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePrepareAfter, &afterSession), 1);
    QUANTAP_NATIVE_EXPECT_EQ(afterSession.sessionOn, 1);
    quantap_host_pipe_publish_prepare_after(nullptr);

    QuantapPipeMuteSwitchSession mute{};
    mute.dacEngaged = 1;
    mute.isStreaming = 1;
    mute.digitallySilent = 0;
    mute.fadeThenWipe = 1;
    mute.fanout = reinterpret_cast<void*>(static_cast<uintptr_t>(0x11));
    quantap_host_pipe_publish_mute_switch(&mute);
    QuantapPipeMuteSwitchSession muteOut{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSampleMuteSwitch, &muteOut), 1);
    QUANTAP_NATIVE_EXPECT_EQ(muteOut.dacEngaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(muteOut.fadeThenWipe, 1);
    QUANTAP_NATIVE_EXPECT(muteOut.fanout == mute.fanout);
    quantap_host_pipe_publish_mute_switch(nullptr);

    QuantapHostPipeReadyFormatFacts ready{};
    ready.targetHz = 96'000.0;
    ready.targetBits = 24;
    ready.targetChannels = 2;
    quantap_host_pipe_publish_ready_format(&ready);
    QuantapPipeReadyHandoffSession handoff{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePipeReadyHandoff, &handoff), 1);
    QUANTAP_NATIVE_EXPECT(handoff.targetHz == 96'000.0);
    QUANTAP_NATIVE_EXPECT_EQ(handoff.targetBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(handoff.targetChannels, 2);
    quantap_host_pipe_publish_ready_format(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePipeReadyHandoff, &handoff), 0);

    QuantapDSPPrepareCommitSession tail{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePrepareTail, &tail), 1);

    QuantapHostPipePipeCommitFacts commit{};
    commit.onHz = 96'000.0;
    commit.onBits = 24;
    commit.onChannels = 2;
    commit.nativeHz = 48'000.0;
    commit.nativeBits = 24;
    commit.nativeChannels = 2;
    commit.formatHz = 96'000.0;
    commit.formatBits = 24;
    commit.formatChannels = 2;
    commit.httpHz = 96'000.0;
    commit.httpBits = 24;
    commit.httpChannels = 2;
    commit.mixHzForDSPOff = 48'000.0;
    commit.physicalHz = 96'000.0;
    commit.clientHz = 96'000.0;
    commit.isStreaming = 1;
    commit.sessionDSPOn = 1;
    commit.upsampling = 1;
    commit.dacLive = 1;
    commit.currentGeneration = 9;
    commit.packHz = 96'000.0;
    commit.minRate = 44'100.0;
    commit.upsampleMultiplier = 2;
    commit.resolvedLiveL = 2;
    commit.designMultiplier = 2;
    quantap_host_pipe_publish_pipe_commit(&commit);
    QuantapPipeCommitSession pipe{};
    pipe.kind = quantapPipeCommitKindOn;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePipeCommit, &pipe), 1);
    QUANTAP_NATIVE_EXPECT(pipe.mixHz == 96'000.0);
    QUANTAP_NATIVE_EXPECT_EQ(pipe.pipeBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(pipe.nativeBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(pipe.sampleSessionDSPOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pipe.samplePipeMatchesOutput, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pipe.sampleClockMatchesPlayRate, 1);
    quantap_host_pipe_publish_pipe_commit(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePipeCommit, &pipe), 0);
}

void testPublishedOffMainRebuildReasonEgressAndCancel() {
    QuantapPackedPipeRebuildSampleBindIn packed{};
    packed.reason = "initial";
    packed.targetShortLabel = "96k/24";
    packed.targetRate = 96'000.0;
    packed.minRate = 44'100.0;
    quantap_host_pipe_publish_packed_rebuild(&packed);

    QuantapHostPipePipeCommitFacts commit{};
    commit.onHz = 96'000.0;
    commit.onBits = 24;
    commit.onChannels = 2;
    commit.formatHz = 96'000.0;
    commit.formatBits = 24;
    commit.formatChannels = 2;
    commit.httpHz = 96'000.0;
    commit.httpBits = 24;
    commit.httpChannels = 2;
    commit.minRate = 44'100.0;
    quantap_host_pipe_publish_pipe_commit(&commit);

    QuantapDSPTapClockAdoptSampleLiveIn tap{};
    tap.sessionOn = 1;
    tap.cancelled = 0;
    tap.tapHz = 48'000.0;
    quantap_host_pipe_publish_tap_clock(&tap);

    int swiftSampleCalls = 0;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void* ctx, int32_t, void*) {
        ++(*static_cast<int*>(ctx));
    };
    quantap_host_pipe_commit_callbacks_register(&cb);

    QuantapPackedPipeRebuildSession rebuildSession{};
    QuantapPipeCommitSession pipeSession{};
    pipeSession.kind = quantapPipeCommitKindOn;
    pipeSession.phase = 1;
    pipeSession.op = quantapPipeCommitHostRequestEgress;
    QuantapDSPTapClockAdoptSession tapWaitSession{};
    tapWaitSession.op = quantapDSPTapClockAdoptHostWait;
    QuantapDSPTapClockAdoptSession tapSampleSession{};
    tapSampleSession.op = quantapDSPTapClockAdoptHostSample;

    quantap_host_post_lock_cancel_set(1);
    std::thread worker([&] {
        quantap_host_set_text(&swiftSampleCalls, quantapHostTextRebuildReason, "off-main reason");
        quantap_host_sample(&swiftSampleCalls, quantapHostSamplePackedRebuild, &rebuildSession);

        // Egress writeback must work even when egressLive == 0 and survive a Main republish with egressPlayHz == 0.
        QuantapEgressSession egressOut{};
        egressOut.wantHz = 96'000.0;
        egressOut.playHz = 192'000.0;
        quantap_host_sample(&swiftSampleCalls, quantapHostSampleEgress, &egressOut);
        quantap_host_pipe_publish_pipe_commit(&commit);
        quantap_host_sample(&swiftSampleCalls, quantapHostSamplePipeCommit, &pipeSession);

        quantap_host_sample(&swiftSampleCalls, quantapHostSampleDSPTapClockAdopt, &tapWaitSession);
        quantap_host_sample(&swiftSampleCalls, quantapHostSampleDSPTapClockAdopt, &tapSampleSession);
    });
    worker.join();
    quantap_host_post_lock_cancel_set(0);

    QUANTAP_NATIVE_EXPECT_EQ(swiftSampleCalls, 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rebuildSession.reason, "off-main reason") == 0);
    QUANTAP_NATIVE_EXPECT(pipeSession.stampedLogHz == 192'000.0);
    QUANTAP_NATIVE_EXPECT_EQ(tapWaitSession.cancelled, 1);
    QUANTAP_NATIVE_EXPECT_EQ(tapSampleSession.cancelled, 1);

    // Unbound mock setText must not mutate published packedReason.
    cb.sessionHostBound = 0;
    quantap_host_pipe_commit_callbacks_register(&cb);
    quantap_host_set_text(&swiftSampleCalls, quantapHostTextRebuildReason, "unbound reason");
    QuantapPackedPipeRebuildSession afterUnbound{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_host_pipe_sample_from_published(nullptr, quantapHostSamplePackedRebuild, &afterUnbound), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(afterUnbound.reason, "off-main reason") == 0);

    quantap_host_pipe_publish_tap_clock(nullptr);
    quantap_host_pipe_publish_pipe_commit(nullptr);
    quantap_host_pipe_publish_egress(nullptr);
    quantap_host_pipe_publish_packed_rebuild(nullptr);
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testOffMainTapClockCancelAndConcurrentPublishRace() {
    QuantapPackedPipeRebuildSampleBindIn packed{};
    packed.reason = "race";
    packed.targetShortLabel = "96k/24";
    packed.targetRate = 96'000.0;
    packed.minRate = 44'100.0;
    quantap_host_pipe_publish_packed_rebuild(&packed);

    QuantapHostPipePipeCommitFacts commit{};
    commit.onHz = 96'000.0;
    commit.onBits = 24;
    commit.onChannels = 2;
    commit.formatHz = 96'000.0;
    commit.formatBits = 24;
    commit.formatChannels = 2;
    commit.httpHz = 96'000.0;
    commit.httpBits = 24;
    commit.httpChannels = 2;
    commit.minRate = 44'100.0;
    quantap_host_pipe_publish_pipe_commit(&commit);

    QuantapDSPTapClockAdoptSampleLiveIn tap{};
    tap.sessionOn = 1;
    tap.cancelled = 0;
    tap.tapHz = 96'000.0;
    tap.ringHz = 48'000.0;
    tap.liveMultiplier = 2;
    tap.wantMultiplier = 2;
    quantap_host_pipe_publish_tap_clock(&tap);

    struct Gate {
        std::mutex mu;
        std::condition_variable cv;
        bool inReconfigure = false;
        bool releaseReconfigure = false;
        std::atomic<int> sampleCalls{0};
    };
    static Gate* gGate = nullptr;
    Gate gate;
    gGate = &gate;

    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void*, int32_t, void*) {
        if (gGate != nullptr) {
            gGate->sampleCalls.fetch_add(1, std::memory_order_relaxed);
        }
    };
    cb.runReconfigure = [](void*) {
        if (gGate == nullptr) {
            return;
        }
        std::unique_lock<std::mutex> lock(gGate->mu);
        gGate->inReconfigure = true;
        gGate->cv.notify_all();
        gGate->cv.wait(lock, [] { return gGate->releaseReconfigure; });
    };
    quantap_host_pipe_commit_callbacks_register(&cb);

    // Concurrent Main publish vs off-main rebuild/pipe-commit sampling under TSan.
    std::atomic<bool> stopPublish{false};
    std::thread offMainFlows([&] {
        for (int i = 0; i < 40; ++i) {
            quantap_host_set_text(&gate, quantapHostTextRebuildReason, i % 2 == 0 ? "a" : "b");
            QuantapPackedPipeRebuildSession r{};
            quantap_host_sample(&gate, quantapHostSamplePackedRebuild, &r);
            QuantapEgressSession e{};
            e.wantHz = 96'000.0;
            e.playHz = 96'000.0;
            quantap_host_sample(&gate, quantapHostSampleEgress, &e);
            QuantapPipeCommitSession p{};
            p.kind = quantapPipeCommitKindOn;
            p.phase = 1;
            p.op = quantapPipeCommitHostRequestEgress;
            quantap_host_sample(&gate, quantapHostSamplePipeCommit, &p);
        }
        stopPublish.store(true, std::memory_order_release);
    });
    while (!stopPublish.load(std::memory_order_acquire)) {
        quantap_host_pipe_publish_packed_rebuild(&packed);
        quantap_host_pipe_publish_pipe_commit(&commit);
        quantap_host_pipe_publish_tap_clock(&tap);
    }
    offMainFlows.join();

    // Verify quantap_dsp_tap_clock_adopt_flow exits its wait loop when post-lock cancel fires while inFlight == 1.
    storeAudioLockedBits(24);
    quantap_host_post_lock_cancel_set(0);
    std::thread holder([&] {
        quantap_dsp_tap_clock_adopt_flow(&gate);
    });
    {
        std::unique_lock<std::mutex> lock(gate.mu);
        gate.cv.wait_for(lock, std::chrono::seconds(2), [&] { return gate.inReconfigure; });
    }
    const bool heldInFlight = gate.inReconfigure && quantap_dsp_tap_clock_is_in_flight() != 0;
    QUANTAP_NATIVE_EXPECT(heldInFlight);
    if (heldInFlight) {
        quantap_host_post_lock_cancel_set(1);
        std::thread waiter([&] {
            quantap_dsp_tap_clock_adopt_flow(&gate);
        });
        waiter.join();
        quantap_host_post_lock_cancel_set(0);
    }
    {
        std::lock_guard<std::mutex> lock(gate.mu);
        gate.releaseReconfigure = true;
    }
    gate.cv.notify_all();
    holder.join();
    storeAudioLockedBits(0);
    quantap_host_pipe_drain_pending_performs();

    QUANTAP_NATIVE_EXPECT_EQ(gate.sampleCalls.load(std::memory_order_acquire), 0);
    gGate = nullptr;
    quantap_host_pipe_publish_tap_clock(nullptr);
    quantap_host_pipe_publish_pipe_commit(nullptr);
    quantap_host_pipe_publish_packed_rebuild(nullptr);
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void testHostPerformRangesDoNotOverlap() {
    const int32_t probeIds[] = {101, 110, 190, 886, 899, 900, 906, 918, 922};
    for (int32_t action : probeIds) {
        const int32_t family = quantap_host_pipe_perform_family(action);
        if (action == 101 || action == 110 || action == 886 || action == 899) {
            QUANTAP_NATIVE_EXPECT_EQ(family, kHostPipePerformFamilyUnknown);
            continue;
        }
        QUANTAP_NATIVE_EXPECT(family != kHostPipePerformFamilyUnknown);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HostPipeCommitPerformRoutePolicyTests) {
    testPipeModeExecPerformKindPredicates();
    testHostPerformAndSampleRoutedGates();
    testHostSampleKindMapsToPerformFamily();
    testSwiftNoOpPerformPredicates();
    testHostPipeSwiftDispatchIndices();
    testHostPipeSampleExpectedKindForFamily();
    testHostPipeSampleVariantInFamily();
    testHostPipePerformPipeModeExecLane();
    testPublishedMultiplierSampleKeepsTakenMusic();
    testPublishedHostSampleFillsRestoreFacts();
    testPublishedHostSampleFillsPrepareMuteAndReady();
    testPublishedOffMainRebuildReasonEgressAndCancel();
    testOffMainTapClockCancelAndConcurrentPublishRace();
    testHostPerformRangesDoNotOverlap();
}
