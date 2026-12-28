#include "DSPEngineControlSession.h"
#include "DSPMultiplierSession.h"
#include "HostPipeDSPChromeBridge.h"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"
#include "PolicyTables.h"

namespace {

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
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPMultiplierSessionPolicyTests) {
    testEnableSampleBindsDidClampFromGate();
    testCapsUnresolvedVerdict();
    testLaunchCapsUnknownKeepsSavedOn();
    testLaunchCapsKnownUnsupportedRunsOffAndKeepsStore();
    testLaunchCapsKnownSupportedStaysOn();
}
