#include "NativeTestAssert.hpp"
#include "HardLeaveDoor.h"
#include "AudioDeadlinePolicy.h"
#include "TapGridBins.h"
#include "GridHuntListenState.h"
#include "KeepLeaveDoor.h"
#include "PolicyTables.h"
#include <string>
#include "HopCardOverflowDoor.h"
#include <cmath>
#include "HostPostLockCallbacks.h"
#include "NativeTestFixedLog.hpp"
#include <cstdint>
#include "HostTimingDoor.h"

namespace sub_0 {
namespace {

void testMayArmAndAbortEpoch() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_arm(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_arm(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_arm(1, 7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_arm(0, 7), 0);
}

void testMayAbortKeepProve() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_abort_keep_prove(quantapGridProveKindKeep, quantapKeepProveRelease), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_may_abort_keep_prove(quantapGridProveKindKeep, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_abort_keep_prove(quantapGridProveKindNone, quantapKeepProveRelease), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_abort_keep_prove(quantapGridProveKindScrub, quantapKeepProveRelease), 0);
}

void testHoldTicksAndTickAction() {
    const int ticks44 = quantap_hard_leave_commit_hold_ticks(44'100.0);
    QUANTAP_NATIVE_EXPECT_EQ(ticks44 > 0, 1);
    const int hold = quantap_play_hold_samples(44'100.0);
    const int expect =
        (hold + (int)quantapTapIOProcFrames - 1) / (int)quantapTapIOProcFrames;
    QUANTAP_NATIVE_EXPECT_EQ(ticks44, expect > 0 ? expect : 1);

    int next = -1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_tick_action(0, 5, &next), quantapHardLeaveTickNoop);
    QUANTAP_NATIVE_EXPECT_EQ(next, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_tick_action(9, 0, &next), quantapHardLeaveTickCommit);
    QUANTAP_NATIVE_EXPECT_EQ(next, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_tick_action(9, 1, &next), quantapHardLeaveTickCommit);
    QUANTAP_NATIVE_EXPECT_EQ(next, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_tick_action(9, 3, &next), quantapHardLeaveTickHold);
    QUANTAP_NATIVE_EXPECT_EQ(next, 2);
}

void testCommitPhasesAndMayCommit() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_commit(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_may_commit(0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_commit_phase_count(), 4);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_commit_phase_at(0), quantapHardLeaveCommitMute);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_commit_phase_at(1), quantapHardLeaveCommitFanoutStop);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_commit_phase_at(2), quantapHardLeaveCommitWipe);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_commit_phase_at(3), quantapHardLeaveCommitGate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_commit_phase_at(4), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_commit_phase_at(-1), -1);
}

} // namespace

void testArmHoldSampleRateForceMintWalkSame() {
    QUANTAP_NATIVE_EXPECT(quantap_hard_leave_arm_hold_sample_rate(kPCMRate44100, kPCMRate48000) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_hard_leave_arm_hold_sample_rate(0.0, kPCMRate48000) == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(quantap_hard_leave_arm_hold_sample_rate(0.0, 0.0) == quantap_pcm_min_rate());

    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_force_commit_needs_mint(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_force_commit_needs_mint(3), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_walk_relock_action(kPCMRate44100, kPCMRate44100),
        quantapHardLeaveWalkSameRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_walk_relock_action(kPCMRate44100, kPCMRate48000), quantapHardLeaveWalkClear);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_walk_relock_action(0.0, kPCMRate44100), quantapHardLeaveWalkNoop);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_walk_relock_action(50000.0, 50000.0), quantapHardLeaveWalkClear);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_walk_relock_action(384000.0, 384000.0), quantapHardLeaveWalkSameRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_walk_relock_action(768000.0, 384000.0), quantapHardLeaveWalkClear);
}

void testNotifyDecide() {
    // No live arm → noop for every kind.
    for (int kind : {quantapHardLeaveNotifyMixNominal,
                     quantapHardLeaveNotifyMonitorGone,
                     quantapHardLeaveNotifyMonitorBack}) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_hard_leave_notify_decide(0, 1, kind), quantapHardLeaveNotifyNoop);
    }
    // Mix Nominal never aborts — echo at lock rate or a real move.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(
            5, 1, quantapHardLeaveNotifyMixNominal),
        quantapHardLeaveNotifyProceed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(
            5, 1, quantapHardLeaveNotifyMixNominal),
        quantapHardLeaveNotifyProceed);
    // Monitor gone while lock-owned → keep (abort the arm).
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(5, 1, quantapHardLeaveNotifyMonitorGone),
        quantapHardLeaveNotifyKeep);
    // Not lock-owned → proceed (commit path clears only).
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(5, 0, quantapHardLeaveNotifyMonitorGone),
        quantapHardLeaveNotifyProceed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(5, 1, quantapHardLeaveNotifyMonitorBack),
        quantapHardLeaveNotifyProceed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hard_leave_notify_decide(5, 1, 99), quantapHardLeaveNotifyProceed);
}

QUANTAP_NATIVE_BELT_VOID(HardLeaveDoorPolicyTests) {
    testMayArmAndAbortEpoch();
    testMayAbortKeepProve();
    testHoldTicksAndTickAction();
    testCommitPhasesAndMayCommit();
    testArmHoldSampleRateForceMintWalkSame();
    testNotifyDecide();
}

} // namespace sub_0

namespace sub_1 {
namespace {

constexpr int kAllPresent = (1 << quantapHopCardSlotCount) - 1;
constexpr int kCore = (1 << quantapHopCardSlotMusic) | (1 << quantapHopCardSlotTap) | (1 << quantapHopCardSlotDSP);
constexpr int kCoreWithOutputs = kCore | (1 << quantapHopCardSlotHTTPTx) | (1 << quantapHopCardSlotHTTPRx) | (1 << quantapHopCardSlotDAC);

void expectWidth(double actual, double expected) {
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(actual, expected, 0.001);
}

void testConstantsAndPriority() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_slice_width(), 36.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_min_expanded_width(), 236.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_outer_spacing(), 12.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_group_spacing(), 8.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotHTTPRx), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotHTTPTx), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotDSP), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotTap), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotDAC), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_priority(quantapHopCardSlotMusic), 5);
}

void testGroupWeight() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_group_weight(0, 0), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_group_weight(3, 3), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_group_weight(3, 2), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_group_weight(2, 0), 2.0);
}

void testColumnWidthsMatchesSwiftCases() {
    double out[4];
    const double hugW[] = {0, 0, 1};
    const double hugI[] = {100, 40, 0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(300, 10, hugW, hugI, 3, out), 1);
    expectWidth(out[0], 100);
    expectWidth(out[1], 40);
    expectWidth(out[2], 140);

    const double crushW[] = {0, 1};
    const double crushI[] = {200, 0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(150, 10, crushW, crushI, 2, out), 1);
    expectWidth(out[0], 140);
    expectWidth(out[1], 0);

    const double flexW[] = {2, 1};
    const double flexI[] = {0, 0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(310, 10, flexW, flexI, 2, out), 1);
    expectWidth(out[0], 200);
    expectWidth(out[1], 100);

    const double allHugW[] = {0, 0};
    const double allHugI[] = {80, 40};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(90, 10, allHugW, allHugI, 2, out), 1);
    expectWidth(out[0], 80.0 * 80.0 / 120.0);
    expectWidth(out[1], 40.0 * 80.0 / 120.0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(100, 8, nullptr, allHugI, 2, out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_stage_card_row_column_widths(100, 8, allHugW, allHugI, 0, out), 0);
}

void testNoWidthOrNoPresentHidesNothing() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_hide_mask(0, kAllPresent, 0, 260), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_hide_mask(-1, kAllPresent, 0, 260), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_hide_mask(800, 0, 0, 260), 0);
}

void testWideRowHidesNothing() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_card_overflow_hide_mask(1520, kCoreWithOutputs, 0, 260), 0);
}

void testDashboardMinWidthHidesHTTPKeepsDSP() {
    const int32_t hide =
        quantap_hop_card_overflow_hide_mask(800, kCoreWithOutputs, 0, 260);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotHTTPRx), 1 << quantapHopCardSlotHTTPRx);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotHTTPTx), 1 << quantapHopCardSlotHTTPTx);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotDSP), 1 << quantapHopCardSlotDSP);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotTap), 1 << quantapHopCardSlotTap);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotDAC), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotMusic), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_card_overflow_hide_mask(880, kCore | (1 << quantapHopCardSlotDAC), 0, 260),
        1 << quantapHopCardSlotDSP);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_card_overflow_hide_mask(1040, kCore | (1 << quantapHopCardSlotDAC), 0, 260), 0);
}

void testUserCollapsedIsNotReportedAsOverflow() {
    const int32_t user = (1 << quantapHopCardSlotHTTPRx) | (1 << quantapHopCardSlotHTTPTx);
    const int32_t hide =
        quantap_hop_card_overflow_hide_mask(800, kCoreWithOutputs, user, 260);
    QUANTAP_NATIVE_EXPECT_EQ(hide & user, 0);
}

void testNeverHidesLastExpandedCard() {
    const int32_t present = (1 << quantapHopCardSlotMusic) | (1 << quantapHopCardSlotDAC);
    const int32_t hide = quantap_hop_card_overflow_hide_mask(80, present, 0, 260);
    const int leftover = present & ~hide;
    int expanded = 0;
    for (int slot = 0; slot < quantapHopCardSlotCount; ++slot) {
        if ((leftover & (1 << slot)) != 0) ++expanded;
    }
    QUANTAP_NATIVE_EXPECT(expanded >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotMusic), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotDAC), 1 << quantapHopCardSlotDAC);
}

void testCoreOnlyFitsAtDashboardMinWidth() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hop_card_overflow_hide_mask(800, kCore, 0, 260), 0);
}

void testNarrowerRowHidesHTTPAndDSPKeepsTapAndDAC() {
    const int32_t hide =
        quantap_hop_card_overflow_hide_mask(640, kCoreWithOutputs, 0, 260);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotHTTPRx), 1 << quantapHopCardSlotHTTPRx);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotHTTPTx), 1 << quantapHopCardSlotHTTPTx);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotDSP), 1 << quantapHopCardSlotDSP);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotTap), 1 << quantapHopCardSlotTap);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotDAC), 1 << quantapHopCardSlotDAC);
    QUANTAP_NATIVE_EXPECT_EQ(hide & (1 << quantapHopCardSlotMusic), 0);
}

void testDashboardInnerWidthHidesDSPNotTapWhenDACPresent() {
    // 760 inner width collapses DSP + Source to 36 pt slices; 880 collapses only DSP.
    const int32_t present =
        kCore | (1 << quantapHopCardSlotDAC);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_card_overflow_hide_mask(760, present, 0, 260),
        (1 << quantapHopCardSlotDSP) | (1 << quantapHopCardSlotTap));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hop_card_overflow_hide_mask(880, present, 0, 260),
        1 << quantapHopCardSlotDSP);
}

void testHiddenDSPLeavesRowSoSourceFitsAt640() {
    const int32_t present =
        kCore | (1 << quantapHopCardSlotDAC);
    const int32_t hide =
        quantap_hop_card_overflow_hide_mask(640, present, 0, 260);
    QUANTAP_NATIVE_EXPECT_EQ(
        hide, (1 << quantapHopCardSlotDSP) | (1 << quantapHopCardSlotTap));
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HopCardOverflowDoorPolicyTests) {
    testConstantsAndPriority();
    testGroupWeight();
    testColumnWidthsMatchesSwiftCases();
    testNoWidthOrNoPresentHidesNothing();
    testWideRowHidesNothing();
    testDashboardMinWidthHidesHTTPKeepsDSP();
    testUserCollapsedIsNotReportedAsOverflow();
    testNeverHidesLastExpandedCard();
    testCoreOnlyFitsAtDashboardMinWidth();
    testNarrowerRowHidesHTTPAndDSPKeepsTapAndDAC();
    testDashboardInnerWidthHidesDSPNotTapWhenDACPresent();
    testHiddenDSPLeavesRowSoSourceFitsAt640();
}

} // namespace sub_1

namespace sub_2 {
namespace hostPostLockTest {

quantap::native_test::FixedLineLog<24, 192> gLog{};
int gSleeps = 0;
int gCancel = 0;
int gSenseN = 0;
int gReadyAt = 1;
int gLocal = 1;
int gLive = 0;
int gMonitor = 0;
int gRender = 0;
int gClock = 0;
int gIdle = 0;
char gToken = 0;

void* session() { return &gToken; }

int hasLog(const char* line) { return gLog.containsExact(line) ? 1 : 0; }

void expectLog(const char* line) { QUANTAP_NATIVE_EXPECT(hasLog(line) != 0); }

void testSleep(uint64_t) { gSleeps += 1; }

int onCancel(void*) { return gCancel; }

void onSense(void*, const QuantapHostPostLockPipe*, QuantapHostPostLockDACSense* out) {
    gSenseN += 1;
    out->localDACMode = gLocal;
    out->localDACLive = gLive;
    out->monitorLive = gMonitor;
    const int forced = gReadyAt > 0 && gSenseN >= gReadyAt;
    out->renderingTarget = forced != 0 ? 1 : gRender;
    out->clockAtLockedRate = forced != 0 ? 1 : gClock;
    out->idle = forced != 0 ? 1 : gIdle;
}

void onLog(void*, const char* line) { (void)gLog.push(line); }

void bind() {
    gLog.clear();
    gSleeps = 0;
    gCancel = 0;
    gSenseN = 0;
    gReadyAt = 1;
    gLocal = 1;
    gLive = 0;
    gMonitor = 0;
    gRender = 0;
    gClock = 0;
    gIdle = 0;
    quantap_host_post_lock_set_sleep(testSleep);
    QuantapHostPostLock table{};
    table.dacSense = onSense;
    table.taskCancelled = onCancel;
    table.logMixClock = onLog;
    quantap_host_post_lock_register(&table);
}

void testDACReadyFirst() {
    bind();
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 1);
    expectLog("post-lock dac-ready ok");
    QUANTAP_NATIVE_EXPECT_EQ(gSleeps, 0);
    QUANTAP_NATIVE_EXPECT(hasLog("post-lock dac-ready wait rendering=0 clock=0 idle=0 wants=1") == 0);
}

void testDACReadySecond() {
    bind();
    gReadyAt = 2;
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 1);
    expectLog("post-lock dac-ready wait rendering=0 clock=0 idle=0 wants=1");
    expectLog("post-lock dac-ready ok");
    QUANTAP_NATIVE_EXPECT_EQ(gSleeps, 1);
}

void testDACTimeout() {
    bind();
    gReadyAt = -1;
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 0);
    expectLog("post-lock dac-ready timeout rendering=0 clock=0 idle=0 wants=1");
    QUANTAP_NATIVE_EXPECT(hasLog("post-lock dac-ready ok") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(gSenseN, 61);
}

void testDACReadyOnFinalCheck() {
    bind();
    gReadyAt = 61;
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 1);
    QUANTAP_NATIVE_EXPECT(hasLog("post-lock dac-ready ok") == 0);
    QUANTAP_NATIVE_EXPECT(hasLog("post-lock dac-ready timeout rendering=0 clock=0 idle=0 wants=1") == 0);
    expectLog("post-lock dac-ready wait rendering=0 clock=0 idle=0 wants=1");
}

void testDACCancel() {
    bind();
    gCancel = 1;
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 0);
    QUANTAP_NATIVE_EXPECT_EQ(gSenseN, 0);
    QUANTAP_NATIVE_EXPECT_EQ(gLog.count, 0);
}

void testNonDACReadyWithoutRender() {
    bind();
    gLocal = 0;
    gReadyAt = -1;
    QuantapHostPostLockPipe pipe{kPCMRate44100, 24, 2};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_wait_dac_ready(session(), &pipe), 1);
    expectLog("post-lock dac-ready ok");
    QUANTAP_NATIVE_EXPECT_EQ(gSleeps, 0);
}

void testCancelToken() {
    quantap_host_post_lock_cancel_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_cancel_get(), 0);
    quantap_host_post_lock_cancel_set(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_cancel_get(), 1);
    quantap_host_post_lock_cancel_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_host_post_lock_cancel_get(), 0);
}

} // namespace hostPostLockTest

QUANTAP_NATIVE_BELT_VOID(HostPostLockFlowPolicyTests) {
    quantap_host_post_lock_cancel_set(0);
    hostPostLockTest::testDACReadyFirst();
    hostPostLockTest::testDACReadySecond();
    hostPostLockTest::testDACTimeout();
    hostPostLockTest::testDACReadyOnFinalCheck();
    hostPostLockTest::testDACCancel();
    hostPostLockTest::testNonDACReadyWithoutRender();
    hostPostLockTest::testCancelToken();
    quantap_host_post_lock_set_sleep(nullptr);
    quantap_host_post_lock_register(nullptr);
}

} // namespace sub_2

namespace sub_3 {
namespace {

void testKnownDelays() {
    const QuantapHostWaitState launch = quantap_host_wait_state(quantapHostWaitMusicLaunch, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(launch.delayNs, 600000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(launch.remainingNs, 600000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(launch.isOver, 0);

    const QuantapHostWaitState refresh = quantap_host_wait_state(quantapHostWaitDeviceRefresh, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(refresh.delayNs, 150000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(refresh.remainingNs, 150000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(refresh.isOver, 0);

    const QuantapHostWaitState freeze =
        quantap_host_wait_state(quantapHostWaitLiveScrollTrackChange, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(freeze.delayNs, 220000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(freeze.remainingNs, 220000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(freeze.isOver, 0);

    const QuantapHostWaitState idle = quantap_host_wait_state(quantapHostWaitLiveScrollIdle, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(idle.delayNs, 120000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(idle.remainingNs, 120000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(idle.isOver, 0);

    const QuantapHostWaitState watchdog =
        quantap_host_wait_state(quantapHostWaitLiveScrollWatchdog, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(watchdog.delayNs, 450000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(watchdog.remainingNs, 450000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(watchdog.isOver, 0);
}

void testReadyAtDeadline() {
    const uint64_t start = 1000;
    const uint64_t delay = quantap_host_wait_state(quantapHostWaitDeviceRefresh, 0, 0).delayNs;
    const QuantapHostWaitState early =
        quantap_host_wait_state(quantapHostWaitDeviceRefresh, start, start + delay - 1);
    QUANTAP_NATIVE_EXPECT_EQ(early.isOver, 0);
    QUANTAP_NATIVE_EXPECT_EQ(early.remainingNs, 1ull);

    const QuantapHostWaitState at =
        quantap_host_wait_state(quantapHostWaitDeviceRefresh, start, start + delay);
    QUANTAP_NATIVE_EXPECT_EQ(at.isOver, 1);
    QUANTAP_NATIVE_EXPECT_EQ(at.remainingNs, 0ull);

    const QuantapHostWaitState late =
        quantap_host_wait_state(quantapHostWaitDeviceRefresh, start, start + delay + 1);
    QUANTAP_NATIVE_EXPECT_EQ(late.isOver, 1);
    QUANTAP_NATIVE_EXPECT_EQ(late.remainingNs, 0ull);
}

void testClockWentBackwardsAndUnknownKind() {
    const QuantapHostWaitState back =
        quantap_host_wait_state(quantapHostWaitMusicLaunch, 500, 400);
    QUANTAP_NATIVE_EXPECT_EQ(back.isOver, 0);
    QUANTAP_NATIVE_EXPECT_EQ(back.delayNs, 600000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(back.remainingNs, 600000000ull);

    const QuantapHostWaitState unknown = quantap_host_wait_state(-1, 0, 1000000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(unknown.delayNs, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(unknown.remainingNs, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(unknown.isOver, 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HostTimingDoorPolicyTests) {
    testKnownDelays();
    testReadyAtDeadline();
    testClockWentBackwardsAndUnknownKind();
}

} // namespace sub_3
