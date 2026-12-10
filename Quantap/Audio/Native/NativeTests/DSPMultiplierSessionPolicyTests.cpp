#include "DSPEngineControlSession.h"
#include "DSPMultiplierSession.h"
#include "HostPipeDSPChromeDoor.h"
#include "MixPlaybackDoor.h"
#include "NativeTestAssert.hpp"
#include "PolicyTables.h"

namespace {

int32_t pull(QuantapDSPMultiplierSession* session) {
    return quantap_dsp_multiplier_session_step(session);
}

void sampleEnabled(QuantapDSPMultiplierSession* session) {
    session->sessionOn = 1;
}

void sampleApplyLive(
    QuantapDSPMultiplierSession* session,
    int changed,
    int reconfigure,
    int preview,
    int loopLive,
    int isAuto) {
    session->liveMultiplier = 4;
    session->mayEnable = 1;
    session->changed = changed;
    session->reconfigure = reconfigure;
    session->isPreview = preview;
    session->dspLoopIsLive = loopLive;
    session->isAuto = isAuto;
    session->maxRendererRate = 192000;
}

void testNullIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(pull(nullptr), quantapDSPMultiplierHostDone);
}

void testSessionOffSkips() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    session.sessionOn = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testFirstClampStops() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void fillEnable(QuantapDSPMultiplierSession* session, int32_t sessionOn, int32_t blocked) {
    QuantapDSPMultiplierSampleEnableIn enableIn{};
    enableIn.sessionOn = sessionOn;
    enableIn.blocked = blocked;
    quantap_dsp_multiplier_sample_policy_fill(
        quantapDSPMultiplierHostSampleEnable, &enableIn, nullptr, session);
}

void testEnableSampleBindsDidClampFromGate() {
    QuantapDSPMultiplierSession keep{};
    fillEnable(&keep, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(keep.sessionOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(keep.didClamp, 0);

    QuantapDSPMultiplierSession off{};
    fillEnable(&off, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(off.sessionOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(off.didClamp, 0);

    QuantapDSPMultiplierSession clamp{};
    fillEnable(&clamp, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(clamp.sessionOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(clamp.didClamp, 1);
}

void testFirstClampStopsWhenEnableSampleFindsBlock() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    fillEnable(&session, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.didClamp, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testMayEnableFalseClamps() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 0, 1, 0, 0, 1);
    session.mayEnable = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testUnchangedSkipsLogAndReconfigureWhenLive() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 0, 1, 0, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testUnchangedReconfiguresWhenIdle() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 0, 1, 0, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testChangedLogsAutoAndReconfigures() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 1, 1, 0, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSyncAB);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapDSPMultiplierLogAuto);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testChangedManualSkipsReconfigureInPreview() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 1, 1, 1, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSyncAB);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapDSPMultiplierLogManual);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

void testChangedWithoutReconfigureFlagLogsOnly() {
    QuantapDSPMultiplierSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&session);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostClamp);
    session.didClamp = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSampleApply);
    sampleApplyLive(&session, 1, 0, 0, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostApply);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostSyncAB);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapDSPMultiplierHostDone);
}

struct LaunchCaps {
    int unknown;
    int noSharedModes;
    const double* rates;
    int rateCount;
    const int* depths;
    int depthCount;
};

QuantapDSPMultiplierApplySampleIn autoSample(const LaunchCaps& caps) {
    QuantapDSPMultiplierApplySampleIn in{};
    in.musicHz = kPCMRate44100;
    in.modeTyped = 1;
    in.modeFactorOrZero = 0;
    in.isAuto = 1;
    in.capsUnknown = caps.unknown;
    in.ratesEmpty = caps.rateCount == 0 ? 1 : 0;
    in.noSharedModes = caps.noSharedModes;
    in.rates = caps.rates;
    in.rateCount = caps.rateCount;
    in.bitDepths = caps.depths;
    in.depthCount = caps.depthCount;
    return in;
}

int clampBlocked(const QuantapDSPMultiplierSession& sampled) {
    QuantapDSPEnableGateSampleIn gateIn{};
    gateIn.pointless = 0;
    gateIn.capsUnresolved = sampled.capsUnresolved;
    QuantapDSPEnableGateSampleOut gateOut{};
    quantap_dsp_enable_gate_sample_fill(&gateIn, &gateOut);
    return sampled.mayEnable == 0 ? 1 : gateOut.blocked;
}

int clampRuns(int blocked) {
    QuantapDSPClampPlanOut plan{};
    quantap_dsp_clamp_decide(1, blocked, "", &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, blocked != 0 ? 1 : 0);
    return plan.didClamp;
}

void testCapsUnresolvedVerdict() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_caps_unresolved(1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_caps_unresolved(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_caps_unresolved(0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_caps_unresolved(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(0, 1), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_enable_block(0, 0), -1);
}

void testLaunchCapsUnknownKeepsSavedOn() {
    const LaunchCaps caps{1, 0, nullptr, 0, nullptr, 0};
    const QuantapDSPMultiplierApplySampleIn in = autoSample(caps);
    QuantapDSPMultiplierSession session{};
    quantap_dsp_multiplier_apply_sample_fill(&in, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.capsUnresolved, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.mayEnable, 1);
    QUANTAP_NATIVE_EXPECT_EQ(clampRuns(clampBlocked(session)), 0);
    QuantapDSPMultiplierSession flow{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&flow);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostClamp);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostSampleApply);
    quantap_dsp_multiplier_apply_sample_fill(&in, &flow);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostDone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_endpoint_reconcile_action(1, 1, 0, 0, 0, 0, 0, 0), quantapDSPEndpointKeep);
}

void testLaunchCapsKnownUnsupportedRunsOffAndKeepsStore() {
    const LaunchCaps caps{0, 1, nullptr, 0, nullptr, 0};
    const QuantapDSPMultiplierApplySampleIn in = autoSample(caps);
    QuantapDSPMultiplierSession session{};
    quantap_dsp_multiplier_apply_sample_fill(&in, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.capsUnresolved, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.mayEnable, 0);
    QUANTAP_NATIVE_EXPECT_EQ(clampRuns(clampBlocked(session)), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_endpoint_reconcile_action(1, 1, 1, 0, 0, 0, 0, 0),
        quantapDSPEndpointSessionOffPreserveStore);
}

void testLaunchCapsKnownSupportedStaysOn() {
    static const double kRates[] = {kPCMRate44100, kPCMRate88200, kPCMRate176400, kPCMRate352800};
    static const int kDepths[] = {24, 32};
    const LaunchCaps caps{0, 0, kRates, 4, kDepths, 2};
    const QuantapDSPMultiplierApplySampleIn in = autoSample(caps);
    QuantapDSPMultiplierSession session{};
    quantap_dsp_multiplier_apply_sample_fill(&in, &session);
    QUANTAP_NATIVE_EXPECT_EQ(session.capsUnresolved, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.mayEnable, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.liveMultiplier >= 2 ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(clampRuns(clampBlocked(session)), 0);
    QuantapDSPMultiplierSession flow{};
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostSampleEnable);
    sampleEnabled(&flow);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostClamp);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostSampleApply);
    quantap_dsp_multiplier_apply_sample_fill(&in, &flow);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&flow), quantapDSPMultiplierHostApply);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPMultiplierSessionPolicyTests) {
    testNullIsDone();
    testSessionOffSkips();
    testFirstClampStops();
    testEnableSampleBindsDidClampFromGate();
    testFirstClampStopsWhenEnableSampleFindsBlock();
    testMayEnableFalseClamps();
    testUnchangedSkipsLogAndReconfigureWhenLive();
    testUnchangedReconfiguresWhenIdle();
    testChangedLogsAutoAndReconfigures();
    testChangedManualSkipsReconfigureInPreview();
    testChangedWithoutReconfigureFlagLogsOnly();
    testCapsUnresolvedVerdict();
    testLaunchCapsUnknownKeepsSavedOn();
    testLaunchCapsKnownUnsupportedRunsOffAndKeepsStore();
    testLaunchCapsKnownSupportedStaysOn();
}
