#include "PipeModeExecApply.h"
#include "DSPPrepareCommitSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "PipeModeDoor.h"
#include "PipeModePlanApply.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRun.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "HostPipeCommitPerformRoute.h"
#include "NativeTestHostPipeEnv.hpp"

namespace sub_PipeModeExecPerformDoorPolicyTests {
namespace sub_PipeModeExecSampleDoorPolicyTests {
void testPipeModeExecPrepareBindPrepareOn() {
    QuantapPipeModeExecStepSession session{};
    session.step = quantapPipeModeExecStepPrepareOn;
    session.jobGeneration = 9;
    session.offEpoch = 2;
    session.deferShrink = 1;
    session.willRebuild = 0;
    std::strncpy(session.reason, "on-test", sizeof(session.reason));
    QuantapPipeModeExecPrepareSampleBindOut bind{};
    quantap_pipe_mode_exec_prepare_sample_bind(&session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(bind.kind, quantapDSPPrepareCommitKindOn);
    QUANTAP_NATIVE_EXPECT_EQ(bind.jobGeneration, 9u);
    QUANTAP_NATIVE_EXPECT_EQ(bind.offEpoch, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(bind.deferShrink, 1);
    QUANTAP_NATIVE_EXPECT_EQ(bind.willRebuild, 0);
    QUANTAP_NATIVE_EXPECT_EQ(bind.gateOpen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(bind.tail, 0);
    QUANTAP_NATIVE_EXPECT_EQ(bind.aborting, 0);
    QUANTAP_NATIVE_EXPECT_EQ(bind.hasMixHz, 0);
    QUANTAP_NATIVE_EXPECT(bind.rebuildReason == std::string("on-test"));
}

void testPipeModeExecPrepareBindPrepareOff() {
    QuantapPipeModeExecStepSession session{};
    session.step = quantapPipeModeExecStepPrepareOff;
    session.willRebuild = 1;
    session.mixHzOff = kPCMRate44100;
    std::strncpy(session.reason, "off", sizeof(session.reason));
    QuantapPipeModeExecPrepareSampleBindOut bind{};
    quantap_pipe_mode_exec_prepare_sample_bind(&session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(bind.kind, quantapDSPPrepareCommitKindOff);
    QUANTAP_NATIVE_EXPECT_EQ(bind.willRebuild, 1);
    QUANTAP_NATIVE_EXPECT_EQ(bind.hasMixHz, 1);
    QUANTAP_NATIVE_EXPECT(bind.mixHz == kPCMRate44100);
}

int runPipeModeExecSampleDoorPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPipeModeExecPrepareBindPrepareOn();
    testPipeModeExecPrepareBindPrepareOff();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PipeModeExecSampleDoorPolicyTests

void testPipeModeExecPerformIsDutyRejectsStep() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_is_duty(quantapPipeModeExecHostDutyLogCommit), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_is_duty(quantapPipeModeExecHostStepMuteDone), 0);
}

void testPipeModeExecPerformStepYieldsSwift() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_step_yields_swift(quantapPipeModeExecHostStepMuteDone), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_step_yields_swift(quantapPipeModeExecHostStepWaitSource), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_step_yields_swift(quantapPipeModeExecHostStepRestoreReady), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_perform_step_yields_swift(quantapPipeModeExecHostStepPrepareOn), 0);
}

void testPipeModeExecPerformDutyYieldsWithoutDutyStaging() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_pipe_mode_exec_perform(&log, quantapPipeModeExecHostDutyHoldDownstream, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    if (log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapPipeModeExecHostDutyHoldDownstream);
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(log.texts.size()), 0);
}

void testPipeModeExecPerformLogStagesThenYields() {
    NativeTestHostPipeEnv env;
    env.installLogPipe();
    env.install(env.cb);
    QuantapPipeModeExecPerformFacts facts = {};
    facts.pipeMode = quantapPipeModeMixTimesLReady;
    facts.reason = "commit-reason";
    quantap_pipe_mode_exec_perform(&env.log, quantapPipeModeExecHostDutyLogCommit, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.texts.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    if (env.log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapPipeModeExecHostDutyLogCommit);
    }
    if (!env.log.texts.empty()) {
        QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("commit-reason") != std::string::npos);
    }
}

void testPipeModeExecPerformStepRouting() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_pipe_mode_exec_perform_step(&log, quantapPipeModeExecHostStepPrepareOff);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(log.actions.size()), 0);
    quantap_pipe_mode_exec_perform_step(&log, quantapPipeModeExecHostStepMuteDone);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    if (log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapPipeModeExecHostStepMuteDone);
    }
}

static int runPipeModeExecPerformDoorPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPipeModeExecPerformIsDutyRejectsStep();
    testPipeModeExecPerformStepYieldsSwift();
    testPipeModeExecPerformDutyYieldsWithoutDutyStaging();
    testPipeModeExecPerformLogStagesThenYields();
    testPipeModeExecPerformStepRouting();
    return quantap::native_test::failureCount() - start;
}

int runPipeModeExecPerformDoorPolicyTests() {
    if (runPipeModeExecPerformDoorPolicyTestsBase() != 0) return 1;
    if (sub_PipeModeExecSampleDoorPolicyTests::runPipeModeExecSampleDoorPolicyTests() != 0) return 1;
    return 0;
}
} // namespace sub_PipeModeExecPerformDoorPolicyTests

namespace {
struct Env {
    std::vector<int32_t> actions;
};

void testHostStepAwaitPredicate() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_host_step_needs_host_await(quantapPipeModeExecHostStepWaitSource), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_host_step_needs_host_await(quantapPipeModeExecHostStepRestoreReady), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_host_step_needs_host_await(quantapPipeModeExecHostStepMuteDone), 0);
}

namespace applyFlow {

struct Env {
    HostPipeCommitTestLog log;
};

void sample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<Env*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSamplePipeModeExec && facts != nullptr) {
        auto* plan = static_cast<QuantapPipeModeActionPlan*>(facts);
        plan->pipeMode = quantapPipeModeMixTimesLReady;
    }
}

void install(Env* env) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = sample;
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
}

void testNoneSkipsPerform() {
    Env env;
    install(&env);
    QuantapPipeModeActionPlan plan = {};
    plan.duties = quantapPipeModeActionDutyNone;
    quantap_pipe_mode_action_apply_flow(&env, &plan, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.samples.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.samples[0], quantapHostSamplePipeModeExec);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
}

void testDutyBitOrder() {
    Env env;
    install(&env);
    QuantapPipeModeActionPlan plan = {};
    plan.duties = quantapPipeModeActionDutyHoldDownstream |
                  quantapPipeModeActionDutySetMultiplierOne |
                  quantapPipeModeActionDutyLogCommit;
    quantap_pipe_mode_action_apply_flow(&env, &plan, "unit");
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    if (env.log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapPipeModeExecHostApplyPlan);
    }
    QUANTAP_NATIVE_EXPECT_EQ(env.log.texts.size(), 2u);
    if (env.log.texts.size() >= 2) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.texts[0].compare("unit"), 0);
        QUANTAP_NATIVE_EXPECT(env.log.texts[1].find("unit") != std::string::npos);
    }

    // Pure C++ duties (HoldDownstream | LogCommit) emit zero Swift ApplyPlan hops.
    Env cppOnlyEnv;
    install(&cppOnlyEnv);
    QuantapPipeModeActionPlan cppOnlyPlan = {};
    cppOnlyPlan.duties =
        quantapPipeModeActionDutyHoldDownstream | quantapPipeModeActionDutyLogCommit;
    quantap_pipe_mode_action_apply_flow(&cppOnlyEnv, &cppOnlyPlan, "cpp-only");
    QUANTAP_NATIVE_EXPECT_EQ(cppOnlyEnv.log.actions.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(cppOnlyEnv.log.texts.size(), 2u);
}

void testDeferredDecideStagesWithoutPerform() {
    Env env;
    install(&env);
    quantap_host_pipe_bind_ctx(&env);
    QuantapPipeModeExecStepSession session{};
    session.deferPlanApply = 1;
    session.wantsOn = 0;
    session.isUpsamplingEnabled = 1;
    session.jobGeneration = 3;
    session.dspPipeGeneration = 3;
    int32_t stepIndex = 4;
    QuantapSessionExecutionPipeModeStepEffect effect{};
    quantap_session_pipe_mode_step_effect_init(&effect);
    const int32_t status = quantap_pipe_mode_exec_run_segment(&session, &stepIndex, &effect);
    quantap_host_pipe_bind_ctx(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(status, quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(effect.pendingStep, quantapPipeModeExecStepApplyPlan);
    QUANTAP_NATIVE_EXPECT_EQ(session.stagedPlanValid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);

    QuantapPipeModeHostWork work{};
    QuantapPipeModePlanResult result{};
    work.hasSettings = 1;
    work.modeWire = 4;
    work.currentMultiplier = 8;
    work.bufferTapRate = 48000;
    QuantapPipeModeActionPlan plan{};
    plan.duties = quantapPipeModeActionDutyClearUpsampling |
                  quantapPipeModeActionDutySetMultiplierOne |
                  quantapPipeModeActionDutyPushDSPSettings |
                  quantapPipeModeActionDutySetUpsampling |
                  quantapPipeModeActionDutyApplyLiveBuffer;
    session.isUpsamplingEnabled = 1;
    quantap_pipe_mode_plan_apply_exec(&session, &plan, &work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.settingsCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.settings[0].dspOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.isUpsamplingEnabled, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.multiplierValid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.upsampleMultiplier, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.bufferValid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);

    QuantapPipeModeHopEffect hop{};
    hop.duties = quantapPipeModeHopDutySetSessionEnabled |
                 quantapPipeModeHopDutySetMultiplierOne |
                 quantapPipeModeHopDutyApplyBuffer;
    hop.wantOn = 0;
    QuantapPipeModeHostWork hopWork{};
    QuantapPipeModePlanResult hopResult{};
    hopWork.currentEnabled = 1;
    hopWork.currentMultiplier = 4;
    hopWork.bufferTapRate = 48000;
    quantap_pipe_mode_plan_apply_hop(&hop, &hopWork, &hopResult);
    QUANTAP_NATIVE_EXPECT_EQ(hopResult.enabledValid, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hopResult.isUpsamplingEnabled, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hopResult.upsampleMultiplier, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hopResult.bufferValid, 1);
}

void testDeferredMuteYieldsWithoutSampling() {
    Env env;
    install(&env);
    quantap_host_pipe_bind_ctx(&env);
    QuantapPipeModeExecStepSession session{};
    session.deferPlanApply = 1;
    session.wantsOn = 1;
    session.isStreaming = 1;
    int32_t stepIndex = 0;
    QuantapSessionExecutionPipeModeStepEffect effect{};
    quantap_session_pipe_mode_step_effect_init(&effect);
    const int32_t status = quantap_pipe_mode_exec_run_segment(&session, &stepIndex, &effect);
    quantap_host_pipe_bind_ctx(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(status, quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(effect.pendingStep, quantapPipeModeExecStepMute);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.samples.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);

    quantap_pipe_mode_exec_apply_yielded_step(&env, &session, effect.pendingStep);
    QUANTAP_NATIVE_EXPECT(!env.log.samples.empty());
    if (!env.log.samples.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.samples[0], quantapHostSampleMuteSwitch);
    }
}

void testDeferredPrepareOffYieldsWithoutSampling() {
    Env env;
    install(&env);
    quantap_host_pipe_bind_ctx(&env);
    QuantapPipeModeExecStepSession session{};
    session.deferPlanApply = 1;
    session.wantsOn = 0;
    int32_t stepIndex = 1;
    QuantapSessionExecutionPipeModeStepEffect effect{};
    quantap_session_pipe_mode_step_effect_init(&effect);
    const int32_t status = quantap_pipe_mode_exec_run_segment(&session, &stepIndex, &effect);
    quantap_host_pipe_bind_ctx(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(status, quantapSessionExecRunNeedsEffect);
    QUANTAP_NATIVE_EXPECT_EQ(effect.pendingStep, quantapPipeModeExecStepPrepareOff);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.samples.size(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);

    quantap_pipe_mode_exec_apply_yielded_step(&env, &session, effect.pendingStep);
    QUANTAP_NATIVE_EXPECT(!env.log.samples.empty());
    if (!env.log.samples.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.samples[0], quantapHostSamplePipeModeExecPrepare);
    }
}

QuantapDACVolumeRequest heardVolume() {
    QuantapDACVolumeRequest volume{};
    volume.mode = quantapDACVolumeSoftware;
    volume.pcmGain = 0.25f;
    volume.scalar = 0.4f;
    volume.allowClientRestart = 7;
    return volume;
}

void expectVolume(const QuantapDACVolumeRequest& got, int32_t allowRestart) {
    QuantapDACVolumeRequest expect = heardVolume();
    expect.allowClientRestart = allowRestart;
    QUANTAP_NATIVE_EXPECT(std::memcmp(&got, &expect, sizeof(expect)) == 0);
}

void testHopCopiesTheHeardVolumeAndPostsIt() {
    QuantapPipeModeHostWork work{};
    work.hasVolume = 1;
    work.volume = heardVolume();
    QuantapPipeModeHopEffect hop{};
    hop.duties = quantapPipeModeHopDutyApplyVolume;
    hop.deferClient = 0;
    QuantapPipeModePlanResult result{};
    quantap_pipe_mode_plan_apply_hop(&hop, &work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePending, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumeNeedsUSBGate, 0);
    expectVolume(result.volume, 1);

    QuantapControl* control = quantap_control_create(
        quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    work.control = control;
    quantap_pipe_mode_plan_commit_posts(&work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePosted, 1);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest posted{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(control, &posted), 1);
    expectVolume(posted, 1);
    quantap_control_destroy(control);
}

void testDeferredClientKeepsRestartClosed() {
    QuantapPipeModeHostWork work{};
    work.hasVolume = 1;
    work.volume = heardVolume();
    QuantapPipeModeHopEffect hop{};
    hop.duties = quantapPipeModeHopDutyApplyVolume;
    hop.deferClient = 1;
    QuantapPipeModePlanResult result{};
    quantap_pipe_mode_plan_apply_hop(&hop, &work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePending, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumeNeedsUSBGate, 0);
    expectVolume(result.volume, 0);
}

void testExecHoldsTheHeardVolumeBehindTheUSBGate() {
    QuantapPipeModeExecStepSession session{};
    QuantapPipeModeHostWork work{};
    work.hasVolume = 1;
    work.volume = heardVolume();
    QuantapPipeModeActionPlan plan{};
    plan.duties = quantapPipeModeActionDutyTryApplyOutputVolume;
    QuantapPipeModePlanResult result{};
    quantap_pipe_mode_plan_apply_exec(&session, &plan, &work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePending, 1);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumeNeedsUSBGate, 1);
    expectVolume(result.volume, 0);
}

void testMissingVolumeStaysUnposted() {
    QuantapPipeModeHostWork work{};
    QuantapPipeModeHopEffect hop{};
    hop.duties = quantapPipeModeHopDutyApplyVolume;
    hop.deferClient = 0;
    QuantapPipeModePlanResult result{};
    quantap_pipe_mode_plan_apply_hop(&hop, &work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePending, 0);
    QUANTAP_NATIVE_EXPECT_EQ(result.volume.allowClientRestart, 0);
    QUANTAP_NATIVE_EXPECT_EQ(result.volume.mode, 0);
    QuantapControl* control = quantap_control_create(
        quantapControlModeManual, quantapControlClockVirtual);
    work.control = control;
    quantap_pipe_mode_plan_commit_posts(&work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePosted, 0);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest posted{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(control, &posted), 0);
    quantap_control_destroy(control);
}

} // namespace applyFlow

namespace prepareFlow {

struct Env {
    HostPipeCommitTestLog log;
    int sawPipeModePrepareSample = 0;
    QuantapDSPPrepareCommitSession may = {};
};

void sample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<Env*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSamplePipeModeExecPrepare) {
        env->sawPipeModePrepareSample = 1;
        return;
    }
    if (kind == quantapHostSamplePrepareMay) {
        auto* f = static_cast<QuantapDSPPrepareCommitSession*>(facts);
        f->mayCommit = 0;
        return;
    }
    hostPipeCommitFillNestedDefaults(kind, facts);
}

void install(Env* env) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = sample;
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
}

int32_t actionIndex(const HostPipeCommitTestLog& log, int32_t action) {
    for (size_t i = 0; i < log.actions.size(); ++i) {
        if (log.actions[i] == action) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void testOnPlanRunsMuteWaitDecidePrepareRestore() {
    Env env{};
    install(&env);
    QuantapPipeModeExecStepSession session{};
    session.wantsOn = 1;
    session.isStreaming = 1;
    session.sourceConfirmed = 1;
    session.isUpsamplingEnabled = 1;
    session.jobGeneration = 4;
    session.dspPipeGeneration = 4;
    int32_t cursor = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_exec_run_steps(&session, &cursor), 0);
    QUANTAP_NATIVE_EXPECT_EQ(cursor, 0);
    quantap_host_pipe_bind_ctx(&env);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_exec_run_steps(&session, &cursor), 1);
    quantap_host_pipe_bind_ctx(nullptr);
    quantap_pipe_mode_exec_bind_session(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(cursor, 6);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeModeLastAction, quantapPipeModeExecActionCommitReady);
    const int32_t mute = actionIndex(env.log, quantapPipeModeExecHostStepMuteDone);
    const int32_t wait = actionIndex(env.log, quantapPipeModeExecHostStepWaitSource);
    const int32_t restore = actionIndex(env.log, quantapPipeModeExecHostStepRestoreReady);
    QUANTAP_NATIVE_EXPECT(mute >= 0);
    QUANTAP_NATIVE_EXPECT(wait > mute);
    QUANTAP_NATIVE_EXPECT(restore > wait);
}

void testPrepareOnSamplesThenRunsDSPFlow() {
    Env env{};
    install(&env);
    QuantapPipeModeExecStepSession session{};
    session.step = quantapPipeModeExecStepPrepareOn;
    session.jobGeneration = 4;
    quantap_pipe_mode_exec_prepare_host_flow(&env, &session);
    QUANTAP_NATIVE_EXPECT_EQ(env.sawPipeModePrepareSample, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPPrepareCommitHostLogAbort);
}

} // namespace prepareFlow

} // namespace

int runPipeModeExecStepFlowPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testHostStepAwaitPredicate();
    applyFlow::testNoneSkipsPerform();
    applyFlow::testDutyBitOrder();
    applyFlow::testDeferredDecideStagesWithoutPerform();
    applyFlow::testDeferredMuteYieldsWithoutSampling();
    applyFlow::testDeferredPrepareOffYieldsWithoutSampling();
    applyFlow::testHopCopiesTheHeardVolumeAndPostsIt();
    applyFlow::testDeferredClientKeepsRestartClosed();
    applyFlow::testExecHoldsTheHeardVolumeBehindTheUSBGate();
    applyFlow::testMissingVolumeStaysUnposted();
    prepareFlow::testOnPlanRunsMuteWaitDecidePrepareRestore();
    prepareFlow::testPrepareOnSamplesThenRunsDSPFlow();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_BELT(PipeModeExecStepFlowPolicyTests) {
    if (runPipeModeExecStepFlowPolicyTestsBase() != 0) return 1;
    if (sub_PipeModeExecPerformDoorPolicyTests::runPipeModeExecPerformDoorPolicyTests() != 0) return 1;
    return 0;
}
