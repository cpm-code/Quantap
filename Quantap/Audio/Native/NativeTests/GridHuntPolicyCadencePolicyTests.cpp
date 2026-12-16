#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "TapGridBins.h"
#include "PolicyTables.h"

#include <cmath>
#include <cstdio>
#include <cstdint>

namespace {

constexpr int kGridFull = 2; // matches TapGridBinsTapRead quantap_grid_thresholds().confirmWindows

void testBitPerfectBitsFromConfirmAndFolded() {
    struct Row {
        int c16;
        int c24;
        int folded;
        int want;
    };
    static const Row kRows[] = {
        {0, 0, 0, 0},
        {0, 0, 24, 0},
        {kGridFull, 0, 16, 16},
        {0, kGridFull, 24, 24},
        {kGridFull, kGridFull, 24, 24},
        {kGridFull, kGridFull, 16, 16},
        {kGridFull, kGridFull, 0, 16},
        {1, 0, 16, 0},
        {0, 1, 24, 24},
        {1, 1, 0, 24},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_bit_perfect_bits(row.c16, row.c24, row.folded), row.want);
    }
}

void testPlayWindowsAndBitPerfectBars() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_play_windows(24), quantapGridHuntPlayWindows24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_play_windows(16), quantapGridHuntPlayWindows16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_play_windows(24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_play_windows(16), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_play_windows(0), 2);
    const int cap = quantap_grid_thresholds().confirmWindows;
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_play_windows(16) <= cap);
    QUANTAP_NATIVE_EXPECT(quantap_grid_hunt_play_windows(24) <= cap);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_bit_perfect_bits(1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_bit_perfect_bits(2, 0, 0), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_bit_perfect_bits(0, 1, 0), 24);
}

void testPackAtCandidateIsMixRateNotDSPMultiply() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_at_candidate(kPCMRate48000, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_at_candidate(kPCMRate768000, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_at_candidate(kPCMRate705600, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_at_candidate(kPCMRate44100, kPCMRate48000), 0);
}

struct RateAtCandidateRow {
    double value;
    double candidate;
    int want;
};

void testRateAtCandidateGateBranches() {
    static const RateAtCandidateRow kTapRows[] = {
        {192000.0, 192000.0, 1},
        {0.0, 192000.0, 1},
        {8000.0, kPCMRate44100, 0},
        {32000.0, kPCMRate44100, 0},
        {176400.0, 192000.0, 0},
        {192000.0, 176400.0, 0},
    };
    for (const auto& row : kTapRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tap_native_at_candidate(row.value, row.candidate), row.want);
    }
    static const RateAtCandidateRow kPackRows[] = {
        {192000.0, 192000.0, 1},
        {0.0, 192000.0, 1},
        {8000.0, kPCMRate44100, 0},
        {22050.0, kPCMRate48000, 0},
        {96000.0, 192000.0, 0},
        {192000.0, 96000.0, 0},
        {kPCMRate44100, kPCMRate44100, 1},
    };
    for (const auto& row : kPackRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_at_candidate(row.value, row.candidate), row.want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(96000.0, 24, 96000.0, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(0.0, 0, 96000.0, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(8000.0, 16, kPCMRate44100, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(32000.0, 24, kPCMRate44100, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_play(kPCMRate44100, 8000.0, 0, 1, 0, 1, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_play(kPCMRate44100, 22050.0, 0, 1, 0, 1, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_may_absorb(44082.0, 0, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_may_absorb(44102.0, 0, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_grid_may_absorb(1, 44082.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_may_play(kPCMRate44100, 44082.0, 0, 1, 0, 1, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_delivering(44084.0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_delivering(44001.0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_delivering(8000.0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_delivering(32000.0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_delivering(31603.0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(kPCMRate44100, 16, kPCMRate96000, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_matches_candidate(kPCMRate44100, 16, kPCMRate44100, 32), 0);
}

void testSlidingOffDwellWindowsByCandidateRate() {
    static const struct {
        double hz;
        int want;
    } expected[] = {
        {kPCMRate44100, quantapGridHuntSlidingOffDwellLow},
        {kPCMRate48000, quantapGridHuntSlidingOffDwellLow},
        {88200.0, quantapGridHuntSlidingOffDwellMid},
        {96000.0, quantapGridHuntSlidingOffDwellMid},
        {176400.0, quantapGridHuntSlidingOffDwellHigh},
        {192000.0, quantapGridHuntSlidingOffDwellHigh},
        {64000.0, quantapGridHuntSlidingOffDwellMid},
        {7999.0, quantapGridHuntSlidingOffDwellLow},
    };
    for (const auto& row : expected) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_sliding_off_dwell_windows(row.hz), row.want);
    }
}

void testSlidingDwellBudgetMatchesWalkAwayBar() {
    const double hz = 96000.0;
    const int bar96 = quantap_grid_hunt_sliding_off_dwell_windows(hz);
    const double cadenceSec =
        (double)quantap_grid_depth_window_frames(hz) / hz;
    const uint64_t budgetNs = (uint64_t)((double)bar96 * cadenceSec * 1e9);
    const uint64_t start = 1000000000ull;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_sliding_dwell_expired(start, start + budgetNs - 1, hz), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_sliding_dwell_expired(start, start + budgetNs, hz), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_sliding_dwell_expired(start, start + budgetNs + 1000000ull, hz), 1);
}

void testCadenceTightConstantsAndAllows() {
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_grid_hunt_cadence_tight_tol(), 0.02, 1e-12);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_tight_windows(), quantapGridHuntCadenceTightWindows);
    struct CadenceAllowRow {
        double measured;
        double candidate;
        int lost;
        int want;
    };
    static const CadenceAllowRow kAllows[] = {
        {kPCMRate44100, kPCMRate44100, 0, 1},
        {kPCMRate44100 * 1.019, kPCMRate44100, 0, 1},
        {kPCMRate44100 * 1.021, kPCMRate44100, 0, 0},
        {47080.0, kPCMRate48000, 0, 1},
        {41900.0, kPCMRate44100, 0, 0},
        {44088.0, kPCMRate44100, 0, 1},
        {44111.0, kPCMRate44100, 0, 1},
        {kPCMRate44100, kPCMRate44100, 1, 0},
        {0.0, kPCMRate44100, 0, 0},
    };
    for (const auto& row : kAllows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_tight_allows(row.measured, row.candidate, row.lost), row.want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_alive_at_candidate(47080.0, 0, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_alive_at_candidate(kPCMRate48000, 0, kPCMRate44100), 0);
}

void testLockHoldBlocksAStepOnlyWhileLocked() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold_blocks_step(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold_blocks_step(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold_blocks_step(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold(nullptr), 0);
    quantap_grid_hunt_set_lock_hold(nullptr, 1);
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold(hunt), 0);
    quantap_grid_hunt_set_lock_hold(hunt, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold(hunt), 1);
    quantap_grid_hunt_set_lock_hold(hunt, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_lock_hold(hunt), 0);
    quantap_grid_hunt_destroy(hunt);
}

void testIsPauseOrSilentAndLockedMayRehunt() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_pause_or_silent(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_pause_or_silent(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_pause_or_silent(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_may_rehunt(192000.0, 192000.0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_locked_may_rehunt(192000.0, 96000.0, 0, 0), 1);
}

struct CadenceTightStep {
    double measuredHz;
    int lost;
    int wantTight;
    int wantSettled;
};

struct CadenceTightCase {
    const char* name;
    double candidateHz;
    int startTight;
    uint64_t startSeq;
    const CadenceTightStep* steps;
    int stepCount;
};

void testAdvanceCadenceTightCases() {
    static const CadenceTightStep oneExact[] = {
        {96000.0, 0, 1, 1},
        {96000.0, 0, 2, 1},
    };
    static const CadenceTightStep inBand[] = {
        {44088.0, 0, 1, 1},
        {44111.0, 0, 2, 1},
    };
    static const CadenceTightStep oscillate[] = {
        {kPCMRate44100 * 1.03, 0, 0, 0},
        {kPCMRate44100 * 0.97, 0, 0, 0},
        {kPCMRate44100 * 1.03, 0, 0, 0},
    };
    static const CadenceTightStep jitterClear[] = {
        {96000.0, 0, 1, 1},
        {96000.0, 0, 2, 1},
        {96000.0 * 1.03, 0, 0, 0},
    };
    static const CadenceTightStep lostClear[] = {
        {96000.0 * 1.03, 0, 0, 0},
        {96000.0, 1, 0, 0},
    };
    static const CadenceTightStep dupSeq[] = {
        {kPCMRate44100, 0, 2, 1},
    };
    static const CadenceTightCase cases[] = {
        {"oneExactWindowSettles", 96000.0, 0, 0, oneExact, 2},
        {"inBandJitterSettles", kPCMRate44100, 0, 0, inBand, 2},
        {"oscillationOutsideBand", kPCMRate44100, 0, 0, oscillate, 3},
        {"jitterClearsSettle", 96000.0, 0, 0, jitterClear, 3},
        {"lostKeepsCleared", 96000.0, 1, 1, lostClear, 2},
        {"duplicateSeqNoOp", kPCMRate44100, 2, 5, dupSeq, 1},
    };
    for (const auto& c : cases) {
        int tight = c.startTight;
        uint64_t seq = c.startSeq;
        for (int i = 0; i < c.stepCount; ++i) {
            const auto& step = c.steps[i];
            const uint64_t cadenceSeq =
                (c.name[0] == 'd' && c.name[1] == 'u')
                    ? seq
                    : (c.startSeq + (uint64_t)i + 1);
            const auto adv = quantap_grid_hunt_advance_cadence_tight(
                tight,
                seq,
                cadenceSeq,
                step.measuredHz,
                step.lost,
                c.candidateHz);
            QUANTAP_NATIVE_EXPECT_EQ(adv.tightWindows, step.wantTight);
            QUANTAP_NATIVE_EXPECT_EQ(adv.ready, step.wantSettled);
            if (c.name[0] == 'd' && c.name[1] == 'u') {
                QUANTAP_NATIVE_EXPECT_EQ(adv.seenSeq, 5ull);
            }
            tight = adv.tightWindows;
            seq = adv.seenSeq;
        }
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntPolicyCadencePolicyTests) {
    testBitPerfectBitsFromConfirmAndFolded();
    testPlayWindowsAndBitPerfectBars();
    testPackAtCandidateIsMixRateNotDSPMultiply();
    testRateAtCandidateGateBranches();
    testSlidingOffDwellWindowsByCandidateRate();
    testSlidingDwellBudgetMatchesWalkAwayBar();
    testCadenceTightConstantsAndAllows();
    testLockHoldBlocksAStepOnlyWhileLocked();
    testIsPauseOrSilentAndLockedMayRehunt();
    testAdvanceCadenceTightCases();
}
