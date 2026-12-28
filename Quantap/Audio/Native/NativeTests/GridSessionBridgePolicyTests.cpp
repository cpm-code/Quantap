#include "NativeTestAssert.hpp"
#include "GridSessionBridge.h"
#include "TrackRateNotify.h"

#include <initializer_list>

namespace {

void expectEffects(int n, const int* got, std::initializer_list<int> want) {
    QUANTAP_NATIVE_EXPECT_EQ(n, (int)want.size());
    int i = 0;
    for (int w : want) {
        QUANTAP_NATIVE_EXPECT_EQ(got[i], w);
        ++i;
    }
}

void testHoldsUntilFamily() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_holds_until_lock(quantapTrackRatePhaseIdle), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_holds_until_lock(quantapTrackRatePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_holds_until_lock(quantapTrackRatePhaseHeld), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_holds_until_lock(quantapTrackRatePhaseHandingOff), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_holds_until_lock(quantapTrackRatePhasePlaying), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_owns_lock_rate(quantapTrackRatePhaseHandingOff), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_owns_lock_rate(quantapTrackRatePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_owns_lock_rate(quantapTrackRatePhaseHunting), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_holds_egress_until_proven(quantapTrackRatePhaseIdle), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_holds_egress_until_proven(quantapTrackRatePhasePlaying), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_egress_proven_gate(quantapTrackRatePhaseIdle), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_egress_proven_gate(quantapTrackRatePhasePlaying), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_holds_pipe_ready_usb(quantapTrackRatePhaseIdle, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_holds_pipe_ready_usb(quantapTrackRatePhaseIdle, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_holds_pipe_ready_usb(quantapTrackRatePhaseHunting, 0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb(quantapTrackRatePhaseHunting, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb(quantapTrackRatePhasePlaying, 1), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_progress_after_lock(quantapTrackRatePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_progress_after_lock(quantapTrackRatePhaseHunting), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_rehunt(quantapTrackRatePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_rehunt(quantapTrackRatePhaseHandingOff), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_adopt_seed(quantapGridPlayingModeProven, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_adopt_seed(quantapGridPlayingModePauseHold, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_adopt_seed(quantapGridPlayingModeProven, 0, 1), 0);
}

void testTransitionIdleAndHunting() {
    int phase = -1, mode = -1;
    int effects[quantapGridSessionMaxEffects];

    int n = quantap_grid_session_transition(
        quantapTrackRatePhaseIdle, quantapGridSessionEventTapAlive,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHunting);
    expectEffects(n, effects, {quantapGridSessionEffectPark});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHunting, quantapGridSessionEventMayPlay,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHandingOff);
    QUANTAP_NATIVE_EXPECT_EQ(mode, quantapGridPlayingModeProven);
    expectEffects(
        n, effects,
        {quantapGridSessionEffectLock, quantapGridSessionEffectAdoptSeed});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHunting, quantapGridSessionEventMayPlay,
        quantapGridPlayingModeProven, 0, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHunting);
    expectEffects(n, effects, {quantapGridSessionEffectWait});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHunting, quantapGridSessionEventHoldTimeout,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHeld);
    expectEffects(n, effects, {quantapGridSessionEffectHold});
}

void testTransitionHandingOffPlayingHeld() {
    int phase = -1, mode = -1;
    int effects[quantapGridSessionMaxEffects];

    int n = quantap_grid_session_transition(
        quantapTrackRatePhaseHandingOff, quantapGridSessionEventHandoffUnmute,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhasePlaying);
    expectEffects(n, effects, {quantapGridSessionEffectUnmute});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHandingOff, quantapGridSessionEventRehuntArmed,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHandingOff);
    expectEffects(n, effects, {quantapGridSessionEffectWait});

    n = quantap_grid_session_transition(
        quantapTrackRatePhasePlaying, quantapGridSessionEventRehuntArmed,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHunting);
    expectEffects(
        n, effects,
        {quantapGridSessionEffectRehunt, quantapGridSessionEffectPark});

    n = quantap_grid_session_transition(
        quantapTrackRatePhasePlaying, quantapGridSessionEventRehuntArmed,
        quantapGridPlayingModePauseHold, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhasePlaying);
    expectEffects(n, effects, {quantapGridSessionEffectWait});

    n = quantap_grid_session_transition(
        quantapTrackRatePhasePlaying, quantapGridSessionEventProvenSeedConflict,
        quantapGridPlayingModeProven, 1, 1, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhasePlaying);
    expectEffects(n, effects, {quantapGridSessionEffectAdoptSeed});

    n = quantap_grid_session_transition(
        quantapTrackRatePhasePlaying, quantapGridSessionEventTrackKeep,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    expectEffects(n, effects, {quantapGridSessionEffectKeepLock});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHeld, quantapGridSessionEventTapAlive,
        quantapGridPlayingModeProven, 1, 0, 0, 1, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHunting);
    expectEffects(n, effects, {quantapGridSessionEffectPark});

    n = quantap_grid_session_transition(
        quantapTrackRatePhaseHeld, quantapGridSessionEventMayPlay,
        quantapGridPlayingModeProven, 1, 0, 0, 0, 1, &phase, &mode, effects);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapTrackRatePhaseHandingOff);
    expectEffects(n, effects, {quantapGridSessionEffectLock});
}

void testClassifyPlayingMode() {
    // Mirrors GridSessionHandingOffDirtyTests.testClassifyPlayingModeModConfirm0IsProven.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_classify_playing_mode(1, 1), quantapGridPlayingModePauseHold);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_classify_playing_mode(0, 1), quantapGridPlayingModeProven);
    // isPauseOrSilent Software copy rows (GridMixHuntLockedMayRehuntPackOnlyTests)
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_classify_playing_mode(1, 1), quantapGridPlayingModePauseHold);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_classify_playing_mode(0, 0), quantapGridPlayingModePauseHold);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_classify_playing_mode(0, 1), quantapGridPlayingModeProven);
}

void testGridHuntGeneration() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_should_abort_apply(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_should_abort_apply(1, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_should_abort_apply(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_should_abort_apply(0, 0, 0), 0);

    // Mirrors MixClockContractMixClockPathTests park-fade rows.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_skips_fade(
            kPCMRate44100, kPCMRate44100, quantapTrackRatePhaseIdle, kPCMRate44100),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_skips_fade(
            kPCMRate44100, kPCMRate96000, quantapTrackRatePhaseHunting, kPCMRate44100),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_skips_fade(
            kPCMRate48000, kPCMRate44100, quantapTrackRatePhaseHunting, kPCMRate44100),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_generation_skips_fade(
            kPCMRate44100, kPCMRate44100, quantapTrackRatePhaseHunting, kPCMRate44100),
        1);
}

void testCadenceAndKeepEgress() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_arm_pending_keep_egress(quantapTrackRatePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_arm_pending_keep_egress(quantapTrackRatePhaseHandingOff), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_may_arm_pending_keep_egress(quantapTrackRatePhaseHunting), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_cadence_duties(quantapTrackRatePhaseIdle), quantapGridCadenceDutyNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_duties(quantapTrackRatePhaseHunting),
        quantapGridCadenceDutyProveGate | quantapGridCadenceDutyPackSafety);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_duties(quantapTrackRatePhaseHeld),
        quantapGridCadenceDutyProveGate | quantapGridCadenceDutyPackSafety);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_duties(quantapTrackRatePhasePlaying),
        quantapGridCadenceDutyMeterOnly);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_duties(quantapTrackRatePhaseHandingOff),
        quantapGridCadenceDutyMeterOnly);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_gates_prove(quantapTrackRatePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_gates_prove(quantapTrackRatePhasePlaying), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_pauses_pack(quantapTrackRatePhaseHunting, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_pauses_pack(quantapTrackRatePhaseHunting, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_pauses_pack(quantapTrackRatePhasePlaying, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_may_decide_keep_wipe(quantapTrackRatePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_may_decide_keep_wipe(quantapTrackRatePhasePlaying), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_cadence_may_leave_lock(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_soft_album_keep_ignores_cadence(quantapTrackRatePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_session_soft_album_keep_ignores_cadence(quantapTrackRatePhaseHunting), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(GridSessionBridgePolicyTests) {
    testHoldsUntilFamily();
    testTransitionIdleAndHunting();
    testTransitionHandingOffPlayingHeld();
    testClassifyPlayingMode();
    testGridHuntGeneration();
    testCadenceAndKeepEgress();
}
