#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Phase codes match `quantapTrackRatePhase*` / GridSessionPhase CaseIterable.

/// `LocalDACHoldCause` CaseIterable order.
enum {
    quantapMusicPostLockHoldNone = 0,
    quantapMusicPostLockHoldMixHuntWait = 1,
    quantapMusicPostLockHoldStartHog = 2,
    quantapMusicPostLockHoldWaitExpired = 3,
    quantapMusicPostLockHoldKeepProve = 4
};

enum {
    quantapMusicPostLockHandoffApplyTransition = 0,
    quantapMusicPostLockHandoffSideEffectsOnly = 1,
    quantapMusicPostLockHandoffAbort = 2
};

enum {
    quantapMusicPostLockTriggerGridLock = 0,
    quantapMusicPostLockTriggerRateChange = 1,
    quantapMusicPostLockTriggerStartIngest = 2,
    quantapMusicPostLockTriggerAllowOnce = 3,
    quantapMusicPostLockTriggerOther = 4
};

enum {
    quantapMusicPostLockActionSkipNotLock = 0,
    quantapMusicPostLockActionSkipAlreadyAtZero = 1,
    quantapMusicPostLockActionSkipUnavailable = 2,
    quantapMusicPostLockActionRestart = 3
};

enum {
    quantapMusicPostLockOutcomeSkippedNotLock = 0,
    quantapMusicPostLockOutcomeSkippedAlreadyAtZero = 1,
    quantapMusicPostLockOutcomeSkippedUnavailable = 2,
    quantapMusicPostLockOutcomeDACReadyTimeout = 3,
    quantapMusicPostLockOutcomeClearFailed = 4,
    quantapMusicPostLockOutcomePlayBlockedDACNotReady = 5,
    quantapMusicPostLockOutcomePlayFailed = 6,
    quantapMusicPostLockOutcomePostScrubTimeout = 7,
    quantapMusicPostLockOutcomeRestarted = 8
};

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_music_post_lock_already_at_zero_seconds(void);
double quantap_music_post_lock_dac_ready_timeout_seconds(void);
double quantap_music_post_lock_post_scrub_timeout_seconds(void);
double quantap_music_post_lock_post_scrub_splice_wait_seconds(void);
double quantap_music_post_lock_poll_seconds(void);
/// Set while Music is paused for a post-lock seek, so hunt pause-gate will not close egress.
void quantap_music_post_lock_set_restart_paused(int on);
int quantap_music_post_lock_restart_paused(void);

int quantap_music_post_lock_should_scrub_to_zero(int phase, int hold);

/// Local DAC ready after restamp (wantsLocalDAC path requires render+clock+idle).
int quantap_music_post_lock_is_dac_ready(
    int wantsLocalDAC,
    int dacRenderingTarget,
    int dacClockAtLockedRate,
    int dacIdle,
    int restampCalled);

/// Post-scrub stream is from-zero content (not scrub AE alone).
/// `hasPlayerPosition` 0 → nil position (AE unread).
int quantap_music_post_lock_is_post_scrub_stream_ready(
    int scrubSucceeded,
    int hasPlayerPosition,
    double playerPositionSeconds,
    int cadenceMatchesLocked,
    int cadenceLost,
    int musicIOLive,
    int egressHoldReleased,
    double sinceScrubSeconds);

int quantap_music_post_lock_may_play(int dacReady);

int quantap_music_post_lock_is_player_at_zero(
    int hasPosition,
    double positionSeconds,
    double alreadyAtZeroSeconds);

int quantap_music_post_lock_handoff_unmute_gate(int phase, int taskCancelled);

int quantap_music_post_lock_restart_action(
    int trigger,
    int scriptingAvailable,
    int allowOncePermitsTell,
    int hasPlayerPosition,
    double playerPositionSeconds,
    double alreadyAtZeroSeconds);

int quantap_music_post_lock_restart_outcome(
    int action,
    int dacReady,
    int buffersCleared,
    int playSucceeded,
    int postScrubReady);
#endif

int quantap_local_dac_hold_is_holding(int cause);

/// GridMixHuntState / GridSessionPhase → LocalDACHoldCause.
int quantap_grid_mix_hunt_hold_cause(int phase);

enum {
    quantapBitExactPlayBlockIngestOff = 0,
    quantapBitExactPlayBlockMusicPlaying = 1,
    quantapBitExactPlayBlockLocalDACHoldWait = 2,
    quantapBitExactPlayBlockLocalDACHoldStartHog = 3,
    quantapBitExactPlayBlockLocalDACHoldExpired = 4,
    quantapBitExactPlayBlockLocalDACHoldKeepProve = 5,
    quantapBitExactPlayBlockNotLocalDACMode = 6,
    quantapBitExactPlayBlockLocalDACNotLive = 7,
    quantapBitExactPlayBlockSoftwareVolume = 8,
    quantapBitExactPlayBlockIntegerDeclined = 9,
    quantapBitExactPlayBlockNotIntegerClient = 10
};

typedef enum QuantapBitExactMusicBanner : int32_t {
    quantapBitExactMusicBannerPauseBeforePlay __attribute__((swift_name("pauseBeforePlay"))) = 0,
    quantapBitExactMusicBannerPauseBeforeStop __attribute__((swift_name("pauseBeforeStop"))) = 1,
    quantapBitExactMusicBannerDoNotStart __attribute__((swift_name("doNotStart"))) = 2,
    quantapBitExactMusicBannerStartIngestFirst __attribute__((swift_name("startIngestFirst"))) = 3
} __attribute__((enum_extensibility(open))) QuantapBitExactMusicBanner;

/// holdCause = LocalDACHoldCause CaseIterable; -1 = none/nil.
int quantap_bit_exact_play_block_for_hold(int holdCause);

int quantap_bit_exact_play_block(
    int ingestOn,
    int musicPlaying,
    int holdCause,
    int isLocalDACMode,
    int localDACLive,
    int usbVolume,
    int integerClient,
    int integerDeclined);

int quantap_bit_exact_music_may_begin(int ingestOn, int musicPlaying);

int quantap_bit_exact_music_banner(int active, int ingestOn, int musicPlaying);

QUANTAP_C_BRIDGE_END
