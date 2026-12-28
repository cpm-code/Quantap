#include "NativeTestAssert.hpp"
#include "AudioDeadlinePolicy.h"
#include "CaptureChromePresentationBridge.h"
#include "GridHuntListen.h"
#include "MusicFileRateBridge.h"
#include "TapGridBins.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include "GridHuntPlayExecutionBridge.h"
#include "GridHuntPlayExecutionBridge.h"
#include "MusicPostLockBridge.h"
#include "TrackRateNotify.h"

namespace sub_0 {
namespace {

uint32_t maskWithTried(const double* hz, int count) {
    uint32_t mask = 0;
    for (int i = 0; i < count; ++i) {
        mask = quantap_grid_hunt_mask_insert(mask, hz[i]);
    }
    return mask;
}

void fillQueue(double current, uint32_t tried, double* out, int cap, int* countOut) {
    *countOut = quantap_grid_hunt_fill_candidate_queue(current, tried, out, cap);
}

void testProductionOrderAfterReset() {
    quantap_grid_hunt_reset_order();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_order_count(), 6);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_cold_start_hz(), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_order_hz(0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_order_hz(5), 192000.0);
}

void testStartHz() {
    quantap_grid_hunt_reset_order();
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_start_hz(0.0, 0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_start_hz(96000.0, 1), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_start_hz(12000.0, 1), kPCMRate44100);
}

void testStepAfterDbParkUsesNextCandidate() {
    quantap_grid_hunt_reset_order();
    const double park = quantap_grid_hunt_start_hz(96000.0, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(park, 96000.0);
    uint32_t mask = quantap_grid_hunt_mask_insert(0, park);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_next_candidate(park, mask), 176400.0);
}

void testPlayWindowsRespectConfirmCap() {
    const int cap = quantap_grid_thresholds().confirmWindows;
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_play_windows(16) <= cap);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_play_windows(24) <= cap);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_thresholds().confirmMinConsidered, quantap_grid_thresholds().windowFrames / 2);
}

void testSetOrderRejectsDuplicateAndOffGrid() {
    quantap_grid_hunt_reset_order();
    const double dup[] = {kPCMRate44100, kPCMRate44100, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_set_order(dup, 6), 0);
    const double off[] = {12000.0, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_set_order(off, 6), 0);
}

void testNextCandidateSkipsTried() {
    quantap_grid_hunt_reset_order();
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate44100, 0), kPCMRate48000);
    const double tried1[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(96000.0, maskWithTried(tried1, 3)), 176400.0);
    const double all[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_next_candidate(192000.0, maskWithTried(all, 6)), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(96000.0, quantap_grid_hunt_mask_insert(0, 96000.0)),
        176400.0);
    const double tried2[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(96000.0, maskWithTried(tried2, 4)), 176400.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(192000.0, 0), 176400.0);
    const double tried3[] = {192000.0};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(176400.0, maskWithTried(tried3, 1)), 96000.0);
    const double tried4[] = {192000.0, 176400.0};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(96000.0, maskWithTried(tried4, 2)), 88200.0);
}

void testCandidateQueueUpWrapAndFromTopDown() {
    quantap_grid_hunt_reset_order();
    double q[6] = {};
    int n = 0;
    fillQueue(96000.0, quantap_grid_hunt_mask_insert(0, 96000.0), q, 6, &n);
    QUANTAP_NATIVE_EXPECT_EQ(n, 5);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[0], 176400.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[1], 192000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[2], kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[3], kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[4], 88200.0);

    fillQueue(192000.0, 0, q, 6, &n);
    QUANTAP_NATIVE_EXPECT_EQ(n, 5);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[0], 176400.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[4], kPCMRate44100);

    uint32_t triedTop = quantap_grid_hunt_mask_insert(
        quantap_grid_hunt_mask_insert(0, 192000.0), 176400.0);
    fillQueue(176400.0, triedTop, q, 6, &n);
    QUANTAP_NATIVE_EXPECT_EQ(n, 4);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[0], 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(q[3], kPCMRate44100);
}

void testLockedRatePunchAndTapNativeFile() {
    const double lock = 192000.0;
    const double floor = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_rate_punch(lock, lock, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_rate_punch(lock * 0.72, lock, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_rate_punch(176400.0, lock, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_rate_punch(kPCMRate44100, lock, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_rate_punch(lock, lock, 1), 1);

    const double samples[] = {lock * 0.72, 157321.0, kPCMRate176400, kPCMRate44100, lock};
    for (double measured : samples) {
        const int punch = quantap_grid_hunt_locked_rate_punch(measured, lock, 0);
        const double file = quantap_grid_hunt_tap_native_file_hz(measured, lock);
        const int expect = file >= floor ? 1 : 0;
        QUANTAP_NATIVE_EXPECT_EQ(punch, expect);
    }

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(0, 512, 512), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 0, 512), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 63, 512), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 64, 512), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 4, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_dense_hard(1, 256, 2048), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_native_file_hz(384000.0, 192000.0), 0.0);
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginFile, 384000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_tap_native_file_hz(384000.0, 192000.0), 384000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_next_candidate(192000.0, 0), 176400.0);
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginDiscovered, 0);
}

void testTapNativeJumpHzBranches() {
    quantap_grid_hunt_reset_order();
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(kPCMRate192000, kPCMRate44100, 0), kPCMRate192000);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(176400.0, 192000.0, 0), 176400.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(kPCMRate44100, kPCMRate96000, 0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(88200.0, 96000.0, 0), 88200.0);
    const uint32_t tried176 = quantap_grid_hunt_mask_insert(0, 176400.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(176400.0, 192000.0, tried176),
        quantap_grid_hunt_next_candidate(192000.0, tried176));
    uint32_t triedHighs = quantap_grid_hunt_mask_insert(0, 96000.0);
    triedHighs = quantap_grid_hunt_mask_insert(triedHighs, 176400.0);
    triedHighs = quantap_grid_hunt_mask_insert(triedHighs, 192000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(176400.0, 192000.0, triedHighs), 88200.0);
    // Behind, tried and ladder exhausted (Music re-parked at 44.1 while the hunt sits on 192): back to 44.1.
    uint32_t triedAll = 0;
    for (double hz : {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000}) {
        triedAll = quantap_grid_hunt_mask_insert(triedAll, hz);
    }
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(kPCMRate44100, kPCMRate192000, triedAll), kPCMRate44100);
    // Ahead-and-tried still 0 — do not re-Step up to a tried high.
    const uint32_t tried192 = quantap_grid_hunt_mask_insert(0, 192000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_tap_native_jump_hz(kPCMRate192000, kPCMRate44100, tried192), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_native_jump_hz(0.0, kPCMRate44100, 0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_tap_native_jump_hz(134000.0, kPCMRate44100, 0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_tap_native_jump_hz(192000.0, 192000.0, 0), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_tap_native_jump_hz(192000.0, 96000.0, 0), 192000.0);
}

void testTapHuntHz() {
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_tap_hunt_hz(kPCMRate48000, kPCMRate44100), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_tap_hunt_hz(0.0, 96000.0), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_tap_hunt_hz(8000.0, 0.0), 8000.0); // sub-floor
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hunt_hz(0.0, 0.0), 0.0);
    // Keeping unset: phys lags candidate → 0.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_hz_keeping_unset_until_match(176400.0, 0.0, 192000.0), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_tap_hunt_hz_keeping_unset_until_match(192000.0, 0.0, 192000.0), 192000.0);
}

void testTapHuntBehindAhead() {
    struct Row {
        double phys;
        double candidate;
        int behind;
        int ahead;
    };
    static constexpr Row kRows[] = {
        {kPCMRate44100, kPCMRate48000, 1, 0},
        {kPCMRate48000, kPCMRate44100, 0, 1},
        {kPCMRate44100, kPCMRate44100, 0, 0},
        {134000.0, kPCMRate44100, 0, 0},
        {192000.0, 96000.0, 0, 1},
        {96000.0, 192000.0, 1, 0},
        {0.0, kPCMRate44100, 0, 0},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hunt_is_behind(row.phys, row.candidate), row.behind);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hunt_is_ahead(row.phys, row.candidate), row.ahead);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(GridHuntOrderPolicyTests) {
    quantap_grid_hunt_reset_order();
    testProductionOrderAfterReset();
    testStartHz();
    testStepAfterDbParkUsesNextCandidate();
    testPlayWindowsRespectConfirmCap();
    testSetOrderRejectsDuplicateAndOffGrid();
    testNextCandidateSkipsTried();
    testCandidateQueueUpWrapAndFromTopDown();
    testLockedRatePunchAndTapNativeFile();
    testTapNativeJumpHzBranches();
    testTapHuntBehindAhead();
    testTapHuntHz();
    quantap_grid_hunt_reset_order();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testConsultScrubPath() {
    QuantapGridHuntPlayApplyResult play{};
    quantap_grid_hunt_play_execution_consult(
        quantapTrackRatePhaseHunting,
        quantapMusicPostLockHoldNone,
        1,
        1,
        1,
        kPCMRate44100,
        24,
        1,
        1,
        1,
        0,
        0,
        &play);
    QUANTAP_NATIVE_EXPECT_EQ(play.aborted, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.scrubToZero, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.runPostLockRestart, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.keepOpenPlay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.nextPhase, quantapTrackRatePhaseHandingOff);
    QUANTAP_NATIVE_EXPECT_EQ(play.setProvenRate, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.setMixHuntWaitHold, 1);
}

void testConsultKeepOpen() {
    QuantapGridHuntPlayApplyResult play{};
    quantap_grid_hunt_play_execution_consult(
        quantapTrackRatePhasePlaying,
        quantapMusicPostLockHoldNone,
        1,
        1,
        1,
        kPCMRate44100,
        24,
        1,
        1,
        1,
        0,
        0,
        &play);
    QUANTAP_NATIVE_EXPECT_EQ(play.aborted, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.scrubToZero, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.runPostLockRestart, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.keepOpenPlay, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.nextPhase, quantapTrackRatePhasePlaying);
    QUANTAP_NATIVE_EXPECT_EQ(play.setMixHuntWaitHold, 0);
}

void testConsultAbortsStaleEpoch() {
    QuantapGridHuntPlayApplyResult play{};
    play.nextPhase = -1;
    play.keepOpenPlay = 1;
    quantap_grid_hunt_play_execution_consult(
        quantapTrackRatePhaseHunting,
        quantapMusicPostLockHoldNone,
        1,
        1,
        1,
        kPCMRate44100,
        24,
        1,
        1,
        2,
        0,
        0,
        &play);
    QUANTAP_NATIVE_EXPECT_EQ(play.aborted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.runPostLockRestart, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.keepOpenPlay, 0);
    QUANTAP_NATIVE_EXPECT_EQ(play.nextPhase, quantapTrackRatePhaseHunting);
}

void testConsultClearsFinalWhenDSPOff() {
    QuantapGridHuntPlayApplyResult play{};
    quantap_grid_hunt_play_execution_consult(
        quantapTrackRatePhaseHunting,
        quantapMusicPostLockHoldNone,
        1,
        1,
        1,
        kPCMRate44100,
        24,
        0,
        1,
        1,
        0,
        0,
        &play);
    QUANTAP_NATIVE_EXPECT_EQ(play.clearFinalEgress, 1);
    QUANTAP_NATIVE_EXPECT_EQ(play.scrubToZero, 1);
}

} // namespace

QUANTAP_NATIVE_TEST(GridHuntPlayExecutionApplyTests) {
    testConsultScrubPath();
    testConsultKeepOpen();
    testConsultAbortsStaleEpoch();
    testConsultClearsFinalWhenDSPOff();
    return 0;
}

} // namespace sub_1
