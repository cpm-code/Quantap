#include "PackedPipeRebuildSession.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeCommitTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "NativeTestHostPipeEnv.hpp"
#include <cstring>
#include <string>
#include "HostPipeSamplePolicyBridge.h"
#include "PolicyTables.h"
#include "HostPipeCommitCallbacks.h"
#include "PCMRingBridge.h"
#include "SessionExecutionPlayPath.h"
#include "ReadyOutputSession.h"
#include <thread>

namespace sub_PackedPipeRebuildSampleBridgePolicyTests {
void testPackedPipeRebuildSampleBindTargetRate() {
    QuantapPackedPipeRebuildSampleBindIn in{};
    in.targetRate = 96000.0;
    in.minRate = kPCMRate44100;
    QuantapPackedPipeRebuildSession session{};
    QuantapPackedPipeRebuildSampleBindOut bind{};
    quantap_packed_pipe_rebuild_sample_bind(&in, &session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(session.targetRateOK, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.targetRate, 96000.0);
    in.targetRate = 8000.0;
    quantap_packed_pipe_rebuild_sample_bind(&in, &session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(session.targetRateOK, 0);
}

void testPackedPipeRebuildSampleBindReasonPins() {
    QuantapPackedPipeRebuildSampleBindIn in{};
    in.minRate = kPCMRate44100;
    in.targetRate = kPCMRate44100;
    in.reason = "depth hop";
    in.targetShortLabel = "44.1k/24";
    QuantapPackedPipeRebuildSession session{};
    QuantapPackedPipeRebuildSampleBindOut bind{};
    quantap_packed_pipe_rebuild_sample_bind(&in, &session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(session.reason, "depth hop"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::strcmp(session.targetShortLabel, "44.1k/24"), 0);
}

void testPackedPipeRebuildSampleBindDACEngaged() {
    QuantapPackedPipeRebuildSampleBindIn in{};
    in.isLive = 0;
    in.isExclusive = 1;
    in.monitorLive = 0;
    in.minRate = kPCMRate44100;
    in.targetRate = kPCMRate48000;
    QuantapPackedPipeRebuildSession session{};
    QuantapPackedPipeRebuildSampleBindOut bind{};
    quantap_packed_pipe_rebuild_sample_bind(&in, &session, &bind);
    QUANTAP_NATIVE_EXPECT_EQ(session.dacEngaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.targetRateOK, 1);
}

void testPackedPipeApplyPublishesCatalogFormats() {
    quantap_play_path_clear();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_apply(kPCMRate48000, 24, 2, 6, 24), 0);
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(1 << 26);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    if (ring == nullptr) return;
    QuantapSessionExecutionPlayBindings path{};
    path.packRing = ring;
    int hostTag = 3;
    path.hostSession = &hostTag;
    quantap_play_path_publish(&path);
    const int bits[] = {16, 24, 32};
    for (double hz : kPCMRates) {
        for (int depth : bits) {
            const int width = depth / 8;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_apply(hz, depth, 2, width * 2, depth), 1);
            const QuantapPCMRingFormat got = quantap_pcm_ring_load_format(ring);
            QUANTAP_NATIVE_EXPECT_NEAR(got.sampleRate, hz);
            QUANTAP_NATIVE_EXPECT_EQ(got.bitDepth, depth);
            QUANTAP_NATIVE_EXPECT_EQ(got.channels, 2);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_pipe_apply(0.0, 24, 2, 6, 24), 0);
    quantap_play_path_clear();
    quantap_pcm_ring_storage_destroy(ring);
}

void testPackedPipeRebuildMixLiveSampleBind() {
    QuantapPackedPipeRebuildMixLiveSampleIn in{};
    in.sourceToSinkLive = 1;
    in.clockMatches = 1;
    in.clientMatches = 1;
    in.ringMatches = 1;
    in.afterOffProgram = 0;
    QuantapPackedPipeRebuildSession session{};
    quantap_packed_pipe_rebuild_mix_live_sample_bind(&in, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.usbSets, 0);
    in.sourceToSinkLive = 0;
    quantap_packed_pipe_rebuild_mix_live_sample_bind(&in, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.usbSets, 1);
}

int runPackedPipeRebuildSampleBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPackedPipeRebuildSampleBindTargetRate();
    testPackedPipeRebuildSampleBindReasonPins();
    testPackedPipeRebuildSampleBindDACEngaged();
    testPackedPipeRebuildMixLiveSampleBind();
    testPackedPipeApplyPublishesCatalogFormats();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PackedPipeRebuildSampleBridgePolicyTests

namespace sub_PackedPipeRebuildSessionPolicyTests {
namespace {

struct Env {
    HostPipeCommitTestLog log;
    QuantapPackedPipeRebuildSession facts = {};
};

void sample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<Env*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSamplePackedRebuild) {
        auto* f = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        *f = env->facts;
        return;
    }
    if (kind == quantapHostSamplePackedRebuildMixLive) {
        static_cast<QuantapPackedPipeRebuildSession*>(facts)->usbSets =
            env->facts.usbSets;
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

void testLifecycleBlocksAssignsAndSyncs() {
    Env env;
    env.facts.lifecycleBlocks = 1;
    env.facts.targetRateOK = 1;
    install(&env);
    quantap_packed_pipe_rebuild_flow(&env, "reason", 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        env.log.actions[0], quantapPackedPipeRebuildHostAssignFormat);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[1], quantapPackedPipeRebuildHostSyncUI);
    QUANTAP_NATIVE_EXPECT(env.log.texts[0] == "reason");
}

void testLifecycleBlocksLowRateSyncsOnly() {
    Env env;
    env.facts.lifecycleBlocks = 1;
    env.facts.targetRateOK = 0;
    install(&env);
    quantap_packed_pipe_rebuild_flow(&env, nullptr, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapPackedPipeRebuildHostSyncUI);
}

void testStreamingMismatchRebuildsDownstream() {
    Env env;
    env.facts.lifecycleBlocks = 0;
    env.facts.rebuildKernel = 1;
    env.facts.targetRateOK = 1;
    env.facts.isStreaming = 1;
    env.facts.pipeMatches = 0;
    install(&env);
    quantap_packed_pipe_rebuild_flow(&env, nullptr, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapPackedPipeRebuildHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(
        env.log.actions[1], quantapPackedPipeRebuildHostRebuildDownstream);
}

void testNullIsNoop() {
    Env env;
    install(&env);
    quantap_packed_pipe_rebuild_flow(nullptr, nullptr, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 0u);
}

void testBoundRebuildCoalescesAssignAndSyncIntoSingleEffect() {
    Env env;
    env.facts.lifecycleBlocks = 1;
    env.facts.targetRateOK = 1;
    static uint32_t sDuties = 0;
    sDuties = 0;
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sessionHostBound = 1;
    cb.sample = sample;
    cb.perform = [](void* ctx, int32_t action) {
        static_cast<Env*>(ctx)->log.actions.push_back(action);
        if (action == quantapPackedPipeRebuildHostApplyEffect) {
            const QuantapHostEffect* eff = quantap_host_pipe_bound_effect();
            sDuties = eff != nullptr ? eff->duties : 0u;
        }
    };
    cb.setText = hostPipeCommitLogSetText;
    hostPipeCommitInstall(cb);
    quantap_packed_pipe_rebuild_flow(&env, "reason", 1, 0);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    if (!env.log.actions.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(
            env.log.actions[0], static_cast<int32_t>(quantapPackedPipeRebuildHostApplyEffect));
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        sDuties,
        static_cast<uint32_t>(
            quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI));
}

void testBoundOffMainRebuildOpensReadyWithoutWaitingForSwift() {
    quantap_play_path_clear();
    QuantapSessionExecutionPlayBindings path{};
    int hostTag = 3;
    path.hostSession = &hostTag;
    quantap_play_path_publish(&path);

    QuantapDownstreamPipeFacts facts{};
    facts.targetRate = kPCMRate48000;
    facts.targetBits = 24;
    facts.targetChannels = 2;
    facts.bytesPerFrame = 6;
    facts.contentBits = 24;
    quantap_host_pipe_publish_downstream(&facts);

    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.sample = [](void*, int32_t, void*) {};
    cb.perform = hostPipeCommitLogPerform;
    quantap_host_pipe_commit_callbacks_register(&cb);

    std::thread worker([&] { quantap_run_rebuild_downstream(&log); });
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 0u);
    int32_t audioDone = 0;
    quantap_downstream_host(nullptr, nullptr, nullptr, &audioDone, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(audioDone, 1);

    quantap_host_pipe_drain_pending_performs();
    QUANTAP_NATIVE_EXPECT(log.actions.size() >= 2u);
    if (!log.actions.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(
            log.actions[0], static_cast<int32_t>(quantapPackedPipeRebuildHostApplyEffect));
    }
    int sawReady = 0;
    for (int32_t action : log.actions) {
        if (action >= quantapReadyOutputHostDisableIngest &&
            action <= quantapReadyOutputHostLogFormat) {
            sawReady = 1;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(sawReady, 1);

    quantap_host_pipe_publish_downstream(nullptr);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    quantap_play_path_clear();
}

} // namespace

int runPackedPipeRebuildSessionPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testNullIsNoop();
    testLifecycleBlocksAssignsAndSyncs();
    testLifecycleBlocksLowRateSyncsOnly();
    testStreamingMismatchRebuildsDownstream();
    testBoundRebuildCoalescesAssignAndSyncIntoSingleEffect();
    testBoundOffMainRebuildOpensReadyWithoutWaitingForSwift();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PackedPipeRebuildSessionPolicyTests

void testPackedPipeRebuildPerformIsDuty() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_pipe_rebuild_perform_is_duty(quantapPackedPipeRebuildHostLog), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_pipe_rebuild_perform_is_duty(quantapPackedPipeRebuildHostSample), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_pipe_rebuild_perform_is_duty(quantapPackedPipeRebuildHostAdopt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_pipe_rebuild_perform_is_duty(quantapPackedPipeRebuildHostDiscontinuity), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_packed_pipe_rebuild_perform_is_duty(quantapPackedPipeRebuildHostAssignFormat), 1);
}

void testPackedPipeRebuildPerformAdoptYields() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    quantap_packed_pipe_rebuild_perform(&log, quantapPackedPipeRebuildHostAdopt, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    if (log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapPackedPipeRebuildHostAdopt);
    }
}

void testPackedPipeRebuildPerformAssignYields() {
    HostPipeCommitTestLog log = {};
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = hostPipeCommitLogPerform;
    hostPipeCommitInstall(cb);
    QuantapPackedPipeRebuildSession session = {};
    quantap_packed_pipe_rebuild_perform(&log, quantapPackedPipeRebuildHostAssignFormat, &session);
    QUANTAP_NATIVE_EXPECT_EQ(log.actions.size(), 1u);
    if (log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(log.actions[0], quantapPackedPipeRebuildHostAssignFormat);
    }
}

void testPackedPipeRebuildPerformLogStagesThenYields() {
    NativeTestHostPipeEnv env;
    env.installLogPipe();
    env.install(env.cb);
    QuantapPackedPipeRebuildSession session = {};
    std::strncpy(session.reason, "hop", sizeof(session.reason));
    std::strncpy(session.targetShortLabel, "96k/24", sizeof(session.targetShortLabel));
    quantap_packed_pipe_rebuild_perform(&env.log, quantapPackedPipeRebuildHostLog, &session);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.texts.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.actions.size(), 1u);
    if (env.log.actions.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(env.log.actions[0], quantapPackedPipeRebuildHostLog);
    }
    if (!env.log.texts.empty()) {
        QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("hop") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("96k/24") != std::string::npos);
    }
}

void testPackedPipeRebuildPerformMixLiveLogStages() {
    NativeTestHostPipeEnv env;
    env.installLogPipe();
    env.install(env.cb);
    QuantapPackedPipeRebuildSession session = {};
    std::strncpy(session.reason, "off", sizeof(session.reason));
    std::strncpy(session.targetShortLabel, "44.1k", sizeof(session.targetShortLabel));
    quantap_packed_pipe_rebuild_perform(
        &env.log, quantapPackedPipeRebuildHostAdoptNoRestamp, &session);
    QUANTAP_NATIVE_EXPECT_EQ(env.log.texts.size(), 1u);
    if (!env.log.texts.empty()) {
        QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("Mix live") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(env.log.texts[0].find("no DAC restamp") != std::string::npos);
    }
}

static int runPackedPipeRebuildPerformBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPackedPipeRebuildPerformIsDuty();
    testPackedPipeRebuildPerformAdoptYields();
    testPackedPipeRebuildPerformAssignYields();
    testPackedPipeRebuildPerformLogStagesThenYields();
    testPackedPipeRebuildPerformMixLiveLogStages();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(PackedPipeRebuildPerformBridgePolicyTests) {
    if (runPackedPipeRebuildPerformBridgePolicyTestsBase() != 0) {
        quantap_host_pipe_commit_callbacks_register(nullptr);
        return 1;
    }
    if (sub_PackedPipeRebuildSampleBridgePolicyTests::runPackedPipeRebuildSampleBridgePolicyTests() != 0) {
        quantap_host_pipe_commit_callbacks_register(nullptr);
        return 1;
    }
    if (sub_PackedPipeRebuildSessionPolicyTests::runPackedPipeRebuildSessionPolicyTests() != 0) {
        quantap_host_pipe_commit_callbacks_register(nullptr);
        return 1;
    }
    quantap_host_pipe_commit_callbacks_register(nullptr);
    return 0;
}
