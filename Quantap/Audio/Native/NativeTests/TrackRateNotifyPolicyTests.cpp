#include "NativeTestAssert.hpp"
#include "TrackRateNotify.h"

namespace {

void zeroInput(QuantapTrackRateNotifyInput* in) {
    *in = QuantapTrackRateNotifyInput{};
}

void decide(const QuantapTrackRateNotifyInput& in, QuantapTrackRateNotifyDecision* out) {
    quantap_track_rate_notify_decide(&in, out);
}

void testLockedSeedDisagreesIgnoresNonWalkSeed() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_locked_seed_disagrees(kPCMRate44100, 1, kPCMRate44100, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_locked_seed_disagrees(kPCMRate192000, 1, kPCMRate44100, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_locked_seed_disagrees(192000.0, 1, 0.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_locked_seed_disagrees(192000.0, 1, 12000.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_locked_seed_disagrees(384000.0, 1, 384000.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_locked_seed_disagrees(384000.0, 1, 192000.0, 1), 1);
}

void testMayKeepLockAcrossTrackOnlyWhenOwnsLockRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhasePlaying, 96000.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhaseHandingOff, 176400.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhaseHunting, 96000.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhasePlaying, 96000.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhasePlaying, 384000.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_keep_lock_across_track(quantapTrackRatePhasePlaying, 800000.0, 1), 0);
}

void testPlayingSeedMismatchReparks() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.gridClean = 1;
    in.hasLockedHz = 1;
    in.lockedHz = 192000.0;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    in.hasCandidateHz = 1;
    in.candidateHz = 192000.0;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackRepark);
    QUANTAP_NATIVE_EXPECT_EQ(out.flushPendingToNew, 0);
}

void testPlayingUnconfirmedSeedKeepsLock() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.gridClean = 1;
    in.hasLockedHz = 1;
    in.lockedHz = 192000.0;
    in.hasNextSeedHz = 0;
    in.nextSeedHz = 0.0;
    in.hasCandidateHz = 1;
    in.candidateHz = 192000.0;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackKeepLock);
}

void testPlayingGaplessSameRateSeedKeepsLock() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.hasLockedHz = 1;
    in.lockedHz = 96000.0;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = 96000.0;
    in.hasCandidateHz = 1;
    in.candidateHz = 96000.0;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackKeepLock);
}

void testHuntingTrustedSeedMismatchReparks() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhaseHunting;
    in.hasLockedHz = 0;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    in.hasCandidateHz = 1;
    in.candidateHz = 176400.0;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackRepark);
}

void testIdleCrossTrackAdoptsNewTrack() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhaseIdle;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifyAdoptNewTrackIdle);
}

void testSoftKeepPlanSessionOwnsLockRate() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 1;
    in.sessionOwnsLockRate = 1;
    in.hasLockedHz = 1;
    in.lockedHz = 96000.0;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 1);
}

void testSoftKeepPlanLockedSeedDisagreeBlocksGaplessPath() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 1;
    in.sessionOwnsLockRate = 0;
    in.bitPerfectAtNotify = 0;
    in.gridCleanAtNotify = 1;
    in.albumUnchanged = 1;
    in.hasLockedHz = 1;
    in.lockedHz = 192000.0;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 0);
}

void testSoftKeepPlanPidCrossTrackBitPerfect() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 1;
    in.bitPerfectAtNotify = 1;
    in.previousKeyKind = quantapTrackRateKeyPid;
    in.nextKeyKind = quantapTrackRateKeyPid;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 1);
}

void testUnboundPendingFlushMaxAgeSeconds() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_unbound_pending_flush_max_age_seconds(), 8.0);
}

void testGridCleanForPendingFlush() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_clean_for_pending_flush(0, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_clean_for_pending_flush(0, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_clean_for_pending_flush(1, 0, 0), 1);
}

void testGridBitPerfectForStoreUsesConfirmWindows() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_bit_perfect_for_store(0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_bit_perfect_for_store(0, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_grid_bit_perfect_for_store(2, 0, 1), 0);
}

void testFirstIdentityWhileActivePaths() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.gridClean = 0;
    in.hasPendingLockHz = 1;
    in.pendingLockHz = 192000.0;
    in.hasPendingAge = 1;
    in.pendingAgeSeconds = 42.0;
    QuantapTrackRateNotifyDecision out{};
    quantap_track_rate_first_identity_while_active(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackRepark);
    QUANTAP_NATIVE_EXPECT_EQ(out.flushPendingToNew, 0);

    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.gridClean = 1;
    in.hasPendingLockHz = 1;
    in.pendingLockHz = 88200.0;
    in.hasPendingAge = 1;
    in.pendingAgeSeconds = 1.0;
    quantap_track_rate_first_identity_while_active(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifyAdopt);
    QUANTAP_NATIVE_EXPECT_EQ(out.flushPendingToNew, 1);

    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.gridClean = 0;
    in.hasPendingLockHz = 1;
    in.pendingLockHz = 96000.0;
    in.hasPendingAge = 1;
    in.pendingAgeSeconds = 2.0;
    quantap_track_rate_first_identity_while_active(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifyAdopt);
    QUANTAP_NATIVE_EXPECT_EQ(out.flushPendingToNew, 0);
}

void testNotifyDecideIgnoresWithoutNextIdentity() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifyIgnore);
}

void testNotifyDecideHandingOffCrossTrackKeepLock() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhaseHandingOff;
    in.hasLockedHz = 1;
    in.lockedHz = kPCMRate48000;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    in.hasCandidateHz = 1;
    in.candidateHz = kPCMRate48000;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackKeepLock);
}

void testNotifyDecideHeldSeedMismatchReparks() {
    QuantapTrackRateNotifyInput in{};
    zeroInput(&in);
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.identitiesEqual = 0;
    in.sessionPhase = quantapTrackRatePhaseHeld;
    in.hasLockedHz = 1;
    in.lockedHz = kPCMRate48000;
    in.hasNextSeedHz = 1;
    in.nextSeedHz = kPCMRate44100;
    in.hasCandidateHz = 1;
    in.candidateHz = kPCMRate48000;
    QuantapTrackRateNotifyDecision out{};
    decide(in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.action, quantapTrackRateNotifySwitchTrackRepark);
}

void testSoftKeepPlanGaplessAlbum() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 1;
    in.gridCleanAtNotify = 1;
    in.albumUnchanged = 1;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 1);
}

void testSoftKeepPlanNullInputClearsPlan() {
    QuantapTrackRateSoftKeepPlan plan{1, 1};
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnonnull"
    quantap_track_rate_soft_keep_plan(nullptr, &plan);
#pragma clang diagnostic pop
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 0);
}

void testSoftKeepPlanSameIdentityNoKeep() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 0;
    in.sessionOwnsLockRate = 1;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 0);
}

} // namespace

int runTrackRateNotifyPolicyTestsMore();

QUANTAP_NATIVE_BELT(TrackRateNotifyPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testLockedSeedDisagreesIgnoresNonWalkSeed();
    testMayKeepLockAcrossTrackOnlyWhenOwnsLockRate();
    testUnboundPendingFlushMaxAgeSeconds();
    testGridCleanForPendingFlush();
    testGridBitPerfectForStoreUsesConfirmWindows();
    testFirstIdentityWhileActivePaths();
    testNotifyDecideIgnoresWithoutNextIdentity();
    testPlayingSeedMismatchReparks();
    testPlayingUnconfirmedSeedKeepsLock();
    testPlayingGaplessSameRateSeedKeepsLock();
    testNotifyDecideHandingOffCrossTrackKeepLock();
    testNotifyDecideHeldSeedMismatchReparks();
    testHuntingTrustedSeedMismatchReparks();
    testIdleCrossTrackAdoptsNewTrack();
    testSoftKeepPlanSessionOwnsLockRate();
    testSoftKeepPlanLockedSeedDisagreeBlocksGaplessPath();
    testSoftKeepPlanPidCrossTrackBitPerfect();
    testSoftKeepPlanGaplessAlbum();
    testSoftKeepPlanNullInputClearsPlan();
    testSoftKeepPlanSameIdentityNoKeep();
    if (runTrackRateNotifyPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testMaySnapCrossTrackNotifyOnlyOnRepark() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_snap_cross_track_notify(quantapTrackRateNotifySwitchTrackRepark), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_snap_cross_track_notify(quantapTrackRateNotifySwitchTrackKeepLock), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_snap_cross_track_notify(quantapTrackRateNotifyAdopt), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_snap_cross_track_notify(quantapTrackRateNotifyIgnore), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_may_snap_cross_track_notify(quantapTrackRateNotifyAdoptNewTrackIdle), 0);
}

void testSoftKeepPlanPlayingAlbumFlagsGapless() {
    QuantapTrackRateSoftKeepInput in{};
    in.identitiesDistinct = 1;
    in.sessionOwnsLockRate = 1;
    in.gridCleanAtNotify = 1;
    in.albumUnchanged = 1;
    QuantapTrackRateSoftKeepPlan plan{};
    quantap_track_rate_soft_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 1);
}

} // namespace

void testNotifyHoldWhileTheLockIsStillDelivering() {
    constexpr int kPlaying = quantapTrackRatePhasePlaying;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 1, 0, kPCMRate44100, 0, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 1, 1, kPCMRate44100, 0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 0, 0, kPCMRate44100, 0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(quantapTrackRatePhaseHunting, 1, 0, kPCMRate44100, 0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 1, 0, kPCMRate44100, 1, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 1, 0, 0.0, 0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_hold_while_delivering(kPlaying, 1, 0, kPCMRate96000, 0, kPCMRate44100), 0);
}

int runTrackRateNotifyPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testMaySnapCrossTrackNotifyOnlyOnRepark();
    testSoftKeepPlanPlayingAlbumFlagsGapless();
    testNotifyHoldWhileTheLockIsStillDelivering();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runTrackRateNotifyPolicyTestsMore() { return more_section::runTrackRateNotifyPolicyTestsMore(); }
