#include "PipeModeExecApply.h"
#include "DSPPrepareCommitSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "PipeModeBridge.h"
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
#include "SourceToSinkSessionPathTestSupport.hpp"

namespace sub_PipeModeExecPerformBridgePolicyTests {
namespace sub_PipeModeExecSampleBridgePolicyTests {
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

int runPipeModeExecSampleBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPipeModeExecPrepareBindPrepareOn();
    testPipeModeExecPrepareBindPrepareOff();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PipeModeExecSampleBridgePolicyTests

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

static int runPipeModeExecPerformBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPipeModeExecPerformIsDutyRejectsStep();
    testPipeModeExecPerformStepYieldsSwift();
    testPipeModeExecPerformStepRouting();
    return quantap::native_test::failureCount() - start;
}

int runPipeModeExecPerformBridgePolicyTests() {
    if (runPipeModeExecPerformBridgePolicyTestsBase() != 0) return 1;
    if (sub_PipeModeExecSampleBridgePolicyTests::runPipeModeExecSampleBridgePolicyTests() != 0) return 1;
    return 0;
}
} // namespace sub_PipeModeExecPerformBridgePolicyTests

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

void install(Env*) {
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

    using namespace quantap::sourcesink::session_path_test;
    enableHarness();
    LiveSessionSlot live;
    QUANTAP_NATIVE_EXPECT(live.claimLive() && live.slot != nullptr);
    initLockedSlot(*live.slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*live.slot), 0);
    work.control = live.control;
    quantap_pipe_mode_plan_commit_posts(&work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePosted, 1);
    quantap_control_pump(live.control, UINT32_MAX);
    QuantapDACVolumeRequest posted{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(live.control, &posted), 1);
    expectVolume(posted, 1);
    live.slot->hal.unit = nullptr;
    result.volumePosted = 0;
    quantap_pipe_mode_plan_commit_posts(&work, &result);
    QUANTAP_NATIVE_EXPECT_EQ(result.volumePosted, 1);
    shutdownSlot(*live.slot);
    live.release();
    disableHarness();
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

void testCommitPostsVolumeBeforeSessionOnDSPOffAndAfterOnDSPOn() {
    QuantapControl* control = quantap_control_create(
        quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);

    // Leaving DSP (dspOn == 0): DAC volume must be lowered BEFORE post_session clears DSP attenuation.
    QuantapPipeModeHostWork offWork{};
    offWork.control = control;
    QuantapPipeModePlanResult offResult{};
    offResult.settingsCount = 1;
    offResult.settings[0].op = quantapControlSessionSettings;
    offResult.settings[0].dspOn = 0;
    offResult.volumePending = 1;
    offResult.volume = heardVolume();
    quantap_pipe_mode_plan_commit_posts(&offWork, &offResult);
    QUANTAP_NATIVE_EXPECT_EQ(offResult.volumePosted, 1);

    std::vector<int32_t> offOrder;
    for (int i = 0; i < 8; ++i) {
        QuantapControlSnapshot before{};
        quantap_control_read_snapshot(control, &before);
        quantap_control_pump(control, 1);
        QuantapControlSnapshot after{};
        quantap_control_read_snapshot(control, &after);
        if (after.commandsApplied == before.commandsApplied) {
            break;
        }
        if (after.lastCommandKind == quantapControlCommandDACSetVolume ||
            after.lastCommandKind == quantapControlCommandSession) {
            offOrder.push_back(after.lastCommandKind);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(offOrder.size(), 2u);
    if (offOrder.size() == 2) {
        QUANTAP_NATIVE_EXPECT_EQ(offOrder[0], static_cast<int32_t>(quantapControlCommandDACSetVolume));
        QUANTAP_NATIVE_EXPECT_EQ(offOrder[1], static_cast<int32_t>(quantapControlCommandSession));
    }

    // Entering DSP (dspOn == 1): post_session must enable DSP attenuation BEFORE raising DAC gain.
    QuantapPipeModeHostWork onWork{};
    onWork.control = control;
    QuantapPipeModePlanResult onResult{};
    onResult.settingsCount = 1;
    onResult.settings[0].op = quantapControlSessionSettings;
    onResult.settings[0].dspOn = 1;
    onResult.volumePending = 1;
    onResult.volume = heardVolume();
    onResult.volume.pcmGain = 1.0f;
    quantap_pipe_mode_plan_commit_posts(&onWork, &onResult);
    QUANTAP_NATIVE_EXPECT_EQ(onResult.volumePosted, 1);

    std::vector<int32_t> onOrder;
    for (int i = 0; i < 8; ++i) {
        QuantapControlSnapshot before{};
        quantap_control_read_snapshot(control, &before);
        quantap_control_pump(control, 1);
        QuantapControlSnapshot after{};
        quantap_control_read_snapshot(control, &after);
        if (after.commandsApplied == before.commandsApplied) {
            break;
        }
        if (after.lastCommandKind == quantapControlCommandDACSetVolume ||
            after.lastCommandKind == quantapControlCommandSession) {
            onOrder.push_back(after.lastCommandKind);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(onOrder.size(), 2u);
    if (onOrder.size() == 2) {
        QUANTAP_NATIVE_EXPECT_EQ(onOrder[0], static_cast<int32_t>(quantapControlCommandSession));
        QUANTAP_NATIVE_EXPECT_EQ(onOrder[1], static_cast<int32_t>(quantapControlCommandDACSetVolume));
    }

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

void install(Env*) {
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
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_run_segment(&session, &cursor, nullptr),
        quantapSessionExecRunStopped);
    QUANTAP_NATIVE_EXPECT_EQ(cursor, 0);
    quantap_host_pipe_bind_ctx(&env);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipe_mode_exec_run_segment(&session, &cursor, nullptr),
        quantapSessionExecRunFinished);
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
    applyFlow::testCommitPostsVolumeBeforeSessionOnDSPOffAndAfterOnDSPOn();
    prepareFlow::testOnPlanRunsMuteWaitDecidePrepareRestore();
    prepareFlow::testPrepareOnSamplesThenRunsDSPFlow();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(PipeModeExecStepFlowPolicyTests) {
    if (runPipeModeExecStepFlowPolicyTestsBase() != 0) {
        quantap_host_pipe_commit_callbacks_register(nullptr);
        return 1;
    }
    if (sub_PipeModeExecPerformBridgePolicyTests::runPipeModeExecPerformBridgePolicyTests() != 0) {
        quantap_host_pipe_commit_callbacks_register(nullptr);
        return 1;
    }
    quantap_host_pipe_commit_callbacks_register(nullptr);
    return 0;
}
