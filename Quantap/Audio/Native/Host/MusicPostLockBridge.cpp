#include "MusicPostLockBridge.h"

#include "TrackRateNotify.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace {

constexpr double kAlreadyAtZeroSeconds = 0.25;
constexpr double kDACReadyTimeoutSeconds = 3.0;
constexpr double kPostScrubTimeoutSeconds = 1.5;
constexpr double kPostScrubSpliceWaitSeconds = 0.3;
constexpr double kPollSeconds = 0.05;

bool playerAtZero(int hasPlayerPosition, double playerPositionSeconds) {
    if (hasPlayerPosition == 0) return false;
    if (!std::isfinite(playerPositionSeconds)) return false;
    if (playerPositionSeconds < 0.0) return false;
    return playerPositionSeconds <= kAlreadyAtZeroSeconds;
}

std::atomic<int> gRestartPaused{0};
} // namespace

extern "C" {

double quantap_music_post_lock_already_at_zero_seconds(void) { return kAlreadyAtZeroSeconds; }
double quantap_music_post_lock_dac_ready_timeout_seconds(void) { return kDACReadyTimeoutSeconds; }
double quantap_music_post_lock_post_scrub_timeout_seconds(void) { return kPostScrubTimeoutSeconds; }
double quantap_music_post_lock_post_scrub_splice_wait_seconds(void) { return kPostScrubSpliceWaitSeconds; }
double quantap_music_post_lock_poll_seconds(void) { return kPollSeconds; }
void quantap_music_post_lock_set_restart_paused(int on) {
    gRestartPaused.store(on != 0 ? 1 : 0, std::memory_order_relaxed);
}
int quantap_music_post_lock_restart_paused(void) {
    return gRestartPaused.load(std::memory_order_relaxed);
}

int quantap_music_post_lock_should_scrub_to_zero(int phase, int hold) {
    switch (phase) {
    case quantapTrackRatePhaseHunting:
    case quantapTrackRatePhaseHeld:
        return 1;
    case quantapTrackRatePhasePlaying:
        return 0;
    case quantapTrackRatePhaseIdle:
    case quantapTrackRatePhaseHandingOff:
        switch (hold) {
        case quantapMusicPostLockHoldMixHuntWait:
        case quantapMusicPostLockHoldStartHog:
        case quantapMusicPostLockHoldWaitExpired:
            return 1;
        case quantapMusicPostLockHoldNone:
        case quantapMusicPostLockHoldKeepProve:
        default:
            return 0;
        }
    default:
        return 0;
    }
}

int quantap_music_post_lock_is_dac_ready(
    int wantsLocalDAC,
    int dacRenderingTarget,
    int dacClockAtLockedRate,
    int dacIdle,
    int restampCalled) {
    if (restampCalled == 0) return 0;
    if (wantsLocalDAC != 0) {
        return ((
                    dacRenderingTarget != 0 && dacClockAtLockedRate != 0 && dacIdle != 0)
                    ? 1
                    : 0);
    }
    return 1;
}

int quantap_music_post_lock_is_post_scrub_stream_ready(
    int scrubSucceeded,
    int hasPlayerPosition,
    double playerPositionSeconds,
    int cadenceMatchesLocked,
    int cadenceLost,
    int musicIOLive,
    int egressHoldReleased,
    double sinceScrubSeconds) {
    if (scrubSucceeded == 0 || cadenceLost != 0 || cadenceMatchesLocked == 0 || musicIOLive == 0) {
        return 0;
    }
    if (hasPlayerPosition != 0 && !playerAtZero(hasPlayerPosition, playerPositionSeconds)) {
        return 0;
    }
    const int spliceWaitElapsed =
        ((sinceScrubSeconds >= kPostScrubSpliceWaitSeconds) ? 1 : 0);
    return ((egressHoldReleased != 0 || spliceWaitElapsed != 0) ? 1 : 0);
}

int quantap_music_post_lock_may_play(int dacReady) {
    return dacReady != 0 ? 1 : 0;
}

int quantap_music_post_lock_is_player_at_zero(
    int hasPosition,
    double positionSeconds,
    double alreadyAtZeroSeconds) {
    if (hasPosition == 0) return 0;
    if (!(positionSeconds == positionSeconds)) return 0; // NaN
    if (positionSeconds < 0.0) return 0;
    if (positionSeconds > alreadyAtZeroSeconds) return 0;
    return 1;
}

int quantap_music_post_lock_handoff_unmute_gate(int phase, int taskCancelled) {
    if (taskCancelled != 0) return quantapMusicPostLockHandoffAbort;
    switch (phase) {
    case quantapTrackRatePhaseHandingOff:
        return quantapMusicPostLockHandoffApplyTransition;
    case quantapTrackRatePhasePlaying:
        return quantapMusicPostLockHandoffSideEffectsOnly;
    case quantapTrackRatePhaseIdle:
    case quantapTrackRatePhaseHunting:
    case quantapTrackRatePhaseHeld:
    default:
        return quantapMusicPostLockHandoffAbort;
    }
}

int quantap_music_post_lock_restart_action(
    int trigger,
    int scriptingAvailable,
    int allowOncePermitsTell,
    int hasPlayerPosition,
    double playerPositionSeconds,
    double alreadyAtZeroSeconds) {
    if (trigger != quantapMusicPostLockTriggerGridLock) {
        return quantapMusicPostLockActionSkipNotLock;
    }
    if (scriptingAvailable == 0 || allowOncePermitsTell == 0) {
        return quantapMusicPostLockActionSkipUnavailable;
    }
    if (hasPlayerPosition != 0 && std::isfinite(playerPositionSeconds) &&
        playerPositionSeconds >= 0.0 &&
        playerPositionSeconds <= alreadyAtZeroSeconds) {
        return quantapMusicPostLockActionSkipAlreadyAtZero;
    }
    return quantapMusicPostLockActionRestart;
}

int quantap_music_post_lock_restart_outcome(
    int action,
    int dacReady,
    int buffersCleared,
    int playSucceeded,
    int postScrubReady) {
    switch (action) {
    case quantapMusicPostLockActionSkipNotLock:
        return quantapMusicPostLockOutcomeSkippedNotLock;
    case quantapMusicPostLockActionSkipAlreadyAtZero:
        return quantapMusicPostLockOutcomeSkippedAlreadyAtZero;
    case quantapMusicPostLockActionSkipUnavailable:
        return quantapMusicPostLockOutcomeSkippedUnavailable;
    case quantapMusicPostLockActionRestart:
        if (dacReady == 0) {
            return quantapMusicPostLockOutcomeDACReadyTimeout;
        }
        if (buffersCleared == 0) {
            return quantapMusicPostLockOutcomeClearFailed;
        }
        if (quantap_music_post_lock_may_play(dacReady) == 0) {
            return quantapMusicPostLockOutcomePlayBlockedDACNotReady;
        }
        if (playSucceeded == 0) {
            return quantapMusicPostLockOutcomePlayFailed;
        }
        if (postScrubReady == 0) {
            return quantapMusicPostLockOutcomePostScrubTimeout;
        }
        return quantapMusicPostLockOutcomeRestarted;
    default:
        return quantapMusicPostLockOutcomeSkippedNotLock;
    }
}

int quantap_local_dac_hold_is_holding(int cause) {
    return cause != quantapMusicPostLockHoldNone ? 1 : 0;
}

int quantap_grid_mix_hunt_hold_cause(int phase) {
    switch (phase) {
    case quantapTrackRatePhaseIdle:
    case quantapTrackRatePhasePlaying:
        return quantapMusicPostLockHoldNone;
    case quantapTrackRatePhaseHunting:
    case quantapTrackRatePhaseHandingOff:
        return quantapMusicPostLockHoldMixHuntWait;
    case quantapTrackRatePhaseHeld:
        return quantapMusicPostLockHoldWaitExpired;
    default:
        return quantapMusicPostLockHoldNone;
    }
}

int quantap_bit_exact_play_block_for_hold(int holdCause) {
    switch (holdCause) {
    case 1: // mixHuntWait
        return quantapBitExactPlayBlockLocalDACHoldWait;
    case 2: // startHog
        return quantapBitExactPlayBlockLocalDACHoldStartHog;
    case 3: // waitExpired
        return quantapBitExactPlayBlockLocalDACHoldExpired;
    case 4: // keepProve
        return quantapBitExactPlayBlockLocalDACHoldKeepProve;
    default:
        return -1;
    }
}

int quantap_bit_exact_play_block(
    int ingestOn,
    int musicPlaying,
    int holdCause,
    int isLocalDACMode,
    int localDACLive,
    int usbVolume,
    int integerClient,
    int integerDeclined) {
    if (musicPlaying != 0) return quantapBitExactPlayBlockMusicPlaying;
    if (ingestOn == 0) return quantapBitExactPlayBlockIngestOff;
    const int hold = quantap_bit_exact_play_block_for_hold(holdCause);
    if (hold >= 0) return hold;
    if (isLocalDACMode == 0) return quantapBitExactPlayBlockNotLocalDACMode;
    if (localDACLive == 0) return quantapBitExactPlayBlockLocalDACNotLive;
    if (usbVolume == 0) return quantapBitExactPlayBlockSoftwareVolume;
    if (integerDeclined != 0) return quantapBitExactPlayBlockIntegerDeclined;
    if (integerClient == 0) return quantapBitExactPlayBlockNotIntegerClient;
    return -1;
}

int quantap_bit_exact_music_may_begin(int ingestOn, int musicPlaying) {
    return ((ingestOn != 0 && musicPlaying == 0) ? 1 : 0);
}

int quantap_bit_exact_music_banner(int active, int ingestOn, int musicPlaying) {
    if (musicPlaying != 0) {
        return active != 0 ? quantapBitExactMusicBannerPauseBeforeStop
                           : quantapBitExactMusicBannerPauseBeforePlay;
    }
    if (active != 0) return quantapBitExactMusicBannerDoNotStart;
    if (ingestOn == 0) return quantapBitExactMusicBannerStartIngestFirst;
    return -1;
}

} // extern "C"
