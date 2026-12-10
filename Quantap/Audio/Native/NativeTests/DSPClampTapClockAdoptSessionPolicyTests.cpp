#include "DSPEngineControlSession.h"
#include "DSPMultiplierSession.h"
#include "DSPTapClockAdoptSession.h"
#include "GridHuntInternal.hpp"
#include "HostPipeCommitCallbacks.h"
#include "NativeTestAssert.hpp"
#include "NativeTestHostPipeEnv.hpp"

#include <cstring>
#include <string>

namespace {

void testClampDecideNullOut() {
    quantap_dsp_clamp_decide(1, 1, "help", nullptr);
}

void testClampSessionOffDoesNotClamp() {
    QuantapDSPClampPlanOut plan{};
    plan.didClamp = 1;
    quantap_dsp_clamp_decide(0, 1, "help", &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logLine[0], '\0');
}

void testClampUnblockedDoesNotClamp() {
    QuantapDSPClampPlanOut plan{};
    quantap_dsp_clamp_decide(1, 0, "help", &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logLine[0], '\0');
}

void testClampBlockedSessionOnClampsAndLogs() {
    QuantapDSPClampPlanOut plan{};
    quantap_dsp_clamp_decide(1, 1, "pointless", &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(plan.logLine, "DSP off — pointless") == 0);
}

void testClampEmptyHelpClampsWithoutLog() {
    QuantapDSPClampPlanOut plan{};
    quantap_dsp_clamp_decide(1, 1, "", &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logLine[0], '\0');
    quantap_dsp_clamp_decide(1, 1, nullptr, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.didClamp, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logLine[0], '\0');
}

void testClampLongHelpKeepsNinetyFiveBytes() {
    const std::string help(120, 'h');
    QuantapDSPClampPlanOut plan{};
    quantap_dsp_clamp_decide(1, 1, help.c_str(), &plan);
    QUANTAP_NATIVE_EXPECT(std::string(plan.logLine) == "DSP off — " + std::string(95, 'h'));
}

int32_t pullTapClock(QuantapDSPTapClockAdoptSession* session) {
    return quantap_dsp_tap_clock_adopt_session_step(session);
}

void testTapClockNullIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(nullptr), quantapDSPTapClockAdoptHostDone);
}

void testTapClockSessionOffSkips() {
    QuantapDSPTapClockAdoptSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSample);
    session.sessionOn = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostDone);
}

void testTapClockCancelledSkips() {
    QuantapDSPTapClockAdoptSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSample);
    session.sessionOn = 1;
    session.cancelled = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostDone);
}

void testTapClockWaitsWhileInFlightThenSkipsAdopt() {
    QuantapDSPTapClockAdoptSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSample);
    session.sessionOn = 1;
    session.inFlight = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostWait);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSample);
    session.sessionOn = 1;
    session.inFlight = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostResolveTap);
    QUANTAP_NATIVE_EXPECT_EQ(
        pullTapClock(&session), quantapDSPTapClockAdoptHostComputeMultiplier);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSampleAdopt);
    session.mustAdopt = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostDone);
}

void testTapClockSampleRequestDrainClearsHasRequest() {
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = quantapDSPTapClockAdoptHostSample;
    in.sessionOn = 1;
    in.inFlight = 0;
    in.tapHz = kPCMRate44100;
    in.ringHz = kPCMRate48000;
    in.liveMultiplier = 2;
    in.wantMultiplier = 2;
    QuantapDSPTapClockAdoptSession out{};
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_at(nullptr, kPCMRate48000, 1);
    quantap_dsp_tap_clock_adopt_sample_host(&in, &out, &scratch);
    QUANTAP_NATIVE_EXPECT(scratch.hasRequest != 0);
    in.ringHz = kPCMRate44100;
    quantap_dsp_tap_clock_adopt_sample_host(&in, &out, &scratch);
    QUANTAP_NATIVE_EXPECT_EQ(scratch.requestHas, 0);
}

void testTapClockSampleLiveAdoptGate() {
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = quantapDSPTapClockAdoptHostSampleAdopt;
    in.sessionOn = 1;
    in.tapHz = kPCMRate48000;
    in.ringHz = kPCMRate48000;
    in.liveMultiplier = 2;
    in.wantMultiplier = 2;
    QuantapDSPTapClockAdoptSession out{};
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_sample_host(&in, &out, &scratch);
    QUANTAP_NATIVE_EXPECT_EQ(out.mustAdopt, 0);
    in.ringHz = kPCMRate44100;
    quantap_dsp_tap_clock_adopt_sample_host(&in, &out, &scratch);
    QUANTAP_NATIVE_EXPECT_EQ(out.mustAdopt, 1);
}

void testTapClockAdoptsWhenGateSaysSo() {
    QuantapDSPTapClockAdoptSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSample);
    session.sessionOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostResolveTap);
    QUANTAP_NATIVE_EXPECT_EQ(
        pullTapClock(&session), quantapDSPTapClockAdoptHostComputeMultiplier);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostSampleAdopt);
    session.mustAdopt = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostMarkInFlight);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostReconfigure);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostClearInFlight);
    QUANTAP_NATIVE_EXPECT_EQ(pullTapClock(&session), quantapDSPTapClockAdoptHostDone);
}

struct TapClockFlowEnv {
    NativeTestHostPipeEnv pipe;
    int sawInFlightDuringReconfigure = 0;
    int reconfigureCalls = 0;
};

void tapClockFlowSample(void*, int32_t kind, void* rawFacts) {
    if (kind != quantapHostSampleDSPTapClockAdopt || rawFacts == nullptr) {
        return;
    }
    auto* out = static_cast<QuantapDSPTapClockAdoptSession*>(rawFacts);
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = out->op;
    in.sessionOn = 1;
    in.inFlight = 0;
    in.tapHz = kPCMRate48000;
    in.musicBits = 24;
    in.musicChannels = 2;
    in.ringHz = kPCMRate44100;
    in.liveMultiplier = 2;
    in.wantMultiplier = 2;
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_sample_host(&in, out, &scratch);
}

void tapClockFlowReconfigure(void* rawCtx) {
    auto* env = static_cast<TapClockFlowEnv*>(rawCtx);
    env->reconfigureCalls += 1;
    env->sawInFlightDuringReconfigure = quantap_dsp_tap_clock_is_in_flight();
}

void testTapClockFlowManagesInFlightAndLogsInCpp() {
    TapClockFlowEnv env;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sample = tapClockFlowSample;
    cb.perform = [](void* rawCtx, int32_t op) {
        auto* e = static_cast<TapClockFlowEnv*>(rawCtx);
        if (op == quantapDSPTapClockAdoptHostReconfigure) {
            tapClockFlowReconfigure(rawCtx);
        }
        hostPipeCommitLogPerform(&e->pipe.log, op);
    };
    cb.setText = [](void* rawCtx, int32_t slot, const char* s) {
        auto* e = static_cast<TapClockFlowEnv*>(rawCtx);
        hostPipeCommitLogSetText(&e->pipe.log, slot, s);
    };
    env.pipe.install(cb);

    storeAudioLockedBits(24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tap_clock_is_in_flight(), 0);
    quantap_dsp_tap_clock_adopt_at(&env, kPCMRate48000, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.reconfigureCalls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(env.sawInFlightDuringReconfigure, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tap_clock_is_in_flight(), 0);
    double forcedHz = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tap_clock_take_ingress(&forcedHz), 1);
    QUANTAP_NATIVE_EXPECT_EQ(forcedHz, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(!env.pipe.log.texts.empty());
    if (!env.pipe.log.texts.empty()) {
        QUANTAP_NATIVE_EXPECT(env.pipe.log.texts.back().find("48 kHz") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(env.pipe.log.texts.back().find("2") != std::string::npos);
    }
    storeAudioLockedBits(0);
}

void tapClockBitsSample(void*, int32_t kind, void* rawFacts) {
    if (kind != quantapHostSampleDSPTapClockAdopt || rawFacts == nullptr) return;
    auto* out = static_cast<QuantapDSPTapClockAdoptSession*>(rawFacts);
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = out->op;
    in.sessionOn = 1;
    in.tapHz = 96000.0;
    in.musicBits = 16;
    in.musicChannels = 2;
    in.ringHz = 96000.0;
    in.liveMultiplier = 1;
    in.wantMultiplier = 1;
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_sample_host(&in, out, &scratch);
}

void tapClockNoBitsSample(void*, int32_t kind, void* rawFacts) {
    if (kind != quantapHostSampleDSPTapClockAdopt || rawFacts == nullptr) return;
    auto* out = static_cast<QuantapDSPTapClockAdoptSession*>(rawFacts);
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = out->op;
    in.sessionOn = 1;
    in.tapHz = 96000.0;
    in.musicBits = 0;
    in.musicChannels = 2;
    in.ringHz = 96000.0;
    in.liveMultiplier = 1;
    in.wantMultiplier = 1;
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_sample_host(&in, out, &scratch);
}

void installTapClockSample(TapClockFlowEnv* env, void (*sample)(void*, int32_t, void*)) {
    QuantapHostPipeCommitCallbacks cb{};
    cb.sample = sample;
    cb.perform = [](void* rawCtx, int32_t op) {
        auto* e = static_cast<TapClockFlowEnv*>(rawCtx);
        if (op == quantapDSPTapClockAdoptHostReconfigure) {
            tapClockFlowReconfigure(rawCtx);
        }
        hostPipeCommitLogPerform(&e->pipe.log, op);
    };
    cb.setText = [](void* rawCtx, int32_t slot, const char* s) {
        auto* e = static_cast<TapClockFlowEnv*>(rawCtx);
        hostPipeCommitLogSetText(&e->pipe.log, slot, s);
    };
    env->pipe.install(cb);
}

void tapClockStaleHostSample(void*, int32_t kind, void* rawFacts) {
    if (kind != quantapHostSampleDSPTapClockAdopt || rawFacts == nullptr) return;
    auto* out = static_cast<QuantapDSPTapClockAdoptSession*>(rawFacts);
    QuantapDSPTapClockAdoptSampleLiveIn in{};
    in.op = out->op;
    in.sessionOn = 1;
    in.tapHz = 96000.0;
    in.musicBits = 16;
    in.musicChannels = 8;
    in.ringHz = 96000.0;
    in.liveMultiplier = 1;
    in.wantMultiplier = 1;
    QuantapDSPTapClockAdoptSampleHostOut scratch{};
    quantap_dsp_tap_clock_adopt_sample_host(&in, out, &scratch);
}

void testTapClockAdoptPrefersLockedBitsAndSkipsWithoutThem() {
    storeAudioLockedBits(24);
    TapClockFlowEnv env;
    installTapClockSample(&env, tapClockBitsSample);
    quantap_dsp_tap_clock_adopt_at(&env, 96000.0, 1);
    double hz = 0;
    int bits = 0;
    int channels = 0;
    int reconfigure = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure), 1);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(channels, 2);
    storeAudioLockedBits(24);
    TapClockFlowEnv staleHost;
    installTapClockSample(&staleHost, tapClockStaleHostSample);
    quantap_dsp_tap_clock_adopt_at(&staleHost, 96000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure), 1);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(channels, 2);
    storeAudioLockedBits(0);
    TapClockFlowEnv skipped;
    installTapClockSample(&skipped, tapClockNoBitsSample);
    quantap_dsp_tap_clock_adopt_at(&skipped, 96000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure), 0);
    QUANTAP_NATIVE_EXPECT_EQ(skipped.reconfigureCalls, 0);
    storeAudioLockedBits(0);
    TapClockFlowEnv hostBitsOnly;
    installTapClockSample(&hostBitsOnly, tapClockStaleHostSample);
    quantap_dsp_tap_clock_adopt_at(&hostBitsOnly, 96000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_multiplier_take(&hz, &bits, &channels, &reconfigure), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hostBitsOnly.reconfigureCalls, 0);
    storeAudioLockedBits(0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPClampTapClockAdoptSessionPolicyTests) {
    testClampDecideNullOut();
    testClampSessionOffDoesNotClamp();
    testClampUnblockedDoesNotClamp();
    testClampBlockedSessionOnClampsAndLogs();
    testClampEmptyHelpClampsWithoutLog();
    testClampLongHelpKeepsNinetyFiveBytes();
    testTapClockNullIsDone();
    testTapClockSessionOffSkips();
    testTapClockCancelledSkips();
    testTapClockWaitsWhileInFlightThenSkipsAdopt();
    testTapClockSampleRequestDrainClearsHasRequest();
    testTapClockSampleLiveAdoptGate();
    testTapClockAdoptsWhenGateSaysSo();
    testTapClockFlowManagesInFlightAndLogsInCpp();
    testTapClockAdoptPrefersLockedBitsAndSkipsWithoutThem();
}
