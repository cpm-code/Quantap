#include "NativeTestAssert.hpp"
#include "PipeCommitSession.h"
#include "PipeMuteSwitchSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "PipeReadyHandoffSession.h"
#include "TrackRateNotify.h"

namespace sub_0 {
namespace {

int32_t pull(QuantapPipeCommitSession* session) { return quantap_pipe_commit_session_step(session); }

void armOff(QuantapPipeCommitSession* session) {
    *session = QuantapPipeCommitSession{};
    session->kind = quantapPipeCommitKindOff;
    session->jobGeneration = 4;
}

void testOffUpsamplingAfterPackedStops() {
    QuantapPipeCommitSession session{};
    armOff(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostCommitPacked);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.upsampling = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOffDeferSkipsUSB() {
    QuantapPipeCommitSession session{};
    armOff(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostCommitPacked);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.upsampling = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAdoptMix);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.upsampling = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.deferUSB = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostNoteDefer);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeCommitLogDefer);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOffGateClosedNotesZero() {
    QuantapPipeCommitSession session{};
    armOff(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostCommitPacked);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAdoptMix);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.deferUSB = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostReenter);
    session.gateOpen = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostNoteFinalZero);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOffProgramsThenLogs() {
    QuantapPipeCommitSession session{};
    armOff(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostCommitPacked);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAdoptMix);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.deferUSB = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostReenter);
    session.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostRequestEgress);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.upsampling = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAssert);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeCommitLogOff);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOnGenerationMissStops() {
    QuantapPipeCommitSession session{};
    session.kind = quantapPipeCommitKindOn;
    session.jobGeneration = 3;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.currentGeneration = 9;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOnBelowFloorStops() {
    QuantapPipeCommitSession session{};
    session.kind = quantapPipeCommitKindOn;
    session.jobGeneration = 2;
    session.currentGeneration = 2;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.currentGeneration = 2;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostResolve);
    session.pipeHzOk = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

void testOnRebuildPath() {
    QuantapPipeCommitSession session{};
    session.kind = quantapPipeCommitKindOn;
    session.jobGeneration = 5;
    session.currentGeneration = 5;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.currentGeneration = 5;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostResolve);
    session.pipeHzOk = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostPublish);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAdopt);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.currentGeneration = 5;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostReenter);
    session.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.streaming = 1;
    session.needsRebuild = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostRebuild);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostSample);
    session.currentGeneration = 5;
    session.sessionDSPOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostRequestEgress);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostAssert);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeCommitLogOnRebuild);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeCommitHostDone);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(PipeCommitSessionPolicyTests) {
    testOffUpsamplingAfterPackedStops();
    testOffDeferSkipsUSB();
    testOffGateClosedNotesZero();
    testOffProgramsThenLogs();
    testOnGenerationMissStops();
    testOnBelowFloorStops();
    testOnRebuildPath();
}

} // namespace sub_0

namespace sub_1 {
namespace {

struct Env {
    HostPipeCommitTestLog log;
    QuantapPipeMuteSwitchSession facts = {};
};

void sample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<Env*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSampleMuteSwitch) {
        *static_cast<QuantapPipeMuteSwitchSession*>(facts) = env->facts;
        return;
    }
    hostPipeCommitFillNestedDefaults(kind, facts);
}

void install(Env* env) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = sample;
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
}

void testIdleHoldsSilent() {
    Env env;
    env.facts.dacEngaged = 0;
    env.facts.isStreaming = 1;
    env.facts.fadeThenWipe = 1;
    install(&env);
    quantap_pipe_mute_switch_flow(&env);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostHoldSilent);
}

void testStreamingFadesThenWipes() {
    Env env;
    env.facts.dacEngaged = 1;
    env.facts.isStreaming = 1;
    env.facts.fadeThenWipe = 1;
    install(&env);
    quantap_pipe_mute_switch_flow(&env);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostFadeThenWipe);
}

void testStreamingSilentHolds() {
    Env env;
    env.facts.dacEngaged = 1;
    env.facts.isStreaming = 1;
    env.facts.digitallySilent = 1;
    env.facts.fadeThenWipe = 0;
    install(&env);
    quantap_pipe_mute_switch_flow(&env);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostHoldSilent);
}

void testMonitoringAudibleFadesOut() {
    Env env;
    env.facts.dacEngaged = 1;
    env.facts.isStreaming = 0;
    env.facts.digitallySilent = 0;
    install(&env);
    quantap_pipe_mute_switch_flow(&env);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostFadeOutThenHold);
}

void testMonitoringSilentHolds() {
    Env env;
    env.facts.dacEngaged = 1;
    env.facts.isStreaming = 0;
    env.facts.digitallySilent = 1;
    install(&env);
    quantap_pipe_mute_switch_flow(&env);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostHoldSilent);
}

void testNullIsNoop() {
    Env env;
    install(&env);
    quantap_pipe_mute_switch_flow(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(PipeMuteSwitchSessionPolicyTests) {
    testNullIsNoop();
    testIdleHoldsSilent();
    testStreamingFadesThenWipes();
    testStreamingSilentHolds();
    testMonitoringAudibleFadesOut();
    testMonitoringSilentHolds();
}

} // namespace sub_1

namespace sub_2 {
namespace {

int32_t pull(QuantapPipeReadyHandoffSession* session) {
    return quantap_pipe_ready_handoff_session_step(session);
}

void fillPresent(QuantapPipeReadyHandoffSession* session) {
    *session = QuantapPipeReadyHandoffSession{};
    session->present = 1;
    session->streaming = 1;
    session->targetHz = kPCMRate44100;
    session->dacReady = 1;
}

void testNullIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(pull(nullptr), quantapPipeReadyHandoffHostDone);
}

void testAbsentReturns() {
    QuantapPipeReadyHandoffSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testScrubDefersWithoutHold() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    session.holdsReadyUnmute = 1;
    session.scrubPending = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeReadyHandoffLogDeferred);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testHuntHoldFailsClosed() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    session.holdsReadyUnmute = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testMonitoringOpens() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    session.streaming = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostMonitoring);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testDACNotRenderingHoldsAfterRetry() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    session.localDACMode = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostWaitDAC);
    session.dacReady = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostRetryEgress);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostWaitDAC);
    session.dacReady = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostSetMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeReadyHandoffLogDACNotRendering);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testPlayZeroGateHolds() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    session.gateOpen = 0;
    session.holdsUntilLock = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeReadyHandoffLogPlayZeroHeld);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostSetHuntCause);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testFlushIncompleteHolds() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    session.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostPlayZero);
    session.playZeroDone = 0;
    session.dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostSetMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapPipeReadyHandoffLogFlushIncomplete);
}

void testHandingOffUnmutesThenRestores() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    session.gateOpen = 1;
    session.huntPhase = quantapTrackRatePhaseHandingOff;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostPlayZero);
    session.playZeroDone = 1;
    session.dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    QUANTAP_NATIVE_EXPECT_EQ(session.reenterKind, quantapPipeReadyHandoffReenterUnmute);
    session.gateOpen = 1;
    session.huntPhase = quantapTrackRatePhaseHandingOff;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostUnmuteApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostRestore);
    session.restored = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

void testAbortHoldsWithoutRestore() {
    QuantapPipeReadyHandoffSession session{};
    fillPresent(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostClearHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    session.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostPlayZero);
    session.playZeroDone = 1;
    session.dacReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostReenter);
    session.gateOpen = 1;
    session.huntPhase = quantapTrackRatePhaseHunting;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapPipeReadyHandoffHostDone);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(PipeReadyHandoffSessionPolicyTests) {
    testNullIsDone();
    testAbsentReturns();
    testScrubDefersWithoutHold();
    testHuntHoldFailsClosed();
    testMonitoringOpens();
    testDACNotRenderingHoldsAfterRetry();
    testPlayZeroGateHolds();
    testFlushIncompleteHolds();
    testHandingOffUnmutesThenRestores();
    testAbortHoldsWithoutRestore();
}

} // namespace sub_2
