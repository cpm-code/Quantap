#include "MixPlaybackBridge.h"
#include <limits>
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

QUANTAP_NATIVE_TEST_VOID(MixPlaybackBridgeHALMonitorPolicyTests) {
    testHALMonitorSafeFallbackSkipsBuiltin();
    testHALMonitorResolve();
    testHALMonitorPickShouldRetarget();
    testHALMonitorRefreshAction();
    testHALMonitorRefreshPlan();
    testDACRetargetIncomingPlan();
}
