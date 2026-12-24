#include "GridHuntApplyOrchestrator.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "NativeTestAssert.hpp"
#include "GridHuntTestHelpers.hpp"
#include "GridHuntListenState.h"
#include "TapGridBins.h"

#include <atomic>
#include <cmath>
#include <thread>

namespace {

using quantap::grid_hunt_test::GridHuntScope;

void armOrDisarm(QuantapGridHunt* hunt, bool arm) {
    if (arm) {
        quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kPCMRate44100, kPCMRate44100, 0, 0, 0, 24);
    } else {
        quantap_grid_hunt_disarm(hunt);
    }
}

void testLeaseQueuesThenReleaseAppliesLatest() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_lease(hunt, 1);
    for (int i = 0; i < 70; ++i) {
        armOrDisarm(hunt, i % 2 == 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(hunt->armed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 0);
    armOrDisarm(hunt, true);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->armed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);
    quantap_grid_hunt_lease(hunt, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->armed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->overflowMask.load(), 0U);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);
}

void testUnleasedAppliesImmediately() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    armOrDisarm(hunt, true);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->armed, 1);
    armOrDisarm(hunt, false);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->armed, 0);
}

void testChromeMatchesFieldReads() {
    QuantapGridHuntChrome ignored{};
    quantap_grid_hunt_chrome(nullptr, nullptr);
    quantap_grid_hunt_chrome(nullptr, &ignored);
    QUANTAP_NATIVE_EXPECT_EQ(ignored.armed, quantap_grid_hunt_is_armed(nullptr));
    QUANTAP_NATIVE_EXPECT_EQ(ignored.preRollOpen, quantap_grid_hunt_pre_roll_open(nullptr));
    QUANTAP_NATIVE_EXPECT_EQ(ignored.cadenceReady, quantap_grid_hunt_cadence_ready(nullptr));
    QUANTAP_NATIVE_EXPECT_EQ(ignored.candidateBits, quantap_grid_hunt_candidate_bits(nullptr));
    QUANTAP_NATIVE_EXPECT_EQ(ignored.triedMask, quantap_grid_hunt_tried_mask(nullptr));
    if (ignored.candidateHz != quantap_grid_hunt_candidate_hz(nullptr)) {
        QUANTAP_NATIVE_EXPECT(false);
    }

    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, 96000, 96000, 0, 0, 0, 24);
    QuantapGridHuntChrome status{};
    quantap_grid_hunt_chrome(hunt, &status);
    QUANTAP_NATIVE_EXPECT_EQ(status.armed, quantap_grid_hunt_is_armed(hunt));
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollOpen, quantap_grid_hunt_pre_roll_open(hunt));
    QUANTAP_NATIVE_EXPECT_EQ(status.cadenceReady, quantap_grid_hunt_cadence_ready(hunt));
    QUANTAP_NATIVE_EXPECT_EQ(status.candidateBits, quantap_grid_hunt_candidate_bits(hunt));
    QUANTAP_NATIVE_EXPECT_EQ(status.triedMask, quantap_grid_hunt_tried_mask(hunt));
    if (status.candidateHz != quantap_grid_hunt_candidate_hz(hunt)) {
        QUANTAP_NATIVE_EXPECT(false);
    }
    QUANTAP_NATIVE_EXPECT_EQ(status.lastDecision.action, quantap_grid_hunt_last_decision(hunt).action);
}

void testProvenSameRateKeepsCadenceReady() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = kPCMRate44100;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 1000000000000ull, 0, 24);
    uint64_t seq = 1;
    uint64_t now = 1000000000000ull;
    for (int i = 0; i < 12; ++i) {
        if (quantap_grid_hunt_cadence_ready(hunt) != 0) {
            break;
        }
        QuantapGridHuntSensors s{};
        s.measuredHz = hz;
        s.musicIO = 1;
        s.absorb = 1;
        s.packHz = hz;
        s.tapHz = hz;
        s.nowNs = now;
        s.cadenceSeq = seq;
        quantap_grid_hunt_on_window(hunt, s);
        seq += 1;
        now += 20000000ull;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    hunt->sourceOffRunFrames = 5700;
    hunt->sourceDwellFrames = 1200;
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceOffRunFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceDwellFrames, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_grid_hunt_candidate_hz(hunt), hz);
}

void testLockedSparseHardDoesNotLeave() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = kPCMRate44100;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 0, 0, 24);
    hunt->lockedHz = hz;
    hunt->lockedBits = 24;
    hunt->cadenceReady = 1;
    QuantapGridHuntSensors sparse{};
    sparse.measuredHz = hz;
    sparse.musicIO = 1;
    sparse.absorb = 1;
    sparse.packHz = hz;
    sparse.tapHz = hz;
    sparse.hardResidual = 1;
    sparse.ioprocBadCount = 4;
    sparse.ioprocFrames = 512;
    sparse.ioprocBudget = 1;
    sparse.ioprocSeq = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, sparse, 1, 1, 512, 4096), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceOffRunFrames, 0);

    QuantapGridHuntSensors dense = sparse;
    dense.tapPeak = 1.f;
    dense.ioprocBadCount = 200;
    dense.ioprocSeq = 2;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, dense, 1, 1, 512, 4096), 0);
    QUANTAP_NATIVE_EXPECT(hunt->sourceOffRunFrames > 0);
    int left = 0;
    for (int i = 0; i < 16 && left == 0; ++i) {
        dense.ioprocSeq += 1;
        left = quantap_grid_ioproc_locked_off(hunt, dense, 1, 1, 512, 4096);
    }
    QUANTAP_NATIVE_EXPECT_EQ(left, 1);
    QUANTAP_NATIVE_EXPECT(hunt->sourceOffRunFrames >= 4096);

    // Sparse hard residual during a non-catalog cadence twitch must meter inside
    // the scrub dial rather than punching an immediate wrongHz Step.
    GridHuntScope cadenceHunt;
    if (cadenceHunt) {
        quantap_grid_hunt_arm(cadenceHunt, quantapGridHuntStateHunting, 96000.0, 96000.0, 0, 0, 0, 24);
        quantap_grid_hunt_set_proven_rate(cadenceHunt, 96000.0);
        QuantapGridHuntSensors twitch{};
        twitch.measuredHz = 79500.0;
        twitch.musicIO = 1;
        twitch.absorb = 1;
        twitch.packHz = 96000.0;
        twitch.tapHz = 96000.0;
        twitch.hardResidual = 1;
        twitch.ioprocBadCount = 4;
        twitch.ioprocFrames = 2048;
        twitch.ioprocBudget = 1;
        twitch.cadenceSeq = 10;
        const auto d = quantap_grid_hunt_on_window(cadenceHunt, twitch);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    }
}

void testLockedFatSpliceCountsAsOneCallback() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = 96000.0;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 0, 0, 24);
    hunt->lockedHz = hz;
    hunt->lockedBits = 24;
    hunt->cadenceReady = 1;
    const int depth = quantap_grid_depth_window_frames(hz);
    const int pin = pinFrames();
    QuantapGridHuntSensors splice{};
    splice.measuredHz = hz;
    splice.musicIO = 1;
    splice.absorb = 1;
    splice.packHz = hz;
    splice.tapHz = hz;
    splice.packBits = 24;
    splice.candidateBits = 24;
    splice.ioprocBadCount = 64;
    splice.ioprocFrames = depth + pin;
    splice.ioprocBudget = 1;
    splice.ioprocFirstOff = 0;
    splice.ioprocSeq = 1;
    splice.tapPeak = 1.f;
    const int snapped = ((depth + pin + pin - 1) / pin) * pin;
    QUANTAP_NATIVE_EXPECT(snapped > depth);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, splice, 1, 1, snapped, depth), 0);
    QUANTAP_NATIVE_EXPECT(hunt->sourceDwellFrames > 0);
    QUANTAP_NATIVE_EXPECT(hunt->sourceDwellFrames <= pin);
    // A same-rate fat scrub may be followed by a short Off burst, then
    // clean audio from the new position. The lock must hold.
    for (int i = 0; i < 2; ++i) {
        splice.ioprocSeq += 1;
        splice.ioprocFrames = pin;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_grid_ioproc_locked_off(hunt, splice, 1, 1, pin, depth), 0);
    }
    QuantapGridHuntSensors clean = splice;
    clean.ioprocBadCount = 0;
    clean.ioprocFrames = pin;
    clean.ioprocFirstOff = -1;
    clean.ioprocSeq += 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, clean, 1, 1, pin, depth), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceOffRunFrames, 0);
}

} // namespace

namespace sub_GridHuntOrchestratorMicroPolicyTestsMore {
int runGridHuntOrchestratorMicroPolicyTestsMore();
}

QUANTAP_NATIVE_BELT(GridHuntOrchestratorMicroPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testLeaseQueuesThenReleaseAppliesLatest();
    testUnleasedAppliesImmediately();
    testChromeMatchesFieldReads();
    testProvenSameRateKeepsCadenceReady();
    testLockedSparseHardDoesNotLeave();
    testLockedFatSpliceCountsAsOneCallback();
    if (sub_GridHuntOrchestratorMicroPolicyTestsMore::runGridHuntOrchestratorMicroPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_GridHuntOrchestratorMicroPolicyTestsMore {
namespace {

using quantap::grid_hunt_test::GridHuntScope;

void testLockedFat16BitSameRateScrubStaysLocked() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = kPCMRate44100;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 0, 0, 16);
    hunt->lockedHz = hz;
    hunt->lockedBits = 16;
    hunt->cadenceReady = 1;
    const int depth = quantap_grid_depth_window_frames(hz);
    const int pin = pinFrames();
    QuantapGridHuntSensors splice{};
    splice.measuredHz = hz;
    splice.musicIO = 1;
    splice.absorb = 1;
    splice.packHz = hz;
    splice.tapHz = hz;
    splice.packBits = 16;
    splice.candidateBits = 16;
    splice.ioprocBadCount = 64;
    splice.ioprocOffMaterial = 64;
    splice.ioprocFrames = depth + pin;
    splice.ioprocBudget = 1;
    splice.ioprocFirstOff = 0;
    splice.ioprocSeq = 1;
    const int snapped = ((depth + pin + pin - 1) / pin) * pin;
    QUANTAP_NATIVE_EXPECT(snapped > depth);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, splice, 1, 1, snapped, depth), 0);
    QUANTAP_NATIVE_EXPECT(hunt->sourceDwellFrames <= pin);
}

void testLockedBitsClearWithTheLock() {
    storeAudioLockedBits(24);
    storeAudioLockedChannels(2);
    storeAudioLockedHz(96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_bits(), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_channels(), 2);
    double hz = 0.0;
    int bits = 0;
    int channels = 0;
    quantap_audio_locked_seed(&hz, &bits, &channels);
    QUANTAP_NATIVE_EXPECT(hz == 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(channels, 2);
    storeAudioLockedHz(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_bits(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_channels(), 0);
    storeAudioLockedBits(12);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_bits(), 0);
    storeAudioLockedChannels(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_channels(), 0);
}

void testLockedTapStampDisagreementStaysOnTheAllowance() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = 96000.0;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 0, 0, 24);
    hunt->lockedHz = hz;
    hunt->lockedBits = 24;
    hunt->cadenceReady = 1;
    const int pin = pinFrames();
    const int depth = quantap_grid_depth_window_frames(hz);
    QuantapGridHuntSensors stale{};
    stale.measuredHz = hz;
    stale.musicIO = 1;
    stale.absorb = 1;
    stale.packHz = hz;
    stale.tapHz = kPCMRate48000;
    stale.packBits = 24;
    stale.candidateBits = 24;
    stale.ioprocBadCount = 64;
    stale.ioprocFrames = pin;
    stale.ioprocBudget = 1;
    stale.ioprocFirstOff = 0;
    stale.ioprocSeq = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_locked_off(hunt, stale, 1, 1, pin, depth), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->sourceOffRunFrames, 0);
}

void testLockedPackMismatchStillLeaves() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const double hz = 96000.0;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, 0, 0, 0, 24);
    hunt->lockedHz = hz;
    hunt->lockedBits = 24;
    hunt->cadenceReady = 1;
    const int depth = quantap_grid_depth_window_frames(hz);
    const int pin = pinFrames();
    QuantapGridHuntSensors mismatch{};
    mismatch.measuredHz = hz;
    mismatch.musicIO = 1;
    mismatch.absorb = 1;
    mismatch.packHz = 176400.0;
    mismatch.tapHz = hz;
    mismatch.packBits = 24;
    mismatch.candidateBits = 24;
    mismatch.ioprocBadCount = 64;
    mismatch.ioprocFrames = pin;
    mismatch.ioprocBudget = 1;
    mismatch.ioprocFirstOff = 0;
    mismatch.ioprocSeq = 1;
    mismatch.tapPeak = 1.f;
    int left = 0;
    const int votes = depth / pin;
    for (int i = 0; i < votes && left == 0; ++i) {
        if (i > 0) mismatch.ioprocSeq += 1;
        left = quantap_grid_ioproc_locked_off(hunt, mismatch, 1, 1, pin, depth);
    }
    QUANTAP_NATIVE_EXPECT_EQ(left, 1);
    QUANTAP_NATIVE_EXPECT(hunt->sourceOffRunFrames >= depth);
}

void testConcurrentDrainUnleaseAndGettersStaySafe() {
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kPCMRate44100, kPCMRate44100, 0, 0, 0, 24);
    quantap_grid_hunt_lease(hunt, 1);

    std::atomic<bool> stop{false};
    std::thread packThread([&] {
        while (!stop.load(std::memory_order_acquire)) {
            HuntPackWindowGate gate(hunt);
            hunt->aliveWindows += 1;
            hunt->cadenceReady = (hunt->aliveWindows & 1);
        }
    });
    std::thread readerThread([&] {
        while (!stop.load(std::memory_order_acquire)) {
            const double hz = quantap_grid_hunt_candidate_hz(hunt);
            const int state = quantap_grid_hunt_state(hunt);
            const int bits = quantap_grid_hunt_candidate_bits(hunt);
            (void)quantap_grid_hunt_tried_mask(hunt);
            (void)quantap_grid_hunt_alive_windows(hunt);
            (void)quantap_grid_hunt_cadence_ready(hunt);
            (void)quantap_grid_hunt_is_armed(hunt);
            QUANTAP_NATIVE_EXPECT(hz >= kPCMRate44100);
            QUANTAP_NATIVE_EXPECT(state >= quantapGridHuntStateIdle);
            QUANTAP_NATIVE_EXPECT(bits == 0 || bits == 16 || bits == 24);
        }
    });

    for (int i = 0; i < 64; ++i) {
        const double hz = (i & 1) ? kPCMRate96000 : kPCMRate48000;
        quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, hz, hz, static_cast<uint32_t>(i & 7), 0, 0, 24);
        quantap_grid_hunt_set_tried_mask(hunt, static_cast<uint32_t>(i & 15));
        if ((i & 7) == 0) {
            quantap_grid_hunt_lease(hunt, 0);
            quantap_grid_hunt_lease(hunt, 1);
        }
    }
    stop.store(true, std::memory_order_release);
    packThread.join();
    readerThread.join();
    quantap_grid_hunt_lease(hunt, 0);
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kPCMRate96000, kPCMRate96000, 3u, 0, 0, 24);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_grid_hunt_candidate_hz(hunt), kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_tried_mask(hunt), 3u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_candidate_bits(hunt), 24);
}

} // namespace

int runGridHuntOrchestratorMicroPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testLockedFat16BitSameRateScrubStaysLocked();
    testLockedBitsClearWithTheLock();
    testLockedTapStampDisagreementStaysOnTheAllowance();
    testLockedPackMismatchStillLeaves();
    testConcurrentDrainUnleaseAndGettersStaySafe();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_GridHuntOrchestratorMicroPolicyTestsMore
