#include "SessionExecutionControlState.h"
#include "StartIngestExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionRunnerRun.h"
#include "Control.h"
#include "GridHuntMixExecutionBridge.h"
#include "MixPlaybackBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunContext.h"
#include "NativeTestAssert.hpp"
#include "SessionExecutionRunHandleTestSupport.hpp"
#include "SourceToSink.h"
#include "PolicyTables.h"
#include <cmath>
#include <cstring>

namespace sub_SessionExecutionHostRunBridgeBeltPolicyTests {
namespace {

void testPrepareResumeRewiresWhenMixOwned() {
    BindHandleOwner owner;
    QuantapSessionExecutionMixClockRunSeed seed{};
    seed.mixWriteRate = kPCMRate48000;
    seed.mixWriteAuthorityCode = quantapMixAuthorityGridHunt;
    std::strncpy(seed.mixWriteReason, "resume", sizeof(seed.mixWriteReason) - 1);
    quantap_session_execution_run_shared_bind_mix_clock_run_seed(owner.shared(), &seed);
    owner.shared()->context.parkEpoch = 0;
    quantap_session_execution_run_shared_prepare_resume(
        owner.shared(), 11, 1, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->context.parkEpoch, 11u);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->context.taskCancelled, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(owner.shared()->context.mixWriteReason, "resume") == 0);
}

void testRunContextBindSessionScalars() {
    QuantapSessionExecutionRunContext ctx{};
    QuantapSessionExecutionRunContextSessionScalars scalars{};
    scalars.parkEpoch = 3;
    scalars.jobEpoch = 9;
    scalars.taskCancelled = 1;
    scalars.isStreaming = 1;
    scalars.tapIOArmed = 1;
    scalars.mixDumpDevice = 42;
    scalars.mixWriteRate = 88200.0;
    scalars.mixWriteAuthorityCode = quantapMixAuthorityGridHunt;
    scalars.mixWriteHasPath = 1;
    scalars.mixWritePath = quantapMixPathDisplayTimer;
    scalars.dedupedSameRateRepark = 1;
    scalars.playCandidateBits = 2;
    scalars.playLockedHz = kPCMRate44100;
    scalars.loopbackRate = kPCMRate48000;
    scalars.dspUpsampling = 1;
    scalars.lockOwnsEgress = 0;
    scalars.dspLoopLive = 1;
    scalars.gridHuntParkJobInFlight = 1;
    quantap_session_execution_run_context_bind_session_scalars(&ctx, &scalars);
    QuantapSessionExecutionMixClockOpenSensorScalars sensors{};
    sensors.cadenceHz = 88200.0;
    sensors.abnormalStops = 2;
    quantap_session_execution_run_context_bind_mix_clock_open_sensors(&ctx, &sensors);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.parkEpoch, 3u);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.jobEpoch, 9u);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.taskCancelled, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixDumpDevice, 42u);
    QUANTAP_NATIVE_EXPECT(std::fabs(ctx.mixWriteRate - 88200.0) < 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixWriteHasPath, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixWritePath, quantapMixPathDisplayTimer);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.dspLoopLive, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.gridHuntParkJobInFlight, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(ctx.mixClockOpenCadenceHz - 88200.0) < 0.5);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.mixClockOpenAbnormalStops, 2);
}

} // namespace

int runSessionExecutionHostRunBridgeBeltPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPrepareResumeRewiresWhenMixOwned();
    testRunContextBindSessionScalars();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SessionExecutionHostRunBridgeBeltPolicyTests

namespace {

void testGridHuntMixRunSeedCopiesReasons() {
    QuantapSessionExecutionGridHuntMixRunSeed seed{};
    quantap_session_execution_grid_hunt_mix_run_seed(
        96000.0, 1, "grid hunt park", "grid hunt park pack", &seed);
    QUANTAP_NATIVE_EXPECT_EQ(seed.dedupedSameRateRepark, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(seed.mixWriteRate - 96000.0) < 0.5);
    QUANTAP_NATIVE_EXPECT(std::strcmp(seed.mixWriteReason, "grid hunt park") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(seed.packRebuildReason, "grid hunt park pack") == 0);
}

void testRefreshHuntPackRunContext() {
    QuantapSessionExecutionRunContext ctx{};
    QuantapSessionExecutionHuntPackSensorInputs inputs{};
    inputs.huntPackHz = kPCMRate48000;
    inputs.mixNativeHz = kPCMRate48000;
    inputs.targetRate = 96000.0;
    inputs.targetDepth = 24;
    inputs.targetChannels = 2;
    inputs.targetFloat = 1;
    inputs.bufferRate = 96000.0;
    inputs.bufferDepth = 24;
    inputs.bufferChannels = 2;
    inputs.bufferFloat = 1;
    inputs.dspLoopLive = 1;
    inputs.lockOwnsEgress = 0;
    inputs.dspUpsampling = 1;
    quantap_session_execution_refresh_hunt_pack_run_context(&ctx, &inputs);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.huntPackMixOk, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.huntPackBufferMatches, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.dspLoopLive, 1);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.dspUpsampling, 1);
}

void testGridHuntMixRunSeedBindsAllReasonSlots() {
    BindHandleOwner owner;
    QuantapSessionExecutionGridHuntMixRunSeed seed{};
    seed.mixWriteRate = kPCMRate44100;
    seed.dedupedSameRateRepark = 1;
    std::strncpy(seed.mixWriteReason, "grid", sizeof(seed.mixWriteReason) - 1);
    std::strncpy(seed.mixWriteMixClockReason, "mix", sizeof(seed.mixWriteMixClockReason) - 1);
    std::strncpy(seed.packRebuildReason, "pack", sizeof(seed.packRebuildReason) - 1);
    quantap_session_execution_run_shared_bind_grid_hunt_mix_run_seed(owner.shared(), &seed);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->context.dedupedSameRateRepark, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(owner.shared()->packRebuildReasonStorage, "pack") == 0);
}

void testMixClockRunSeedBindsContextOnShared() {
    BindHandleOwner owner;
    QuantapSessionExecutionMixClockRunSeed seed{};
    seed.mixWriteRate = kPCMRate48000;
    seed.mixWriteAuthorityCode = quantapMixAuthorityGridHunt;
    std::strncpy(seed.mixWriteReason, "picker park", sizeof(seed.mixWriteReason) - 1);
    quantap_session_execution_run_shared_bind_mix_clock_run_seed(owner.shared(), &seed);
    QUANTAP_NATIVE_EXPECT_EQ(owner.shared()->mixWriteContextOwned, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(owner.shared()->context.mixWriteRate - kPCMRate48000) < 0.5);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(owner.shared()->context.mixWriteReason, owner.shared()->mixWriteReasonStorage) == 0);
    quantap_session_execution_run_shared_rewire_mix_write_context(owner.shared());
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(owner.shared()->context.mixWriteReason, owner.shared()->mixWriteReasonStorage) == 0);
}

void testPrepareResumeWiresHostScratchWhenNotOwned() {
    BindHandleOwner owner;
    owner.shared()->mixWriteContextOwned = 0;
    quantap_session_execution_run_shared_prepare_resume(
        owner.shared(), 7, 0, "host-mix", "host-clock", "host-pack");
    QUANTAP_NATIVE_EXPECT(std::strcmp(owner.shared()->context.mixWriteReason, "host-mix") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(owner.shared()->context.mixWriteMixClockReason, "host-clock") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(owner.shared()->context.packRebuildReason, "host-pack") == 0);
}

void testBindHostSessionScalarsAndStrings() {
    QuantapSessionExecutionRunContext ctx{};
    QuantapSessionExecutionRunContextSessionScalars scalars{};
    scalars.mixWriteRate = kPCMRate44100;
    quantap_session_execution_run_context_bind_host_session(&ctx, &scalars, "a", "b", "c");
    QUANTAP_NATIVE_EXPECT(std::fabs(ctx.mixWriteRate - kPCMRate44100) < 0.5);
    QUANTAP_NATIVE_EXPECT(std::strcmp(ctx.mixWriteReason, "a") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(ctx.packRebuildReason, "c") == 0);
}

} // namespace

QUANTAP_NATIVE_TEST(SessionExecutionHostRunBridgePolicyTests) {
    const int before = quantap::native_test::failureCount();
    testGridHuntMixRunSeedCopiesReasons();
    testRefreshHuntPackRunContext();
    testMixClockRunSeedBindsContextOnShared();
    testPrepareResumeWiresHostScratchWhenNotOwned();
    testBindHostSessionScalarsAndStrings();
    testGridHuntMixRunSeedBindsAllReasonSlots();
    const int belt = sub_SessionExecutionHostRunBridgeBeltPolicyTests::runSessionExecutionHostRunBridgeBeltPolicyTests();
    const int after = quantap::native_test::failureCount();
    return (after - before) + belt;
}
