#include "GridSessionBridge.h"
#include "GridHuntListen.h"
#include "PipeModeBridge.h"
#include "TrackRateNotify.h"
#include "MixPlaybackBridge.h"
#include <cmath>

namespace {

int pushEffect(int* outEffects, int count, int effect) {
    if (count < 0 || count >= quantapGridSessionMaxEffects) return count;
    outEffects[count] = effect;
    return count + 1;
}

int stay(
    int phase,
    int mode,
    int* outPhase,
    int* outMode,
    int* outEffects,
    int e0 = -1,
    int e1 = -1,
    int e2 = -1) {
    *outPhase = phase;
    *outMode = mode;
    int n = 0;
    if (e0 >= 0) n = pushEffect(outEffects, n, e0);
    if (e1 >= 0) n = pushEffect(outEffects, n, e1);
    if (e2 >= 0) n = pushEffect(outEffects, n, e2);
    return n;
}

int mayAdopt(int mode, int historyEnabled, int gridBitPerfect) {
    return quantap_grid_session_may_adopt_seed(mode, historyEnabled, gridBitPerfect);
}

int transitionIdle(
    int event, int mode, int* outPhase, int* outMode, int* outEffects) {
    switch (event) {
    case quantapGridSessionEventTapAlive:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectPark);
    case quantapGridSessionEventStop:
        return stay(
            quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects);
    default:
        return stay(quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    }
}

int transitionHunting(
    int event,
    int mode,
    int packMatchesCandidate,
    int historyEnabled,
    int gridBitPerfect,
    int* outPhase,
    int* outMode,
    int* outEffects) {
    switch (event) {
    case quantapGridSessionEventMayPlay:
        if (packMatchesCandidate == 0) {
            return stay(
                quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
                quantapGridSessionEffectWait);
        }
        *outPhase = quantapTrackRatePhaseHandingOff;
        *outMode = quantapGridPlayingModeProven;
        {
            int n = pushEffect(outEffects, 0, quantapGridSessionEffectLock);
            if (mayAdopt(
                    quantapGridPlayingModeProven, historyEnabled, gridBitPerfect)) {
                n = pushEffect(outEffects, n, quantapGridSessionEffectAdoptSeed);
            }
            return n;
        }
    case quantapGridSessionEventColdStep:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectPark);
    case quantapGridSessionEventPackLagRefuse:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    case quantapGridSessionEventHoldTimeout:
        return stay(quantapTrackRatePhaseHeld, mode, outPhase, outMode, outEffects, quantapGridSessionEffectHold);
    case quantapGridSessionEventTrackRepark:
    case quantapGridSessionEventTrackKeep:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectRepark, quantapGridSessionEffectPark);
    case quantapGridSessionEventStop:
        return stay(
            quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects);
    case quantapGridSessionEventTapAlive:
    case quantapGridSessionEventHandoffUnmute:
    case quantapGridSessionEventRehuntArmed:
    case quantapGridSessionEventProvenSeedConflict:
    case quantapGridSessionEventPause:
    case quantapGridSessionEventUnpause:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    default:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    }
}

int transitionHandingOff(
    int event, int mode, int* outPhase, int* outMode, int* outEffects) {
    switch (event) {
    case quantapGridSessionEventHandoffUnmute:
        return stay(
            quantapTrackRatePhasePlaying, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectUnmute);
    case quantapGridSessionEventRehuntArmed:
    case quantapGridSessionEventProvenSeedConflict:
        return stay(
            quantapTrackRatePhaseHandingOff, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    case quantapGridSessionEventPause:
        return stay(
            quantapTrackRatePhaseHandingOff, quantapGridPlayingModePauseHold,
            outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    case quantapGridSessionEventUnpause:
        return stay(
            quantapTrackRatePhaseHandingOff, quantapGridPlayingModeProven,
            outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    case quantapGridSessionEventTrackKeep:
        return stay(
            quantapTrackRatePhaseHandingOff, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectKeepLock);
    case quantapGridSessionEventTrackRepark:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectRepark, quantapGridSessionEffectPark);
    case quantapGridSessionEventStop:
        return stay(
            quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects);
    default:
        return stay(
            quantapTrackRatePhaseHandingOff, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    }
}

int transitionPlaying(
    int event,
    int mode,
    int hasTrustedSeed,
    int seedMatchesLock,
    int historyEnabled,
    int gridBitPerfect,
    int* outPhase,
    int* outMode,
    int* outEffects) {
    switch (event) {
    case quantapGridSessionEventRehuntArmed:
        // may_rehunt is true only in playing — this arm is already playing.
        if (mode == quantapGridPlayingModePauseHold) {
            return stay(
                quantapTrackRatePhasePlaying, mode, outPhase, outMode, outEffects,
                quantapGridSessionEffectWait);
        }
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectRehunt, quantapGridSessionEffectPark);
    case quantapGridSessionEventProvenSeedConflict:
        if (hasTrustedSeed == 0 || seedMatchesLock != 0) {
            return stay(
                quantapTrackRatePhasePlaying, mode, outPhase, outMode, outEffects,
                quantapGridSessionEffectWait);
        }
        *outPhase = quantapTrackRatePhasePlaying;
        *outMode = quantapGridPlayingModeProven;
        if (mayAdopt(
                quantapGridPlayingModeProven, historyEnabled, gridBitPerfect)) {
            return pushEffect(outEffects, 0, quantapGridSessionEffectAdoptSeed);
        }
        return pushEffect(outEffects, 0, quantapGridSessionEffectWait);
    case quantapGridSessionEventPause:
        return stay(
            quantapTrackRatePhasePlaying, quantapGridPlayingModePauseHold,
            outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    case quantapGridSessionEventUnpause:
        return stay(
            quantapTrackRatePhasePlaying, quantapGridPlayingModeProven,
            outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    case quantapGridSessionEventTrackKeep:
        return stay(
            quantapTrackRatePhasePlaying, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectKeepLock);
    case quantapGridSessionEventTrackRepark:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectRepark, quantapGridSessionEffectPark);
    case quantapGridSessionEventStop:
        return stay(
            quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects);
    default:
        return stay(
            quantapTrackRatePhasePlaying, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    }
}

int transitionHeld(
    int event,
    int mode,
    int packMatchesCandidate,
    int historyEnabled,
    int gridBitPerfect,
    int* outPhase,
    int* outMode,
    int* outEffects) {
    switch (event) {
    case quantapGridSessionEventTapAlive:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectPark);
    case quantapGridSessionEventMayPlay:
        if (packMatchesCandidate == 0) {
            return stay(
                quantapTrackRatePhaseHeld, mode, outPhase, outMode, outEffects,
                quantapGridSessionEffectWait);
        }
        *outPhase = quantapTrackRatePhaseHandingOff;
        *outMode = quantapGridPlayingModeProven;
        {
            int n = pushEffect(outEffects, 0, quantapGridSessionEffectLock);
            if (mayAdopt(
                    quantapGridPlayingModeProven, historyEnabled, gridBitPerfect)) {
                n = pushEffect(outEffects, n, quantapGridSessionEffectAdoptSeed);
            }
            return n;
        }
    case quantapGridSessionEventTrackRepark:
    case quantapGridSessionEventTrackKeep:
        return stay(
            quantapTrackRatePhaseHunting, mode, outPhase, outMode, outEffects,
            quantapGridSessionEffectRepark, quantapGridSessionEffectPark);
    case quantapGridSessionEventStop:
        return stay(
            quantapTrackRatePhaseIdle, mode, outPhase, outMode, outEffects);
    default:
        return stay(quantapTrackRatePhaseHeld, mode, outPhase, outMode, outEffects, quantapGridSessionEffectWait);
    }
}

} // namespace

extern "C" {

int quantap_grid_session_transition(
    int phase,
    int event,
    int playingMode,
    int packMatchesCandidate,
    int hasTrustedSeed,
    int seedMatchesLock,
    int historyEnabled,
    int gridBitPerfect,
    int* outPhase,
    int* outMode,
    int* outEffects) {
    if (outPhase == nullptr || outMode == nullptr || outEffects == nullptr) {
        return 0;
    }
    for (int i = 0; i < quantapGridSessionMaxEffects; ++i) outEffects[i] = -1;

    switch (phase) {
    case quantapTrackRatePhaseIdle:
        return transitionIdle(event, playingMode, outPhase, outMode, outEffects);
    case quantapTrackRatePhaseHunting:
        return transitionHunting(
            event, playingMode, packMatchesCandidate, historyEnabled,
            gridBitPerfect, outPhase, outMode, outEffects);
    case quantapTrackRatePhaseHandingOff:
        return transitionHandingOff(
            event, playingMode, outPhase, outMode, outEffects);
    case quantapTrackRatePhasePlaying:
        return transitionPlaying(
            event, playingMode, hasTrustedSeed, seedMatchesLock, historyEnabled,
            gridBitPerfect, outPhase, outMode, outEffects);
    case quantapTrackRatePhaseHeld:
        return transitionHeld(
            event, playingMode, packMatchesCandidate, historyEnabled,
            gridBitPerfect, outPhase, outMode, outEffects);
    default:
        return stay(
            quantapTrackRatePhaseIdle, playingMode, outPhase, outMode, outEffects,
            quantapGridSessionEffectWait);
    }
}

int quantap_grid_hunt_generation_should_abort_apply(
    uint64_t jobEpoch,
    uint64_t currentEpoch,
    int cancelled) {
    return ((cancelled != 0 || jobEpoch != currentEpoch) ? 1 : 0);
}

int quantap_grid_hunt_generation_skips_fade(
    double mixHz,
    double targetHz,
    int previousPhase,
    double previousCandidateHz) {
    return ((
                quantap_hal_rate_matches(mixHz, targetHz) != 0 && previousPhase == quantapTrackRatePhaseHunting && quantap_hal_rate_matches(previousCandidateHz, targetHz) != 0)
                ? 1
                : 0);
}

} // extern "C"

extern "C" {

int quantap_grid_session_owns_lock_rate(int phase) {
    return ((
                phase == quantapTrackRatePhaseHandingOff || phase == quantapTrackRatePhasePlaying)
                ? 1
                : 0);
}

int quantap_grid_session_may_rehunt(int phase) {
    return ((phase == quantapTrackRatePhasePlaying) ? 1 : 0);
}

int quantap_grid_session_may_adopt_seed(
    int playingMode, int historyEnabled, int gridBitPerfect) {
    if (historyEnabled == 0 || gridBitPerfect == 0) return 0;
    return ((playingMode == quantapGridPlayingModeProven) ? 1 : 0);
}

int quantap_grid_session_holds_until_lock(int phase) {
    return ((
                phase == quantapTrackRatePhaseHunting || phase == quantapTrackRatePhaseHeld)
                ? 1
                : 0);
}

int quantap_grid_session_holds_egress_until_proven(int phase) {
    return ((quantap_grid_session_owns_lock_rate(phase) == 0) ? 1 : 0);
}

int quantap_grid_session_may_egress_proven_gate(int phase) {
    return quantap_grid_session_holds_egress_until_proven(phase) == 0 ? 1 : 0;
}

int quantap_grid_session_holds_pipe_ready_usb(int phase, int streaming) {
    if (streaming != 0) {
        return quantap_grid_session_holds_egress_until_proven(phase);
    }
    return quantap_grid_session_holds_until_lock(phase);
}

int quantap_grid_session_may_program_pipe_ready_usb(int phase, int streaming) {
    const int holds =
        quantap_grid_session_holds_pipe_ready_usb(phase, streaming);
    return quantap_pipe_mode_may_program_pipe_ready_usb(holds);
}

int quantap_grid_session_may_progress_after_lock(int phase) {
    return quantap_grid_session_owns_lock_rate(phase);
}

int quantap_grid_session_classify_playing_mode(
    int silent, int musicIO) {
    if (quantap_grid_hunt_is_pause_or_silent(silent, musicIO) != 0) {
        return quantapGridPlayingModePauseHold;
    }
    return quantapGridPlayingModeProven;
}

} // extern "C"
