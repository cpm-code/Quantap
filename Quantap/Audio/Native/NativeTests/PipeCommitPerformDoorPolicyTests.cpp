#include "HostPipeCommitTestSupport.hpp"
#include "DACClockIntent.h"
#include "DACDeadline.h"
#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "EgressRateDoor.h"
#include "NativeTestAssert.hpp"
#include "TrackRateNotify.h"
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "PipeModeExecApply.h"
#include "PipeModeHopSession.h"
#include "PipeModeDoor.h"
#include "PipeReadyHandoffSession.h"
#include "SessionExecutionPlayPath.h"
#include "UPnPControlDoor.h"
#include <cstring>
#include "HostPipeDSPChromeDoor.h"

namespace sub_PipeCommitSampleDoorPolicyTests {
namespace {

void testSampleHostApply() {
    QuantapPipeCommitSession session{};
    session.kind = quantapPipeCommitKindOn;
    session.mixHz = 96000;
    QuantapPipeCommitSampleHostIn in{};
    in.isStreaming = 1;
    in.sessionDSPOn = 1;
    in.upsampling = 1;
    in.deferColdStartUSB = 0;
    in.pipeMatchesOutput = 1;
    in.dacEngaged = 0;
    in.currentGeneration = 3;
    quantap_pipe_commit_sample_host_apply(&session, &in);
    QUANTAP_NATIVE_EXPECT_EQ(session.streaming, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeHzOk, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.currentGeneration, 3u);
}

void testResolveFloor() {
    QuantapPipeCommitSession session{};
    session.mixHz = 43000;
    quantap_pipe_commit_resolve_apply(&session);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeHzOk, 0);
    session.mixHz = kPCMRate48000;
    quantap_pipe_commit_resolve_apply(&session);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeHzOk, 1);
}

void testDeferSupplemental() {
    const double supplemental = quantap_pipe_commit_defer_supplemental_final_hz(
        kPCMRate44100, 0, 1, 4, 4);
    QUANTAP_NATIVE_EXPECT(supplemental >= kPCMRate44100);
    const double skip = quantap_pipe_commit_defer_supplemental_final_hz(kPCMRate44100, kPCMRate48000, 4, 4, 4);
    QUANTAP_NATIVE_EXPECT_EQ(skip, 0.0);
}

} // namespace

int runPipeCommitSampleDoorPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testSampleHostApply();
    testResolveFloor();
    testDeferSupplemental();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PipeCommitSampleDoorPolicyTests

namespace sub_PipeModeHopPerformDoorPolicyTests {
namespace {

void testLiveSampleFill() {
    QuantapPipeModeHopSession session{};
    QuantapPipeModeHopLiveSampleIn live{};
    live.wantOn = 1;
    live.sessionOn = 0;
    live.engineOn = 0;
    live.pipeMode = quantapPipeModeMixReady;
    live.persistIntent = 1;
    live.streaming = 1;
    live.huntPhase = 0;
    quantap_pipe_mode_hop_live_sample_fill(&live, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.wantOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.persist, 1);
    quantap_pipe_mode_hop_bind_reason(&session, "grid");
    QUANTAP_NATIVE_EXPECT(std::strcmp(session.reason, "grid") == 0);
}

void testDiagnosticPersistSkipsWhenInactive() {
    QuantapPipeModeHopSession session{};
    QuantapPipeModeHopLiveSampleIn live{};
    live.bitExactDiagnostic = 0;
    live.persistIntent = 1;
    quantap_pipe_mode_hop_live_sample_fill(&live, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.diagnosticPersist, 0);
    live.bitExactDiagnostic = 1;
    quantap_pipe_mode_hop_live_sample_fill(&live, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.diagnosticPersist, 1);
}

void testPerformLogsWithoutCrashingOnNullCtx() {
    QuantapPipeModeHopSession session{};
    session.wantOn = 1;
    session.blockCode = 0;
    std::strcpy(session.reason, "reason");
    quantap_pipe_mode_hop_perform(nullptr, &session, quantapPipeModeHopHostLogEnabled);
    quantap_pipe_mode_hop_perform(nullptr, &session, quantapPipeModeHopHostLogTransition);
}

void testPerformWritePrefsRecordsInt() {
    HostPipeCommitTestLog log{};
    quantap_pipe_mode_hop_perform(&log, nullptr, quantapPipeModeHopHostWritePrefs);
    QuantapPipeModeHopSession session{};
    session.wantOn = 1;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.prefsWrite = hostPipeCommitLogPrefsWrite;
    hostPipeCommitInstall(cb);
    quantap_pipe_mode_hop_perform(&log, &session, quantapPipeModeHopHostWritePrefs);
    QUANTAP_NATIVE_EXPECT_EQ(log.prefsInt.size(), 1U);
    QUANTAP_NATIVE_EXPECT_EQ(log.prefsInt[0].second, 1);
}

} // namespace

int runPipeModeHopPerformDoorPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testLiveSampleFill();
    testDiagnosticPersistSkipsWhenInactive();
    testPerformLogsWithoutCrashingOnNullCtx();
    testPerformWritePrefsRecordsInt();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PipeModeHopPerformDoorPolicyTests

namespace {

void testPerformLogNoHost() {
    QuantapPipeCommitSession session{};
    session.logKind = quantapPipeCommitLogOff;
    session.packHz = kPCMRate48000;
    session.stampedLogHz = kPCMRate44100;
    session.jobGeneration = 2;
    quantap_pipe_commit_perform(nullptr, quantapPipeCommitHostLog, &session);
    QUANTAP_NATIVE_EXPECT(true);
}

void testPerformSampleAppliesPolicy() {
    QuantapPipeCommitSession session{};
    session.mixHz = kPCMRate48000;
    session.sampleIsStreaming = 1;
    session.sampleSessionDSPOn = 1;
    session.sampleUpsampling = 1;
    session.sampleDeferColdStartUSB = 0;
    session.samplePipeMatchesOutput = 1;
    session.sampleDACEngaged = 0;
    session.sampleCurrentGeneration = 1;
    quantap_pipe_commit_perform(nullptr, quantapPipeCommitHostSample, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.streaming, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.upsampling, 1);
}

void testPerformYieldRoutesAdoptMix() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostAdoptMix, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapPipeCommitHostAdoptMix);
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

} // namespace

static int runPipeCommitPerformDoorPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPerformLogNoHost();
    testPerformSampleAppliesPolicy();
    testPerformYieldRoutesAdoptMix();
    return quantap::native_test::failureCount() - start;
}

int runPipeCommitPerformDoorPolicyTestsMore();

QUANTAP_NATIVE_BELT(PipeCommitPerformDoorPolicyTests) {
    if (runPipeCommitPerformDoorPolicyTestsBase() != 0) return 1;
    if (sub_PipeCommitSampleDoorPolicyTests::runPipeCommitSampleDoorPolicyTests() != 0) return 1;
    if (sub_PipeModeHopPerformDoorPolicyTests::runPipeModeHopPerformDoorPolicyTests() != 0) return 1;
    if (runPipeCommitPerformDoorPolicyTestsMore() != 0) return 1;
    return 0;
}

namespace more_section {

namespace {

void testBoundDirectPeelPathsRunInCppWithoutSwiftPerform() {
    dispatch_queue_t q = dispatch_queue_create("test.dmr.hint", DISPATCH_QUEUE_SERIAL);
    QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(
        q, [](int32_t, const QuantapDMREvent*, void*) -> int32_t { return 0; }, nullptr);
    double hintRate = 0.0;
    int32_t hintBits = 0;
    int32_t hintCh = 0;
    quantap_dmr_renderer_format_hint(dmr, &hintRate, &hintBits, &hintCh);
    QUANTAP_NATIVE_EXPECT(hintRate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(hintBits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(hintCh, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_output_device(dmr), 0u);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    int hostTag = 7;
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = deadline;
    bindings.dmrRenderer = dmr;
    bindings.hostSession = &hostTag;
    bindings.isStreaming = 1;
    quantap_play_path_publish(&bindings);

    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sessionHostBound = 1;
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    cb.sample = [](void*, int32_t kind, void* raw) {
        if (kind == quantapHostSampleRestore) {
            auto* r = static_cast<QuantapRestoreFacts*>(raw);
            r->gain = 0.75f;
        }
    };
    hostPipeCommitInstall(cb);

    QuantapEgressSession egress{};
    egress.playHz = 192000.0;
    egress.playBits = 24;
    egress.playChannels = 2;
    egress.device = 42;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(&log, &egress, quantapEgressHostHint), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(&log, &egress, quantapEgressHostGate), 1);
    quantap_dmr_renderer_format_hint(dmr, &hintRate, &hintBits, &hintCh);
    QUANTAP_NATIVE_EXPECT(hintRate == 192000.0);
    QUANTAP_NATIVE_EXPECT_EQ(hintBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(hintCh, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_output_device(dmr), 42u);

    QuantapPipeReadyHandoffSession handoff{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_ready_handoff_perform(&log, &handoff, quantapPipeReadyHandoffHostMonitoring), 1);

    QuantapPipeCommitSession commit{};
    commit.intendedFinalEgressHz = 176400.0;
    commit.deferSupplementalHz = 352800.0;
    commit.reenterKind = quantapPipeCommitReenterOn;
    commit.streaming = 1;
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostNoteDefer, &commit);
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostReenter, &commit);
    QUANTAP_NATIVE_EXPECT_EQ(commit.gateOpen, 0);
    bindings.sessionHuntPhase = quantapTrackRatePhasePlaying;
    quantap_play_path_publish(&bindings);
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostReenter, &commit);
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostAssert, &commit);
    QUANTAP_NATIVE_EXPECT_EQ(commit.gateOpen, 1);

    QuantapDSPPrepareCommitSession prep{};
    prep.kind = quantapDSPPrepareCommitKindOn;
    prep.jobGeneration = 11;
    prep.mixHz = 88200.0;
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostLogAbort, &prep);
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostRestoreAbort, &prep);
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostCommit, &prep);

    QuantapDSPMultiplierSession mult{};
    mult.logKind = quantapDSPMultiplierLogAuto;
    mult.liveMultiplier = 4;
    mult.maxRendererRate = 384000;
    quantap_dsp_multiplier_perform(&log, quantapDSPMultiplierHostLog, &mult);

    QuantapPackedPipeRebuildSession reb{};
    std::strncpy(reb.reason, "hop", sizeof(reb.reason));
    std::strncpy(reb.targetShortLabel, "96k/24", sizeof(reb.targetShortLabel));
    quantap_packed_pipe_rebuild_perform(&log, quantapPackedPipeRebuildHostLog, &reb);

    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);

    // Bound single-hop QuantapHostEffect emission across all four coalesced families.
    static std::vector<QuantapHostEffect> sObservedEffects;
    sObservedEffects.clear();
    cb.perform = [](void* ctx, int32_t action) {
        hostPipeCommitLogPerform(ctx, action);
        const QuantapHostEffect* eff = quantap_host_pipe_bound_effect();
        if (eff != nullptr) {
            sObservedEffects.push_back(*eff);
            if (action == quantapDSPMultiplierHostApplyEffect &&
                (eff->duties & quantapDSPMultiplierDutyClamp) != 0) {
                quantap_host_pipe_note_effect_clamped(1);
            }
        }
    };
    hostPipeCommitInstall(cb);

    QUANTAP_NATIVE_EXPECT(quantap_host_pipe_bound_effect() == nullptr);
    commit.initialMixHz = 88200.0;
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostAdoptMix, &commit);
    quantap_pipe_commit_perform(&log, quantapPipeCommitHostPublish, &commit);

    QuantapHostEffect prepEffect{};
    prepEffect.duties = quantapDSPPrepareCommitDutyPush | quantapDSPPrepareCommitDutyApplyChain;
    quantap_host_perform_effect(&log, quantapDSPPrepareCommitHostApplyEffect, &prepEffect);

    QuantapHostEffect multEffect{};
    multEffect.duties =
        quantapDSPMultiplierDutyClamp | quantapDSPMultiplierDutyApply | quantapDSPMultiplierDutySyncAB;
    multEffect.liveMultiplier = 4;
    quantap_host_perform_effect(&log, quantapDSPMultiplierHostApplyEffect, &multEffect);
    QUANTAP_NATIVE_EXPECT_EQ(multEffect.didClamp, 1);

    quantap_packed_pipe_rebuild_apply_effect(
        &log,
        quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI);
    QUANTAP_NATIVE_EXPECT(quantap_host_pipe_bound_effect() == nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(sObservedEffects.size(), 5u);
    if (sObservedEffects.size() == 5u) {
        QUANTAP_NATIVE_EXPECT_EQ(
            sObservedEffects[0].duties, static_cast<uint32_t>(quantapPipeCommitDutyAdoptMix));
        QUANTAP_NATIVE_EXPECT(sObservedEffects[0].mixHz == 88200.0);
        QUANTAP_NATIVE_EXPECT_EQ(
            sObservedEffects[1].duties, static_cast<uint32_t>(quantapPipeCommitDutyPublishFormat));
        QUANTAP_NATIVE_EXPECT_EQ(
            sObservedEffects[2].duties,
            static_cast<uint32_t>(
                quantapDSPPrepareCommitDutyPush | quantapDSPPrepareCommitDutyApplyChain));
        QUANTAP_NATIVE_EXPECT_EQ(sObservedEffects[3].liveMultiplier, 4);
        QUANTAP_NATIVE_EXPECT_EQ(
            sObservedEffects[4].duties,
            static_cast<uint32_t>(
                quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI));
    }

    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 5u);
    QUANTAP_NATIVE_EXPECT_EQ(
        log.actions[0], static_cast<int32_t>(quantapPipeCommitHostApplyEffect));
    QUANTAP_NATIVE_EXPECT_EQ(
        log.actions[1], static_cast<int32_t>(quantapPipeCommitHostApplyEffect));
    QUANTAP_NATIVE_EXPECT_EQ(
        log.actions[2], static_cast<int32_t>(quantapDSPPrepareCommitHostApplyEffect));
    QUANTAP_NATIVE_EXPECT_EQ(
        log.actions[3], static_cast<int32_t>(quantapDSPMultiplierHostApplyEffect));
    QUANTAP_NATIVE_EXPECT_EQ(
        log.actions[4], static_cast<int32_t>(quantapPackedPipeRebuildHostApplyEffect));

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_is_dsp_rate_hop(kPCMRate176400, kPCMRate176400, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_is_dsp_rate_hop(kPCMRate48000, kPCMRate48000, kPCMRate44100, kPCMRate44100), 0);

    quantap_host_pipe_commit_callbacks_register(nullptr);
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(deadline);
    quantap_dmr_renderer_destroy(dmr);
    dispatch_release(q);
}

} // namespace

int runPipeCommitPerformDoorPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testBoundDirectPeelPathsRunInCppWithoutSwiftPerform();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runPipeCommitPerformDoorPolicyTestsMore() { return more_section::runPipeCommitPerformDoorPolicyTestsMore(); }
