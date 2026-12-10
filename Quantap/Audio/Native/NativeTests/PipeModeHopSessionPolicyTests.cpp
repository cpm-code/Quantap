#include "PipeModeHopSession.h"
#include "PipeModeDoor.h"
#include "NativeTestAssert.hpp"

#include <cstring>

#include "PipeModeHopSession.h"
#include "PipeModeDoor.h"
#include "NativeTestAssert.hpp"

#include <cstring>

namespace PipeModeHopSessionPolicyTestsSupport {

inline int32_t pull(QuantapPipeModeHopSession* session) {
    return quantap_pipe_mode_hop_session_step(session);
}

inline void expect(QuantapPipeModeHopSession* session, int32_t op) {
    QUANTAP_NATIVE_EXPECT_EQ(pull(session), op);
}

inline void sampleOffMixReady(QuantapPipeModeHopSession* session) {
    session->diagnosticPersist = 0;
    session->persist = 1;
    session->wantOn = 0;
    session->sessionOn = 0;
    session->pipeMode = quantapPipeModeMixReady;
    session->blocked = 0;
    session->streaming = 0;
    session->isPreview = 0;
    session->holdIsHolding = 0;
    session->holdsReadyUSB = 1;
}

inline void sampleOnFromOff(QuantapPipeModeHopSession* session) {
    sampleOffMixReady(session);
    session->wantOn = 1;
}

} // namespace PipeModeHopSessionPolicyTestsSupport

namespace {
using namespace PipeModeHopSessionPolicyTestsSupport;

void testNullIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(pull(nullptr), quantapPipeModeHopHostDone);
}

void testDiagnosticPersistSkips() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.diagnosticPersist = 1;
    expect(&session, quantapPipeModeHopHostDone);
}

void testBlockedWantOnLogsAndStops() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.blocked = 1;
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    QUANTAP_NATIVE_EXPECT_EQ(session.profileOn, 1);
    expect(&session, quantapPipeModeHopHostLogBlock);
    expect(&session, quantapPipeModeHopHostDone);
}

void testAlreadyReadyOnSkips() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.sessionOn = 1;
    session.engineOn = 1;
    session.pipeMode = quantapPipeModeMixTimesLReady;
    expect(&session, quantapPipeModeHopHostDone);
}

void testReadyOnWithEngineOffInstalls() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.sessionOn = 1;
    session.engineOn = 0;
    session.pipeMode = quantapPipeModeMixTimesLReady;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
}

void testOffWhileEngineStillOnDoesNotStopEarly() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    session.engineOn = 1;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
}

void testAlreadyReadyOffPersistSetsUserChoseOff() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    expect(&session, quantapPipeModeHopHostSetUserChoseOff);
    expect(&session, quantapPipeModeHopHostDone);
}

void testOffWhileTransitioningAndStillOnContinues() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    session.wantOn = 0;
    session.sessionOn = 1;
    session.pipeMode = quantapPipeModeTransitioningOff;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
}

void testDuplicateOffClickSkipsOnceSessionIsOff() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    session.pipeMode = quantapPipeModeTransitioningOff;
    expect(&session, quantapPipeModeHopHostDone);
}

void testDuplicateOnClickSkips() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.pipeMode = quantapPipeModeTransitioningOn;
    expect(&session, quantapPipeModeHopHostDone);
}

void testAlreadyOnMixReadyBailsAfterTransition() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.sessionOn = 1;
    session.engineOn = 1;
    session.pipeMode = quantapPipeModeMixReady;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeMode, quantapPipeModeTransitioningOn);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostDone);
}

void testPreviewOnReachesReady() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.persist = 0;
    session.isPreview = 1;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
    QUANTAP_NATIVE_EXPECT_EQ(session.armSessionNow, 1);
    expect(&session, quantapPipeModeHopHostBumpOnGen);
    expect(&session, quantapPipeModeHopHostClearUserChoseOff);
    expect(&session, quantapPipeModeHopHostAllowOversampled);
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    expect(&session, quantapPipeModeHopHostComputeMultiplier);
    expect(&session, quantapPipeModeHopHostRefreshTapEgressLead);
    expect(&session, quantapPipeModeHopHostAdoptLastStage);
    expect(&session, quantapPipeModeHopHostLogEnabled);
    expect(&session, quantapPipeModeHopHostPublishDelayVisual);
    QUANTAP_NATIVE_EXPECT_EQ(session.rebuild, 0);
    expect(&session, quantapPipeModeHopHostPushSettings);
    expect(&session, quantapPipeModeHopHostApplyChain);
    expect(&session, quantapPipeModeHopHostApplyVolume);
    expect(&session, quantapPipeModeHopHostApplyBuffer);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeMode, quantapPipeModeMixTimesLReady);
    expect(&session, quantapPipeModeHopHostLogReady);
    expect(&session, quantapPipeModeHopHostDone);
}

} // namespace

int runPipeModeHopSessionPolicyTestsMore();

QUANTAP_NATIVE_BELT(PipeModeHopSessionPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testNullIsDone();
    testDiagnosticPersistSkips();
    testBlockedWantOnLogsAndStops();
    testAlreadyReadyOnSkips();
    testReadyOnWithEngineOffInstalls();
    testOffWhileEngineStillOnDoesNotStopEarly();
    testAlreadyReadyOffPersistSetsUserChoseOff();
    testOffWhileTransitioningAndStillOnContinues();
    testDuplicateOffClickSkipsOnceSessionIsOff();
    testDuplicateOnClickSkips();
    testAlreadyOnMixReadyBailsAfterTransition();
    testPreviewOnReachesReady();
    if (runPipeModeHopSessionPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace PipeModeHopSessionPolicyTestsSupport;

void testStreamingSessionOnEngineOffStillComputes() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.sessionOn = 1;
    session.engineOn = 0;
    session.streaming = 1;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostBumpOnGen);
    QUANTAP_NATIVE_EXPECT_EQ(session.armSessionNow, 0);
    expect(&session, quantapPipeModeHopHostClearUserChoseOff);
    expect(&session, quantapPipeModeHopHostWritePrefs);
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    expect(&session, quantapPipeModeHopHostComputeMultiplier);
}

void testStreamingOnSpawnsWithoutArming() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.streaming = 1;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostBumpOnGen);
    QUANTAP_NATIVE_EXPECT_EQ(session.armSessionNow, 0);
    expect(&session, quantapPipeModeHopHostClearUserChoseOff);
    expect(&session, quantapPipeModeHopHostWritePrefs);
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    expect(&session, quantapPipeModeHopHostLogEnabled);
    expect(&session, quantapPipeModeHopHostPublishDelayVisual);
    QUANTAP_NATIVE_EXPECT_EQ(session.rebuild, 1);
    expect(&session, quantapPipeModeHopHostSpawnOnPlan);
    expect(&session, quantapPipeModeHopHostDone);
}

void testMonitorOnPushesThenSpawns() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
    expect(&session, quantapPipeModeHopHostBumpOnGen);
    expect(&session, quantapPipeModeHopHostClearUserChoseOff);
    expect(&session, quantapPipeModeHopHostAllowOversampled);
    expect(&session, quantapPipeModeHopHostWritePrefs);
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    expect(&session, quantapPipeModeHopHostComputeMultiplier);
    expect(&session, quantapPipeModeHopHostRefreshTapEgressLead);
    expect(&session, quantapPipeModeHopHostAdoptLastStage);
    expect(&session, quantapPipeModeHopHostLogEnabled);
    expect(&session, quantapPipeModeHopHostPublishDelayVisual);
    expect(&session, quantapPipeModeHopHostPushSettings);
    expect(&session, quantapPipeModeHopHostApplyChain);
    expect(&session, quantapPipeModeHopHostApplyVolume);
    expect(&session, quantapPipeModeHopHostApplyBuffer);
    expect(&session, quantapPipeModeHopHostSpawnOnPlan);
    expect(&session, quantapPipeModeHopHostDone);
}

void testOffFromOnSpawnsOffPlan() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    session.wantOn = 0;
    session.sessionOn = 1;
    session.pipeMode = quantapPipeModeMixTimesLReady;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    QUANTAP_NATIVE_EXPECT_EQ(session.pipeMode, quantapPipeModeTransitioningOff);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
    expect(&session, quantapPipeModeHopHostSetUserChoseOff);
    expect(&session, quantapPipeModeHopHostClearDSPAB);
    expect(&session, quantapPipeModeHopHostSetMultiplierOne);
    expect(&session, quantapPipeModeHopHostBumpOffGen);
    expect(&session, quantapPipeModeHopHostArmOffGate);
    expect(&session, quantapPipeModeHopHostWritePrefs);
    expect(&session, quantapPipeModeHopHostUpdateProfile);
    expect(&session, quantapPipeModeHopHostComputeMultiplier);
    expect(&session, quantapPipeModeHopHostRefreshTapEgressLead);
    expect(&session, quantapPipeModeHopHostLogEnabled);
    expect(&session, quantapPipeModeHopHostPublishDelayVisual);
    expect(&session, quantapPipeModeHopHostPushSettings);
    expect(&session, quantapPipeModeHopHostSpawnOffPlan);
    expect(&session, quantapPipeModeHopHostDone);
}

void testCancelPendingSourceArmContinuesOff() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOffMixReady(&session);
    session.pipeMode = quantapPipeModeTransitioningOn;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    QUANTAP_NATIVE_EXPECT_EQ(session.cancelPending, 1);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
}

void testClearsStaleHoldBeforeArm() {
    QuantapPipeModeHopSession session{};
    expect(&session, quantapPipeModeHopHostSample);
    sampleOnFromOff(&session);
    session.isPreview = 1;
    session.persist = 0;
    session.holdsReadyUSB = 0;
    session.holdIsHolding = 1;
    expect(&session, quantapPipeModeHopHostClearAutoOff);
    expect(&session, quantapPipeModeHopHostSetPipeMode);
    expect(&session, quantapPipeModeHopHostLogTransition);
    expect(&session, quantapPipeModeHopHostClearHold);
    expect(&session, quantapPipeModeHopHostSetSessionEnabled);
}

void testCollectEffectCoalescesPreviewAndOffAndDuplicateNoOp() {
    QuantapPipeModeHopSession preview{};
    sampleOnFromOff(&preview);
    preview.persist = 0;
    preview.isPreview = 1;
    quantap_pipe_mode_hop_bind_reason(&preview, "preview-test");
    QuantapPipeModeHopEffect effect{};
    quantap_pipe_mode_hop_collect_effect(&preview, &effect);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutySetPipeMode) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(effect.pipeMode, quantapPipeModeMixTimesLReady);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutyBumpOnGen) != 0);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutyApplyBuffer) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(effect.transitionLog, "preview-test") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(effect.readyLog, "preview-test") != nullptr);

    QuantapPipeModeHopSession off{};
    sampleOffMixReady(&off);
    off.wantOn = 0;
    off.sessionOn = 1;
    off.pipeMode = quantapPipeModeMixTimesLReady;
    quantap_pipe_mode_hop_collect_effect(&off, &effect);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutyBumpOffGen) != 0);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutyWriteLocalDACPrefs) != 0);
    QUANTAP_NATIVE_EXPECT((effect.duties & quantapPipeModeHopDutySpawnOffPlan) != 0);

    QuantapPipeModeHopSession dup{};
    sampleOnFromOff(&dup);
    dup.sessionOn = 1;
    dup.engineOn = 1;
    dup.pipeMode = quantapPipeModeMixTimesLReady;
    quantap_pipe_mode_hop_collect_effect(&dup, &effect);
    QUANTAP_NATIVE_EXPECT_EQ(effect.duties, static_cast<uint32_t>(quantapPipeModeHopDutyNone));
    QUANTAP_NATIVE_EXPECT_EQ(effect.transitionLog[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(effect.readyLog[0], '\0');
}

} // namespace

int runPipeModeHopSessionPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testStreamingSessionOnEngineOffStillComputes();
    testStreamingOnSpawnsWithoutArming();
    testMonitorOnPushesThenSpawns();
    testOffFromOnSpawnsOffPlan();
    testCancelPendingSourceArmContinuesOff();
    testClearsStaleHoldBeforeArm();
    testCollectEffectCoalescesPreviewAndOffAndDuplicateNoOp();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runPipeModeHopSessionPolicyTestsMore() { return more_section::runPipeModeHopSessionPolicyTestsMore(); }
