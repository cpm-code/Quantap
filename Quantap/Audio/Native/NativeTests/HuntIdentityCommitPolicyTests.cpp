#include "NativeTestAssert.hpp"
#include "TrackRateNotify.h"

namespace {

int hasOp(const QuantapHuntIdentityPlan& plan, int32_t op) {
    for (int32_t i = 0; i < plan.opCount; ++i) {
        if (plan.ops[i] == op) {
            return 1;
        }
    }
    return 0;
}

void testMissingNextClearsGaplessAndIgnores() {
    QuantapHuntIdentityCommitInput in{};
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifyIgnore);
    QUANTAP_NATIVE_EXPECT_EQ(plan.opCount, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapHuntIdentityOpClearGapless);
}

void testIdleSwitchSubmitsPark() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhaseIdle;
    in.streaming = 1;
    in.followsMusic = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifyAdoptNewTrackIdle);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearGapless), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearSourceOrigin), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpSubmitPark), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpHardLeave), 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.submitParkHasHz, 0);
}

void testHandingOffKeepSkipsEarlyGaplessClear() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhaseHandingOff;
    in.lockedHz = kPCMRate48000;
    in.candidateHz = kPCMRate48000;
    in.hasProbedRate = 1;
    in.probedRate = kPCMRate44100;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearGapless), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpTrackKeep), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpProveKeep), 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.softCrossTrackKeep, 1);
}

void testHeldReparkHardLeaves() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhaseHeld;
    in.lockedHz = kPCMRate48000;
    in.candidateHz = kPCMRate48000;
    in.hasProbedRate = 1;
    in.probedRate = kPCMRate44100;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    in.streaming = 1;
    in.followsMusic = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackRepark);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ops[0], quantapHuntIdentityOpClearGapless);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpHardLeave), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpProveClear), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpSubmitPark), 1);
}

void testPlayingFileLadderReparksAndParksAt768() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.lockedHz = 384000.0;
    in.candidateHz = 384000.0;
    in.hasProbedRate = 1;
    in.probedRate = 768000.0;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    in.streaming = 1;
    in.followsMusic = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackRepark);
    QUANTAP_NATIVE_EXPECT_EQ(plan.parkSeedHz, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.submitParkHz, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.submitParkHasHz, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpSetParkSeed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearParkSeed), 0);
}

void testPlayingOffLadderProbeKeepsTheLock() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.lockedHz = 384000.0;
    in.candidateHz = 384000.0;
    in.hasProbedRate = 1;
    in.probedRate = 800000.0;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    in.streaming = 1;
    in.followsMusic = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearParkSeed), 0);
}

void testPlayingMismatchReparksHardLeaves() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.lockedHz = 192000.0;
    in.candidateHz = 192000.0;
    in.hasProbedRate = 1;
    in.probedRate = kPCMRate44100;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    in.streaming = 1;
    in.followsMusic = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackRepark);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpClearGapless), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpHardLeave), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpProveClear), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpTrackKeep), 0);
}

void testCommittedKeepWipesWithoutSoftRestore() {
    QuantapHuntIdentityKeepInput in{};
    in.hardLeaveCommitted = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_keep_plan(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpWipe), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpLogAdoptAfterHardLeave), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpProveKeep), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpTrackKeep), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hasOp(plan, quantapHuntIdentityOpLogKeepSoft), 0);
}

void testNullPlanIsHarmless() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    quantap_hunt_identity_commit(&in, nullptr);
    quantap_hunt_identity_commit(nullptr, nullptr);
    quantap_hunt_identity_keep_plan(nullptr, nullptr);
}

void testNoteTakeNotifyActionOnce() {
    int32_t leftover = 0;
    (void)quantap_hunt_identity_take_notify_action(&leftover);
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 0);
    int32_t action = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 1);
    QUANTAP_NATIVE_EXPECT_EQ(action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 0);
}

void testTakeWithoutNoteIsEmpty() {
    int32_t leftover = 0;
    (void)quantap_hunt_identity_take_notify_action(&leftover);
    int32_t action = 99;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 0);
    QUANTAP_NATIVE_EXPECT_EQ(action, 99);
}

void testAdjustPlayKickKeepLockForcesKeep() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hunt_identity_adjust_play_kick_may_mix_park(
            1, quantapTrackRateNotifySwitchTrackKeepLock),
        0);
}

void testAdjustPlayKickReparkForcesLeave() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hunt_identity_adjust_play_kick_may_mix_park(
            0, quantapTrackRateNotifySwitchTrackRepark),
        1);
}

void testAdjustPlayKickIgnoreLeavesMayMix() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_adjust_play_kick_may_mix_park(1, quantapTrackRateNotifyIgnore), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_adjust_play_kick_may_mix_park(0, quantapTrackRateNotifyAdopt), 0);
}

void testPlayKickMayResetFIRSkipsGaplessKeep() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_play_kick_may_reset_fir(quantapTrackRateNotifySwitchTrackKeepLock, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_play_kick_may_reset_fir(quantapTrackRateNotifySwitchTrackKeepLock, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_play_kick_may_reset_fir(quantapTrackRateNotifySwitchTrackRepark, 1), 1);
}

} // namespace

namespace sub_HuntIdentityCommitPolicyTestsMore {
int runHuntIdentityCommitPolicyTestsMore();
}

QUANTAP_NATIVE_BELT(HuntIdentityCommitPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testMissingNextClearsGaplessAndIgnores();
    testIdleSwitchSubmitsPark();
    testHandingOffKeepSkipsEarlyGaplessClear();
    testHeldReparkHardLeaves();
    testPlayingFileLadderReparksAndParksAt768();
    testPlayingOffLadderProbeKeepsTheLock();
    testPlayingMismatchReparksHardLeaves();
    testCommittedKeepWipesWithoutSoftRestore();
    testNullPlanIsHarmless();
    testNoteTakeNotifyActionOnce();
    testTakeWithoutNoteIsEmpty();
    testAdjustPlayKickKeepLockForcesKeep();
    testAdjustPlayKickReparkForcesLeave();
    testAdjustPlayKickIgnoreLeavesMayMix();
    testPlayKickMayResetFIRSkipsGaplessKeep();
    if (sub_HuntIdentityCommitPolicyTestsMore::runHuntIdentityCommitPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_HuntIdentityCommitPolicyTestsMore {
namespace {

void testPlayingSameRateAlbumKeepFlagsGapless() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.lockedHz = 96000.0;
    in.candidateHz = 96000.0;
    in.hasProbedRate = 1;
    in.probedRate = 96000.0;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    in.albumUnchanged = 1;
    in.confirm24 = 1;
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_play_kick_may_reset_fir(plan.action, plan.gaplessAlbumKeep), 0);
}

void testPlayingSameRateKeepWithoutAlbumStillResetsFIR() {
    QuantapHuntIdentityCommitInput in{};
    in.hasNextIdentity = 1;
    in.hasPreviousIdentity = 1;
    in.sessionPhase = quantapTrackRatePhasePlaying;
    in.lockedHz = 96000.0;
    in.candidateHz = 96000.0;
    in.hasProbedRate = 1;
    in.probedRate = 96000.0;
    in.hasTrack = 1;
    in.kind = "Apple Lossless";
    QuantapHuntIdentityPlan plan{};
    quantap_hunt_identity_commit(&in, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(plan.gaplessAlbumKeep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_play_kick_may_reset_fir(plan.action, plan.gaplessAlbumKeep), 1);
}

void testNoteTakeRemembersGaplessAlbumKeep() {
    int32_t leftover = 0;
    (void)quantap_hunt_identity_take_notify_action(&leftover);
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 1);
    int32_t action = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 1);
    QUANTAP_NATIVE_EXPECT_EQ(action, quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_gapless_album_keep(), 1);
}

void testSecondKickUsesTakenGaplessAlbumKeep() {
    quantap_hunt_identity_clear_notify_action();
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 1);
    int32_t action = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_notify_action(), quantapTrackRateNotifySwitchTrackKeepLock);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_gapless_album_keep(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hunt_identity_play_kick_may_reset_fir(
            quantap_hunt_identity_taken_notify_action(),
            quantap_hunt_identity_taken_gapless_album_keep()),
        0);
}

void testClearNotifyActionDropsTakenGaplessKeep() {
    quantap_hunt_identity_clear_notify_action();
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 1);
    int32_t action = 0;
    (void)quantap_hunt_identity_take_notify_action(&action);
    quantap_hunt_identity_clear_notify_action();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_notify_action(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_gapless_album_keep(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hunt_identity_play_kick_may_reset_fir(
            quantap_hunt_identity_taken_notify_action(),
            quantap_hunt_identity_taken_gapless_album_keep()),
        1);
}

void testFreshNonGaplessNoteReplacesTakenKeep() {
    quantap_hunt_identity_clear_notify_action();
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 1);
    int32_t action = 0;
    (void)quantap_hunt_identity_take_notify_action(&action);
    quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_take_notify_action(&action), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_identity_taken_gapless_album_keep(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hunt_identity_play_kick_may_reset_fir(
            action, quantap_hunt_identity_taken_gapless_album_keep()),
        1);
}

} // namespace

int runHuntIdentityCommitPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testPlayingSameRateAlbumKeepFlagsGapless();
    testPlayingSameRateKeepWithoutAlbumStillResetsFIR();
    testNoteTakeRemembersGaplessAlbumKeep();
    testSecondKickUsesTakenGaplessAlbumKeep();
    testClearNotifyActionDropsTakenGaplessKeep();
    testFreshNonGaplessNoteReplacesTakenKeep();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_HuntIdentityCommitPolicyTestsMore
