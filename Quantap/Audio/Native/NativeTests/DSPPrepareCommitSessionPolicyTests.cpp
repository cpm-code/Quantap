#include "DSPPrepareCommitSession.h"
#include "PipeCommitSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"

#include "DSPPrepareCommitSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"

#include <cstdint>

namespace DSPPrepareCommitSessionPolicyTestsSupport {

struct Env {
    HostPipeCommitTestLog log;
    QuantapDSPPrepareCommitSession may = {};
    QuantapDSPPrepareCommitSession after = {};
    QuantapDSPPrepareCommitSession tail = {};
    int sawTail = 0;
};

inline void sample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<Env*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSamplePrepareMay) {
        auto* f = static_cast<QuantapDSPPrepareCommitSession*>(facts);
        f->mayCommit = env->may.mayCommit;
        f->sessionOn = env->may.sessionOn;
        return;
    }
    if (kind == quantapHostSamplePrepareAfter) {
        auto* f = static_cast<QuantapDSPPrepareCommitSession*>(facts);
        f->sessionOn = env->after.sessionOn;
        f->gateOpen = env->after.gateOpen;
        f->willRebuild = env->after.willRebuild;
        return;
    }
    if (kind == quantapHostSamplePrepareTail) {
        env->tail = *static_cast<QuantapDSPPrepareCommitSession*>(facts);
        env->sawTail = 1;
        return;
    }
    hostPipeCommitFillNestedDefaults(kind, facts);
}

} // namespace DSPPrepareCommitSessionPolicyTestsSupport

#include "NativeTestAssert.hpp"

#include <algorithm>
#include <cstring>

namespace sub_DSPPrepareCommitPerformBridgePolicyTests {
void testPrepareCommitPerformStopDSPYields() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostStopDSP, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapDSPPrepareCommitHostStopDSP);
}

void testPrepareCommitPerformLogAbortStagesText() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
    QuantapDSPPrepareCommitSession session = {};
    session.kind = quantapDSPPrepareCommitKindOn;
    session.jobGeneration = 4;
    session.currentGeneration = 5;
    session.sessionOn = 1;
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostLogAbort, &session);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapDSPPrepareCommitHostLogAbort);
    QUANTAP_NATIVE_EXPECT_EQ(log.texts.size(), 1u);
    QUANTAP_NATIVE_EXPECT(std::strstr(log.texts[0].c_str(), "dsp-on prepare abort") != nullptr);
}

void testPrepareCommitPerformCommitArmsScratchFields() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    QuantapDSPPrepareCommitSession session = {};
    session.kind = quantapDSPPrepareCommitKindOff;
    session.jobGeneration = 9;
    session.mixHz = kPCMRate44100;
    session.offEpoch = 88;
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostCommit, &session);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitKind, quantapPipeCommitKindOff);
    QUANTAP_NATIVE_EXPECT(session.armPipeCommitMixHz == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitGen, 9u);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitOffEpoch, 88u);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitUseOffEpoch, 1);
}

void testPrepareCommitPerformOnCommitNoOffEpoch() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    QuantapDSPPrepareCommitSession session = {};
    session.kind = quantapDSPPrepareCommitKindOn;
    session.jobGeneration = 2;
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostCommit, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitKind, quantapPipeCommitKindOn);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitOffEpoch, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(session.armPipeCommitUseOffEpoch, 0);
}

void testPrepareCommitPerformPushYields() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_prepare_commit_perform(&log, quantapDSPPrepareCommitHostPush, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapDSPPrepareCommitHostPush);
}

void testPrepareCommitPerformIsPrepareOp() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_prepare_commit_perform_is_prepare_op(quantapDSPPrepareCommitHostApplyBuffer), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_prepare_commit_perform_is_prepare_op(quantapPackedPipeRebuildHostLog), 0);
}

int runDSPPrepareCommitPerformBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPrepareCommitPerformStopDSPYields();
    testPrepareCommitPerformLogAbortStagesText();
    testPrepareCommitPerformCommitArmsScratchFields();
    testPrepareCommitPerformOnCommitNoOffEpoch();
    testPrepareCommitPerformPushYields();
    testPrepareCommitPerformIsPrepareOp();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DSPPrepareCommitPerformBridgePolicyTests

namespace {
using namespace DSPPrepareCommitSessionPolicyTestsSupport;

void install(Env*) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = sample;
    cb.perform = hostPipeCommitLogPerform;
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
}

void testOffAbortWithoutRestore() {
    Env env;
    env.may.mayCommit = 0;
    env.may.sessionOn = 0;
    install(&env);
    quantap_dsp_prepare_commit_flow(&env, quantapDSPPrepareCommitKindOff, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPPrepareCommitHostStopDSP);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[1], quantapDSPPrepareCommitHostLogAbort);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 2u);
}

void testOffAbortRestoresWhenSessionOn() {
    Env env;
    env.may.mayCommit = 0;
    env.may.sessionOn = 1;
    install(&env);
    quantap_dsp_prepare_commit_flow(&env, quantapDSPPrepareCommitKindOff, 0, 0);
    QUANTAP_NATIVE_EXPECT(env.log.actions.size() >= 3u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPPrepareCommitHostStopDSP);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[1], quantapDSPPrepareCommitHostLogAbort);
    QUANTAP_NATIVE_EXPECT(
        std::find(
            env.log.actions.begin(),
            env.log.actions.end(),
            quantapDSPPrepareCommitHostRestoreAbort) != env.log.actions.end());
    QUANTAP_NATIVE_EXPECT_EQ(env.sawTail, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.tail.tail, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.tail.aborting, 1);
}

void testPublishAbortAdvancesPhaseWithoutHostCtx() {
    QuantapDSPPrepareCommitSession facts{};
    facts.kind = quantapDSPPrepareCommitKindOff;
    facts.aborting = 1;
    facts.phase = quantapDSPPrepareCommitPhaseTail;
    quantap_dsp_prepare_commit_publish(nullptr, &facts, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(facts.needsFacts, 1);
    QUANTAP_NATIVE_EXPECT_EQ(facts.phase, quantapDSPPrepareCommitPhaseRebuild);
}

void testPublishAbortPerformsRestoreWhenHostCtx() {
    Env env;
    install(&env);
    QuantapDSPPrepareCommitSession facts{};
    facts.kind = quantapDSPPrepareCommitKindOff;
    facts.aborting = 1;
    facts.phase = quantapDSPPrepareCommitPhaseTail;
    quantap_dsp_prepare_commit_publish(&env, &facts, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPPrepareCommitHostRestoreAbort);
    QUANTAP_NATIVE_EXPECT_EQ(facts.needsFacts, 1);
    QUANTAP_NATIVE_EXPECT_EQ(facts.phase, quantapDSPPrepareCommitPhaseRebuild);
}

void testPublishVolumeAndBufferWhenGateOpen() {
    Env env;
    install(&env);
    QuantapDSPPrepareCommitSession facts{};
    facts.kind = quantapDSPPrepareCommitKindOn;
    facts.sessionOn = 1;
    facts.gateOpen = 1;
    facts.deferShrink = 0;
    facts.willRebuild = 0;
    facts.phase = quantapDSPPrepareCommitPhaseTail;
    quantap_dsp_prepare_commit_publish(&env, &facts, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 2u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPPrepareCommitHostApplyVolume);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[1], quantapDSPPrepareCommitHostApplyBuffer);
    QUANTAP_NATIVE_EXPECT_EQ(facts.phase, quantapDSPPrepareCommitPhaseDone);
}

void testOnCommitPushesChain() {
    Env env;
    env.may.mayCommit = 1;
    env.may.sessionOn = 1;
    env.after.sessionOn = 1;
    env.after.gateOpen = 1;
    env.after.willRebuild = 0;
    install(&env);
    quantap_dsp_prepare_commit_flow(&env, quantapDSPPrepareCommitKindOn, 0, 0);
    const auto commit = std::find(
        env.log.actions.begin(), env.log.actions.end(), quantapDSPPrepareCommitHostCommit);
    QUANTAP_NATIVE_EXPECT(commit != env.log.actions.end());
    const auto push = std::find(
        commit, env.log.actions.end(), quantapDSPPrepareCommitHostPush);
    QUANTAP_NATIVE_EXPECT(push != env.log.actions.end());
    // The remembered chain is one host perform right after the push.
    QUANTAP_NATIVE_EXPECT(push != env.log.actions.end() && push + 1 != env.log.actions.end());
    if (push != env.log.actions.end() && push + 1 != env.log.actions.end()) {
        QUANTAP_NATIVE_EXPECT_EQ(*(push + 1), quantapDSPPrepareCommitHostApplyChain);
    }
}

void testPrepareCommitSampleMayFill() {
    QuantapDSPPrepareCommitSampleMayIn in{};
    in.kind = quantapDSPPrepareCommitKindOff;
    in.jobGeneration = 3;
    in.currentGeneration = 3;
    in.sessionDSPOn = 0;
    QuantapDSPPrepareCommitSession out{};
    quantap_dsp_prepare_commit_sample_may_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayCommit, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.sessionOn, 0);
    in.sessionDSPOn = 1;
    quantap_dsp_prepare_commit_sample_may_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayCommit, 0);
}

void testPrepareCommitSampleAfterGate() {
    QuantapDSPPrepareCommitSampleAfterIn in{};
    in.kind = quantapDSPPrepareCommitKindOn;
    in.sessionOn = 1;
    in.isStreaming = 1;
    in.gridPhase = 0;
    in.targetHz = kPCMRate48000;
    in.minRate = kPCMRate44100;
    in.pipeMatches = 0;
    QuantapDSPPrepareCommitSampleAfterOut out{};
    QuantapDSPPrepareCommitSession session = {};
    quantap_dsp_prepare_commit_sample_after_bind(&in, &session, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.targetRateOK, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.willRebuild, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateOpen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.willRebuild, 1);
}

void testPrepareCommitLogAbortLine() {
    char buf[96] = {};
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_prepare_commit_log_abort_line(
            quantapDSPPrepareCommitKindOn, 5, 6, 1, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "dsp-on prepare abort") != nullptr);
}

void testPrepareCommitBridgeDecide() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_prepare_commit_volume_gate_label(quantapDSPPrepareCommitKindOff), "Off commit volume") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_prepare_commit_volume_gate_label(quantapDSPPrepareCommitKindOn), "On commit volume") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_prepare_commit_on_will_rebuild(1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_prepare_commit_on_will_rebuild(1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_prepare_commit_on_will_rebuild(0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_prepare_commit_pipe_commit_kind(quantapDSPPrepareCommitKindOff), quantapPipeCommitKindOff);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_prepare_commit_pipe_commit_kind(quantapDSPPrepareCommitKindOn), quantapPipeCommitKindOn);
    char label[32] = {};
    int32_t rebuild = -1;
    quantap_dsp_prepare_commit_sample_after_fill(
        quantapDSPPrepareCommitKindOn, 1, 1, 0, label, 32, &rebuild);
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "On commit volume") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(rebuild, 1);
}

void testNullIsNoop() {
    Env env;
    install(&env);
    quantap_dsp_prepare_commit_flow(nullptr, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
}

} // namespace

int runDSPPrepareCommitSessionPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPrepareCommitSampleMayFill();
    testPrepareCommitSampleAfterGate();
    testPrepareCommitLogAbortLine();
    testPrepareCommitBridgeDecide();
    testNullIsNoop();
    testOffAbortWithoutRestore();
    testOffAbortRestoresWhenSessionOn();
    testOnCommitPushesChain();
    testPublishAbortAdvancesPhaseWithoutHostCtx();
    testPublishAbortPerformsRestoreWhenHostCtx();
    testPublishVolumeAndBufferWhenGateOpen();
    return quantap::native_test::failureCount() - start;
}

int runDSPPrepareCommitSessionPolicyTestsMore();

QUANTAP_NATIVE_TEST(DSPPrepareCommitSessionPolicyTests) {
    if (runDSPPrepareCommitSessionPolicyTestsBase() != 0) return 1;
    if (sub_DSPPrepareCommitPerformBridgePolicyTests::runDSPPrepareCommitPerformBridgePolicyTests() != 0) return 1;
    if (runDSPPrepareCommitSessionPolicyTestsMore() != 0) return 1;
    return 0;
}

namespace more_section {

namespace {
using namespace DSPPrepareCommitSessionPolicyTestsSupport;

void testBoundOnCommitCoalescesDutiesIntoSingleEffect() {
    Env env;
    env.may.mayCommit = 1;
    env.may.sessionOn = 1;
    env.after.sessionOn = 1;
    env.after.gateOpen = 1;
    env.after.willRebuild = 0;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sessionHostBound = 1;
    cb.sample = sample;
    cb.perform = [](void* ctx, int32_t action) {
        static_cast<Env*>(ctx)->log.actions.push_back(action);
    };
    hostPipeCommitInstall(cb);
    quantap_dsp_prepare_commit_flow(&env, quantapDSPPrepareCommitKindOn, 0, 0);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        std::count(
            env.log.actions.begin(),
            env.log.actions.end(),
            static_cast<int32_t>(quantapDSPPrepareCommitHostApplyEffect)),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        std::count(
            env.log.actions.begin(),
            env.log.actions.end(),
            static_cast<int32_t>(quantapDSPPrepareCommitHostPush)),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        std::count(
            env.log.actions.begin(),
            env.log.actions.end(),
            static_cast<int32_t>(quantapDSPPrepareCommitHostApplyChain)),
        0);
}

} // namespace

int runDSPPrepareCommitSessionPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testBoundOnCommitCoalescesDutiesIntoSingleEffect();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDSPPrepareCommitSessionPolicyTestsMore() { return more_section::runDSPPrepareCommitSessionPolicyTestsMore(); }
