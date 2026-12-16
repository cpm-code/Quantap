#include "KeepLeaveDoor.h"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackDoor.h"

#include <cmath>

extern "C" double quantap_grid_hunt_cold_start_hz(void);

namespace {

using quantap::policy::liveRate;
using quantap::policy::ratesMatch;

int hasTapData(double measuredHz, int lost) {
    return ((measuredHz >= quantap_pcm_min_rate() || lost != 0) ? 1 : 0);
}

} // namespace

extern "C" {

int quantap_keep_notify_egress_decision(int softCrossTrackKeep, int musicFeeding) {
    if (softCrossTrackKeep != 0) {
        return quantapKeepNotifyFeedThrough;
    }
    return musicFeeding != 0 ? quantapKeepNotifyOpenAfterWipe
                             : quantapKeepNotifyDeferUntilMusic;
}

int quantap_keep_notify_wipes_ring(int soft) {
    return ((soft == 0) ? 1 : 0);
}

int quantap_keep_notify_soft_release_must_reopen(int softKeep, int gated) {
    return ((softKeep != 0 && gated != 0) ? 1 : 0);
}

int quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(
    int egressGated,
    int ownsLockRate,
    int holdMixHuntWait,
    int holdKeepProve,
    int egressAccepting,
    int ingestEnabled) {
    if (egressGated != 0) {
        return 0;
    }
    if (ownsLockRate == 0) {
        return 0;
    }
    if (holdMixHuntWait != 0 || holdKeepProve != 0) {
        return 0;
    }
    if (egressAccepting != 0 && ingestEnabled != 0) {
        return 0;
    }
    return 1;
}

int quantap_grid_prove_mask_action(int state, int kind, int event) {
    switch (event) {
    case quantapGridProveEventTrackNotifyKeep:
        return quantapGridProveActionArmKeep;
    case quantapGridProveEventPostLockUnmute:
        if (kind == quantapGridProveKindKeep) {
            return quantapGridProveActionNone;
        }
        if (kind == quantapGridProveKindScrub && state == quantapGridProveStateProving) {
            return quantapGridProveActionNone;
        }
        return quantapGridProveActionArmScrub;
    case quantapGridProveEventProvenSame:
        if (kind != quantapGridProveKindKeep) {
            return quantapGridProveActionNone;
        }
        return quantapGridProveActionRelease;
    case quantapGridProveEventProvenClean:
        if (kind != quantapGridProveKindScrub || state != quantapGridProveStateProving) {
            return quantapGridProveActionNone;
        }
        return quantapGridProveActionRelease;
    case quantapGridProveEventDropRehunt:
        return quantapGridProveActionWipeAndClear;
    case quantapGridProveEventClear:
        if (state == quantapGridProveStateIdle && kind == quantapGridProveKindNone) {
            return quantapGridProveActionNone;
        }
        return quantapGridProveActionClearOnly;
    default:
        return quantapGridProveActionNone;
    }
}

int quantap_grid_prove_mask_next_state(int state, int action) {
    switch (action) {
    case quantapGridProveActionNone:
        return state;
    case quantapGridProveActionArmKeep:
        return quantapGridProveStateIdle;
    case quantapGridProveActionArmScrub:
        return quantapGridProveStateProving;
    case quantapGridProveActionRelease:
    case quantapGridProveActionWipeAndClear:
    case quantapGridProveActionClearOnly:
        return quantapGridProveStateIdle;
    default:
        return state;
    }
}

int quantap_grid_prove_mask_next_kind(int kind, int action) {
    switch (action) {
    case quantapGridProveActionNone:
        return kind;
    case quantapGridProveActionArmKeep:
        return quantapGridProveKindKeep;
    case quantapGridProveActionArmScrub:
        return quantapGridProveKindScrub;
    case quantapGridProveActionRelease:
    case quantapGridProveActionWipeAndClear:
    case quantapGridProveActionClearOnly:
        return quantapGridProveKindNone;
    default:
        return kind;
    }
}

int quantap_grid_prove_mask_shields_rehunt(int state, int kind) {
    return ((
                state == quantapGridProveStateProving && kind == quantapGridProveKindScrub)
                ? 1
                : 0);
}

int quantap_grid_prove_mask_may_rehunt(int state, int kind) {
    return ((quantap_grid_prove_mask_shields_rehunt(state, kind) == 0) ? 1 : 0);
}

int quantap_grid_prove_mask_may_use_gapless_pre_fence(int gaplessPreFence) {
    return ((gaplessPreFence != 0) ? 1 : 0);
}

int quantap_grid_prove_mask_may_skip_grid_reset_on_arm(int gaplessPreFence) {
    return ((gaplessPreFence != 0) ? 1 : 0);
}

int quantap_grid_prove_mask_may_release_keep(int /*state*/, int kind) {
    return ((kind == quantapGridProveKindKeep) ? 1 : 0);
}

int quantap_pending_wrong_hz_should_drop(
    int whyWrongHz,
    int ownsLock,
    int shieldUp,
    int hardResidual,
    int cadenceOutsideBand) {
    if (whyWrongHz == 0 || ownsLock == 0) {
        return 0;
    }
    if (cadenceOutsideBand == 0) {
        return 1;
    }
    if (hardResidual != 0) {
        return 0;
    }
    return ((shieldUp != 0) ? 1 : 0);
}

int quantap_park_from_tap_action(
    int sessionPhase,
    int streaming,
    int tapIOArmed,
    int followsMusic,
    double measuredHz,
    int lost,
    int silent,
    int armed,
    int parkTaskInFlight) {
    if ((streaming == 0 && tapIOArmed == 0) || followsMusic == 0 || parkTaskInFlight != 0) {
        return quantapParkFromTapNone;
    }
    switch (sessionPhase) {
    case quantapKeepLeavePhaseIdle:
        if (hasTapData(measuredHz, lost) == 0) {
            return quantapParkFromTapNone;
        }
        return quantapParkFromTapParkIdle;
    case quantapKeepLeavePhaseHeld:
        // Same predicate as quantap_grid_hunt_is_delivering, without linking GridHunt.
        if (silent != 0 || lost != 0 || !pcmMeasuredCadenceLive(measuredHz)) {
            return quantapParkFromTapNone;
        }
        return quantapParkFromTapParkResumeHeld;
    case quantapKeepLeavePhaseHunting:
        return armed != 0 ? quantapParkFromTapNone
                          : quantapParkFromTapRearmHunting;
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
    default:
        return quantapParkFromTapNone;
    }
}

double quantap_monitoring_start_park_hz(
    int sessionPhase,
    double lockedHz,
    double candidateHz,
    double mixHz,
    int followsMusic,
    int armed,
    int aliveWindows) {
    if (followsMusic == 0) {
        return 0.0;
    }
    switch (sessionPhase) {
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
        if (!liveRate(lockedHz) || ratesMatch(mixHz, lockedHz) == 0) {
            return 0.0;
        }
        return quantap_sanitized_rate(lockedHz, lockedHz);
    case quantapKeepLeavePhaseHunting:
        if (armed == 0 || !liveRate(candidateHz) || ratesMatch(mixHz, candidateHz) == 0 || aliveWindows < 1) {
            return 0.0;
        }
        return quantap_sanitized_rate(candidateHz, candidateHz);
    case quantapKeepLeavePhaseIdle:
    case quantapKeepLeavePhaseHeld:
    default:
        return 0.0;
    }
}

int quantap_start_park_skip(
    int sessionPhase,
    double parkHz,
    double lockedHz,
    double candidateHz,
    double mixHz,
    int followsMusic,
    int armed,
    int aliveWindows) {
    if (followsMusic == 0 || !liveRate(parkHz)) {
        return quantapStartParkSkipNone;
    }
    const double park = quantap_sanitized_rate(parkHz, parkHz);
    if (ratesMatch(mixHz, park) == 0) {
        return quantapStartParkSkipNone;
    }
    switch (sessionPhase) {
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
        if (!liveRate(lockedHz) || ratesMatch(lockedHz, park) == 0) {
            return quantapStartParkSkipNone;
        }
        return quantapStartParkSkipPreserveLock;
    case quantapKeepLeavePhaseHunting:
        if (armed == 0 || !liveRate(candidateHz) || ratesMatch(candidateHz, park) == 0 || aliveWindows < 1) {
            return quantapStartParkSkipNone;
        }
        return quantapStartParkSkipPreserveHunt;
    case quantapKeepLeavePhaseIdle:
    case quantapKeepLeavePhaseHeld:
    default:
        return quantapStartParkSkipNone;
    }
}

int quantap_grid_hunt_has_tap_data(double measuredHz, int lost) {
    return hasTapData(measuredHz, lost);
}

int quantap_grid_hunt_should_listen_on_sensor_publish(
    int confirm16, int confirm24, int modified24, int silent) {
    if (silent != 0 || modified24 != 0) return 0;
    return ((confirm16 >= 1 || confirm24 >= 1) ? 1 : 0);
}

double quantap_grid_hunt_follow_music_clock_hz(
    int sessionPhase, double lockedHz, double candidateHz, double mixHz) {
    // Match StreamFormat.isLiveRate: finite and at/above PCM floor.
    auto live = [](double hz) {
        return std::isfinite(hz) && hz >= quantap_pcm_min_rate();
    };
    switch (sessionPhase) {
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
        if (live(lockedHz)) {
            return quantap_sanitized_rate(lockedHz, lockedHz);
        }
        break;
    case quantapKeepLeavePhaseHunting:
    case quantapKeepLeavePhaseHeld:
        if (live(candidateHz)) {
            return quantap_sanitized_rate(candidateHz, candidateHz);
        }
        break;
    case quantapKeepLeavePhaseIdle:
    default:
        break;
    }
    if (live(mixHz)) {
        return quantap_sanitized_rate(mixHz, mixHz);
    }
    return quantap_grid_hunt_cold_start_hz();
}

int quantap_grid_hunt_should_enter_on_tap_data(int hasTap, int sessionPhase) {
    if (hasTap == 0) return 0;
    switch (sessionPhase) {
    case quantapKeepLeavePhaseIdle:
    case quantapKeepLeavePhaseHunting:
    case quantapKeepLeavePhaseHeld:
        return 1;
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
    default:
        return 0;
    }
}

int quantap_grid_hunt_may_park_from_tap(int streaming, int tapIOArmed) {
    return ((streaming != 0 || tapIOArmed != 0) ? 1 : 0);
}

int quantap_grid_hunt_may_drive_hunt(int followsMusic) {
    return ((followsMusic != 0) ? 1 : 0);
}

int quantap_grid_hunt_preserves_monitoring_hunt_on_stop(int sessionPhase) {
    switch (sessionPhase) {
    case quantapKeepLeavePhasePlaying:
    case quantapKeepLeavePhaseHunting:
        return 1;
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhaseHeld:
    case quantapKeepLeavePhaseIdle:
    default:
        return 0;
    }
}

int quantap_grid_hunt_should_cancel_for_user_override(int sessionPhase) {
    switch (sessionPhase) {
    case quantapKeepLeavePhaseHunting:
    case quantapKeepLeavePhaseHeld:
        return 1;
    case quantapKeepLeavePhaseIdle:
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
    default:
        return 0;
    }
}

int quantap_grid_hunt_should_resume_from_held(
    int sessionPhase, double measuredHz, int lost, int silent) {
    if (sessionPhase != quantapKeepLeavePhaseHeld) return 0;
    // Same predicate as quantap_grid_hunt_is_delivering, without linking GridHuntPolicy.
    if (silent != 0 || lost != 0 || !pcmMeasuredCadenceLive(measuredHz)) return 0;
    return 1;
}

} // extern "C"
