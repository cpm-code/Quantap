#include "MixPlaybackDoor.h"
#include <atomic>
#include <limits>
#include <thread>
#include "NativeTestAssert.hpp"

namespace {

void testHALMonitorSafeFallbackSkipsBuiltin() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_safe_fallback_id(11, 2, 9), 11u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_safe_fallback_id(0, 2, 9), 9u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_safe_fallback_id(0, 2, 2), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_safe_fallback_id(0, 2, 0), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_adopt_replacement(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_adopt_replacement(4, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_adopt_replacement(4, 0), 1);
}

void testHALMonitorResolve() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(7, 1, 3, 9, 1, 1), 7u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(7, 0, 3, 9, 1, 1), 3u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(7, 0, 0, 9, 1, 1), 9u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(7, 0, 0, 9, 0, 1), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(0, 0, 0, 0, 0, 0), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_resolve_id(0, 0, 5, 9, 1, 1), 5u);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_contains(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_contains(3, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_contains(3, 1), 1);
}

void testHALMonitorPickShouldRetarget() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(117, 117), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(117, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(117, 119), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_pick_should_retarget(0, 117), 1);
    // Refresh assigns selectedMonitorID first, so applyMonitorOutputSelection would Stop on every refresh.
    const uint32_t alreadyAssigned = 117;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_monitor_pick_should_retarget(alreadyAssigned, alreadyAssigned), 0);
}

void testHALMonitorRefreshAction() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(1, 0, 0, 0, 0), quantapHALMonitorRefreshUnplug);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(1, 1, 0, 0, 0), quantapHALMonitorRefreshReplug);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(0, 0, 1, 1, 1), quantapHALMonitorRefreshPreferredAppear);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(0, 0, 1, 0, 1), quantapHALMonitorRefreshNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(0, 0, 1, 1, 0), quantapHALMonitorRefreshNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_refresh_action(0, 0, 0, 1, 1), quantapHALMonitorRefreshNone);
}

QuantapDACStateFields dacFields(double hz, int live, int inFlight) {
    QuantapDACStateFields f{};
    f.ringRate = hz;
    f.clientRate = hz;
    f.physicalRate = hz;
    f.outputDeviceID = static_cast<uint32_t>(hz / 100.0);
    f.ringDepth = 24;
    f.ringChannels = 2;
    f.live = live;
    f.exclusive = 1;
    f.programInFlight = inFlight;
    return f;
}

void testDACStateSensors() {
    QuantapDACState* state = quantap_dac_state_create();
    QuantapDACEgressSensors s{};
    quantap_dac_state_egress_sensors(state, 96000, 24, 2, 0, &s);
    QUANTAP_NATIVE_EXPECT_EQ(s.live + s.ringAtWant + s.renderingOK + s.clientOK + s.physicalOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.outputDeviceID, 0u);
    QuantapDACStateFields f = dacFields(96000, 1, 0);
    quantap_dac_state_publish(state, &f);
    quantap_dac_state_egress_sensors(state, 96000, 24, 2, 0, &s);
    QUANTAP_NATIVE_EXPECT_EQ(s.ringAtWant + s.renderingOK + s.clientOK + s.physicalOK, 4);
    QUANTAP_NATIVE_EXPECT_EQ(s.outputDeviceID, 960u);
    quantap_dac_state_egress_sensors(state, 96000, 32, 2, 0, &s);
    QUANTAP_NATIVE_EXPECT_EQ(s.renderingOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.ringAtWant + s.clientOK + s.physicalOK, 3);
    f = dacFields(96000, 1, 1);
    quantap_dac_state_publish(state, &f);
    quantap_dac_state_egress_sensors(state, 96000, 24, 2, 0, &s);
    QUANTAP_NATIVE_EXPECT_EQ(s.clientOK + s.physicalOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.ringAtWant + s.renderingOK, 2);
    f = dacFields(96000, 0, 0);
    quantap_dac_state_publish(state, &f);
    quantap_dac_state_egress_sensors(state, 96000, 24, 2, 0, &s);
    QUANTAP_NATIVE_EXPECT_EQ(s.ringAtWant + s.renderingOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.exclusive, 1);
    quantap_dac_state_destroy(state);
}

void testDACStateReadIsConsistent() {
    QuantapDACState* state = quantap_dac_state_create();
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; !stop.load(std::memory_order_relaxed); ++i) {
            QuantapDACStateFields f = dacFields((i & 1) != 0 ? kPCMRate44100 : kPCMRate192000, i & 1, 0);
            quantap_dac_state_publish(state, &f);
        }
    });
    int torn = 0;
    for (int i = 0; i < 200000; ++i) {
        QuantapDACStateFields f{};
        quantap_dac_state_read(state, &f);
        if (f.ringRate == 0) continue;
        const bool odd = f.ringRate == kPCMRate44100;
        if (f.clientRate != f.ringRate || f.physicalRate != f.ringRate || f.live != (odd ? 1 : 0) || f.outputDeviceID != static_cast<uint32_t>(f.ringRate / 100.0)) {
            ++torn;
        }
    }
    stop.store(true);
    writer.join();
    QUANTAP_NATIVE_EXPECT_EQ(torn, 0);
    quantap_dac_state_destroy(state);
}

void testDACStateLocalFields() {
    QuantapDACState* state = quantap_dac_state_create();
    QUANTAP_NATIVE_EXPECT(quantap_dac_state_for_ctx(state) == nullptr);
    quantap_dac_state_bind_ctx(state, state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_state_for_ctx(state), state);
    quantap_dac_state_apply_local(state, quantapDACStateOpSetIntegerDecline, 0, -50, kPCMRate44100, 0);
    QuantapDACStateFields f{};
    quantap_dac_state_read(state, &f);
    QUANTAP_NATIVE_EXPECT_EQ(f.integerDeclined, 1);
    QUANTAP_NATIVE_EXPECT_EQ(f.integerDeclineStatus, -50);
    QUANTAP_NATIVE_EXPECT(f.integerDeclineRateHz == kPCMRate44100);
    f.ringRate = 96000;
    f.live = 1;
    quantap_dac_state_publish(state, &f);
    quantap_dac_state_apply_local(state, quantapDACStateOpResetPrerollFields, 0, 0, 0, 0);
    quantap_dac_state_read(state, &f);
    QUANTAP_NATIVE_EXPECT_EQ(f.preRollMet, 0);
    QUANTAP_NATIVE_EXPECT_EQ(f.integerDeclined, 1);
    QUANTAP_NATIVE_EXPECT(f.ringRate == 96000);
    quantap_dac_state_apply_local(state, quantapDACStateOpClearIntegerDecline, 0, 0, 0, 0);
    quantap_dac_state_read(state, &f);
    QUANTAP_NATIVE_EXPECT_EQ(f.integerDeclined, 0);
    QUANTAP_NATIVE_EXPECT(f.ringRate == 96000);
    quantap_dac_state_destroy(state);
    QUANTAP_NATIVE_EXPECT(quantap_dac_state_for_ctx(state) == nullptr);
}

void expectRefreshPlan(
    uint32_t live,
    uint32_t selectedAtStart,
    uint32_t monPick,
    int liveListed,
    int previousGone,
    int uidReappeared,
    int usesLocalDAC,
    int uidsDiffer,
    int newUIDPresent,
    int liveUIDDiffer,
    int monPickUIDDiffer,
    uint32_t wantChosen,
    int wantAction,
    int wantReset) {
    uint32_t chosen = 0xFFFFFFFFu;
    int action = -1;
    int reset = -1;
    quantap_hal_monitor_refresh_plan(
        live,
        selectedAtStart,
        monPick,
        liveListed,
        previousGone,
        uidReappeared,
        usesLocalDAC,
        uidsDiffer,
        newUIDPresent,
        liveUIDDiffer,
        monPickUIDDiffer,
        &chosen,
        &action,
        &reset);
    QUANTAP_NATIVE_EXPECT_EQ(chosen, wantChosen);
    QUANTAP_NATIVE_EXPECT_EQ(action, wantAction);
    QUANTAP_NATIVE_EXPECT_EQ(reset, wantReset);
}

void testHALMonitorRefreshPlan() {
    expectRefreshPlan(
        8, 3, 5, 1, 1, 0, 1, 1, 1, 0, 1, 8, quantapHALMonitorRefreshNone, 0);
    expectRefreshPlan(
        8, 3, 5, 1, 1, 1, 1, 1, 1, 1, 1, 8, quantapHALMonitorRefreshNone, 1);
    expectRefreshPlan(
        3, 3, 5, 0, 1, 0, 1, 0, 0, 1, 1, 5, quantapHALMonitorRefreshUnplug, 1);
    expectRefreshPlan(
        7, 7, 7, 1, 0, 0, 1, 0, 1, 0, 0, 7, quantapHALMonitorRefreshNone, 0);
    expectRefreshPlan(
        7, 7, 9, 1, 0, 0, 1, 1, 1, 0, 1, 9, quantapHALMonitorRefreshPreferredAppear, 1);
    quantap_hal_monitor_refresh_plan(
        1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, nullptr, nullptr, nullptr);
}

void expectIncomingPlan(int incoming, int wantCancelList, int wantCancelDAC, int wantGen) {
    int cancelList = -1;
    int cancelDAC = -1;
    int gen = -1;
    quantap_dac_retarget_incoming_plan(incoming, &cancelList, &cancelDAC, &gen);
    QUANTAP_NATIVE_EXPECT_EQ(cancelList, wantCancelList);
    QUANTAP_NATIVE_EXPECT_EQ(cancelDAC, wantCancelDAC);
    QUANTAP_NATIVE_EXPECT_EQ(gen, wantGen);
}

void testDACRetargetIncomingPlan() {
    expectIncomingPlan(
        quantapDACRetargetJobDeviceList, 1, 0, quantapDACRetargetGenDeviceList);
    expectIncomingPlan(
        quantapDACRetargetJobDACPick, 1, 1, quantapDACRetargetGenDACRetarget);
    expectIncomingPlan(
        quantapDACRetargetJobPipeRetarget, 0, 1, quantapDACRetargetGenDACRetarget);
    expectIncomingPlan(-1, 0, 0, quantapDACRetargetGenDACRetarget);
    quantap_dac_retarget_incoming_plan(0, nullptr, nullptr, nullptr);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(MixPlaybackDoorHALMonitorPolicyTests) {
    testHALMonitorSafeFallbackSkipsBuiltin();
    testHALMonitorResolve();
    testHALMonitorPickShouldRetarget();
    testHALMonitorRefreshAction();
    testHALMonitorRefreshPlan();
    testDACRetargetIncomingPlan();
    testDACStateSensors();
    testDACStateLocalFields();
    testDACStateReadIsConsistent();
}
