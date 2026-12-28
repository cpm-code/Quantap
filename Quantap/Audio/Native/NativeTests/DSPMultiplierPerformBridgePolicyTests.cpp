#include "DSPMultiplierSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "NativeTestHostPipeEnv.hpp"
#include <string>
#include <thread>

namespace sub_DSPMultiplierSampleBridgePolicyTests {
void testMultiplierSamplePreambleBindsReconfigure() {
    QuantapDSPMultiplierSession session = {};
    session.op = 0;
    quantap_dsp_multiplier_sample_preamble(1, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.reconfigure, 1);
}

void testMultiplierSamplePreambleSkipsWhenOpSet() {
    QuantapDSPMultiplierSession session = {};
    session.op = quantapDSPMultiplierHostSampleEnable;
    session.reconfigure = 0;
    quantap_dsp_multiplier_sample_preamble(1, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.reconfigure, 0);
}

void testMultiplierSampleEnablePolicyFill() {
    QuantapDSPMultiplierSession session = {};
    QuantapDSPMultiplierSampleEnableIn enableIn = {};
    enableIn.sessionOn = 1;
    quantap_dsp_multiplier_sample_policy_fill(
        quantapDSPMultiplierHostSampleEnable, &enableIn, nullptr, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.sessionOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.didClamp, 0);
}

void testMultiplierSampleApplyDelegatesToFill() {
    QuantapDSPMultiplierSession session = {};
    QuantapDSPMultiplierApplySampleIn sample = {};
    sample.musicHz = kPCMRate48000;
    sample.modeTyped = 1;
    sample.modeFactorOrZero = 0;
    sample.modeRaw = 0;
    sample.currentMultiplier = 1;
    sample.isAuto = 1;
    sample.maxRendererRate = 192000;
    double rates[] = {kPCMRate44100, kPCMRate48000, kPCMRate96000, kPCMRate192000};
    int depths[] = {24};
    sample.rates = rates;
    sample.rateCount = 4;
    sample.bitDepths = depths;
    sample.depthCount = 1;
    quantap_dsp_multiplier_sample_policy_fill(
        quantapDSPMultiplierHostSampleApply, nullptr, &sample, &session);
    QUANTAP_NATIVE_EXPECT(session.liveMultiplier >= 2);
    QUANTAP_NATIVE_EXPECT_EQ(session.changed, 1);
}

int runDSPMultiplierSampleBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testMultiplierSamplePreambleBindsReconfigure();
    testMultiplierSamplePreambleSkipsWhenOpSet();
    testMultiplierSampleEnablePolicyFill();
    testMultiplierSampleApplyDelegatesToFill();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DSPMultiplierSampleBridgePolicyTests

void testMultiplierPerformSampleOpsNoOp() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_perform(&log, quantapDSPMultiplierHostSampleApply, nullptr);
    quantap_dsp_multiplier_perform(&log, quantapDSPMultiplierHostClamp, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(log.actions.size()), 0);
}

void testMultiplierPerformYieldRoutes() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_perform(&log, quantapDSPMultiplierHostApply, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapDSPMultiplierHostApply);
}

void testMultiplierApplySampleFillMatrix() {
    struct Case {
        int32_t noSharedModes;
        int32_t expectedMayEnable;
        int32_t expectedChanged;
    };
    const Case kCases[] = {
        {0, 1, 1},
        {1, 0, -1},
    };
    double rates[] = {kPCMRate44100, kPCMRate48000, kPCMRate96000, kPCMRate192000};
    int depths[] = {24};
    for (const auto& c : kCases) {
        QuantapDSPMultiplierSession session = {};
        QuantapDSPMultiplierApplySampleIn sample = {};
        sample.musicHz = kPCMRate48000;
        sample.modeTyped = 1;
        sample.noSharedModes = c.noSharedModes;
        sample.currentMultiplier = 1;
        sample.isAuto = 1;
        sample.maxRendererRate = 192000;
        sample.rates = rates;
        sample.rateCount = 4;
        sample.bitDepths = depths;
        sample.depthCount = 1;
        quantap_dsp_multiplier_apply_sample_fill(&sample, &session);
        QUANTAP_NATIVE_EXPECT_EQ(session.mayEnable, c.expectedMayEnable);
        if (c.expectedMayEnable != 0) {
            QUANTAP_NATIVE_EXPECT(session.liveMultiplier >= 2);
        }
        if (c.expectedChanged >= 0) {
            QUANTAP_NATIVE_EXPECT_EQ(session.changed, c.expectedChanged);
        }
    }
}

void testMultiplierPerformLogStagesThenYields() {
    NativeTestHostPipeEnv env;
    env.installLogPipe();
    env.install(env.cb);
    QuantapDSPMultiplierSession session = {};
    session.logKind = quantapDSPMultiplierLogAuto;
    session.liveMultiplier = 4;
    session.maxRendererRate = 192000;
    quantap_dsp_multiplier_perform(&env.log, quantapDSPMultiplierHostLog, &session);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapDSPMultiplierHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.texts.size(), 1u);
    QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("Auto-Upsample") != std::string::npos);
}

struct MultiplierFlowProbe {
    HostPipeCommitTestLog log;
    int32_t sessionOn = 1;
    int32_t blocked = 0;
    int32_t lastDidClamp = -1;
};

void multiplierFlowSample(void* ctx, int32_t kind, void* facts) {
    auto* probe = static_cast<MultiplierFlowProbe*>(ctx);
    probe->log.samples.push_back(kind);
    if (kind != quantapHostSampleDSPMultiplier || facts == nullptr) {
        return;
    }
    auto* session = static_cast<QuantapDSPMultiplierSession*>(facts);
    if (session->op == quantapDSPMultiplierHostSampleEnable) {
        QuantapDSPMultiplierSampleEnableIn enableIn = {};
        enableIn.sessionOn = probe->sessionOn;
        enableIn.blocked = probe->blocked;
        quantap_dsp_multiplier_sample_policy_fill(
            session->op, &enableIn, nullptr, session);
    }
    if (session->op == quantapDSPMultiplierHostDone) {
        probe->lastDidClamp = session->didClamp;
    }
}

void multiplierFlowPerform(void* ctx, int32_t action) {
    static_cast<MultiplierFlowProbe*>(ctx)->log.actions.push_back(action);
}

void testMultiplierFlowStopsAfterFirstClampWhenGateBlocks() {
    MultiplierFlowProbe probe = {};
    probe.sessionOn = 1;
    probe.blocked = 1;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = multiplierFlowSample;
    cb.perform = multiplierFlowPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_flow(&probe);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(probe.lastDidClamp, 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(probe.log.actions.size()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(probe.log.actions[0], quantapDSPMultiplierHostClamp);
}

void testMultiplierFlowContinuesWhenGateAllows() {
    MultiplierFlowProbe probe = {};
    probe.sessionOn = 1;
    probe.blocked = 0;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = multiplierFlowSample;
    cb.perform = multiplierFlowPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_flow(&probe);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(probe.lastDidClamp, 0);
    QUANTAP_NATIVE_EXPECT(!probe.log.actions.empty());
    QUANTAP_NATIVE_EXPECT_EQ(probe.log.actions[0], quantapDSPMultiplierHostClamp);
    // With apply sample left at defaults, mayEnable is 0, so the flow clamps again
    // instead of stopping after the first clamp.
    QUANTAP_NATIVE_EXPECT(probe.log.actions.size() >= 2u);
    QUANTAP_NATIVE_EXPECT_EQ(probe.log.actions[1], quantapDSPMultiplierHostClamp);
}

void testMultiplierFlowBoundCoalescesClampAndApplyEffects() {
    MultiplierFlowProbe probe = {};
    probe.sessionOn = 1;
    probe.blocked = 0;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sessionHostBound = 1;
    cb.sample = [](void* ctx, int32_t kind, void* facts) {
        multiplierFlowSample(ctx, kind, facts);
        if (kind == quantapHostSampleDSPMultiplier && facts != nullptr) {
            auto* session = static_cast<QuantapDSPMultiplierSession*>(facts);
            if (session->op == quantapDSPMultiplierHostSampleApply) {
                session->mayEnable = 1;
                session->liveMultiplier = 2;
                session->changed = 1;
            }
        }
    };
    cb.perform = multiplierFlowPerform;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_flow(&probe);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(probe.log.actions.size(), 1u);
    if (!probe.log.actions.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(
            probe.log.actions[0], static_cast<int32_t>(quantapDSPMultiplierHostApplyEffect));
    }

    // Second-clamp path (blocked == 0, mayEnable == 0) skips first clamp and emits second clamp.
    MultiplierFlowProbe secondClamp = {};
    secondClamp.sessionOn = 1;
    secondClamp.blocked = 0;
    cb.sample = multiplierFlowSample;
    hostPipeCommitInstall(cb);
    quantap_dsp_multiplier_flow(&secondClamp);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(secondClamp.log.actions.size(), 1u);
    if (!secondClamp.log.actions.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(
            secondClamp.log.actions[0], static_cast<int32_t>(quantapDSPMultiplierHostApplyEffect));
    }
}

void testBoundOffMainClampKeepsSampledDecisionUntilDrain() {
    QuantapDSPMultiplierSampleEnableIn enable{};
    enable.sessionOn = 1;
    enable.blocked = 1;
    QuantapDSPMultiplierApplySampleIn apply{};
    apply.musicHz = 48'000.0;
    apply.modeTyped = 1;
    apply.currentMultiplier = 2;
    quantap_host_pipe_publish_multiplier(0, 48'000.0, 24, 2, &enable, &apply);

    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void*, int32_t, void*) {};
    cb.perform = [](void* ctx, int32_t action) {
        hostPipeCommitLogPerform(ctx, action);
        const QuantapHostEffect* effect = quantap_host_pipe_bound_effect();
        if (effect != nullptr && (effect->duties & quantapDSPMultiplierDutyClamp) != 0) {
            quantap_host_pipe_note_effect_clamped(1);
        }
    };
    hostPipeCommitInstall(cb);

    std::thread worker([&] { quantap_dsp_multiplier_flow(&log); });
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);

    quantap_host_pipe_drain_pending_performs();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    if (!log.actions.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(
            log.actions[0], static_cast<int32_t>(quantapDSPMultiplierHostApplyEffect));
    }

    quantap_host_pipe_publish_multiplier(0, 0, 0, 0, nullptr, nullptr);
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

static int runDSPMultiplierPerformBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testMultiplierPerformSampleOpsNoOp();
    testMultiplierFlowStopsAfterFirstClampWhenGateBlocks();
    testMultiplierFlowContinuesWhenGateAllows();
    testMultiplierFlowBoundCoalescesClampAndApplyEffects();
    testBoundOffMainClampKeepsSampledDecisionUntilDrain();
    testMultiplierPerformYieldRoutes();
    testMultiplierPerformLogStagesThenYields();
    testMultiplierApplySampleFillMatrix();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(DSPMultiplierPerformBridgePolicyTests) {
    if (runDSPMultiplierPerformBridgePolicyTestsBase() != 0) return 1;
    if (sub_DSPMultiplierSampleBridgePolicyTests::runDSPMultiplierSampleBridgePolicyTests() != 0) return 1;
    return 0;
}
