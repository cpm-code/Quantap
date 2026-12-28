#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `GridSessionPhase` CaseIterable order.
enum {
    quantapTrackRatePhaseIdle = 0,
    quantapTrackRatePhaseHunting = 1,
    quantapTrackRatePhaseHandingOff = 2,
    quantapTrackRatePhasePlaying = 3,
    quantapTrackRatePhaseHeld = 4
};

/// `TrackRateKeyKind` — none / pid / tk.
enum {
    quantapTrackRateKeyNone = 0,
    quantapTrackRateKeyPid = 1,
    quantapTrackRateKeyTk = 2
};

/// `TrackRateRace.NotifyAction` codes in declaration order.
enum {
    quantapTrackRateNotifyIgnore = 0,
    quantapTrackRateNotifyAdopt = 1,
    quantapTrackRateNotifyAdoptNewTrackIdle = 2,
    quantapTrackRateNotifySwitchTrackKeepLock = 3,
    quantapTrackRateNotifySwitchTrackRepark = 4
};

typedef struct QuantapTrackRateNotifyInput {
    int hasNextIdentity;
    int hasPreviousIdentity;
    int identitiesEqual;
    int sessionPhase;
    int gridClean;
    double pendingLockHz;
    int hasPendingLockHz;
    double pendingAgeSeconds;
    int hasPendingAge;
    double lockedHz;
    int hasLockedHz;
    double nextSeedHz;
    int hasNextSeedHz;
    double candidateHz;
    int hasCandidateHz;
} QuantapTrackRateNotifyInput;

typedef struct QuantapTrackRateNotifyDecision {
    int action;
    int flushPendingToNew;
} QuantapTrackRateNotifyDecision;

void quantap_track_rate_notify_decide(
    const QuantapTrackRateNotifyInput* input,
    QuantapTrackRateNotifyDecision* out);

void quantap_track_rate_first_identity_while_active(
    const QuantapTrackRateNotifyInput* input,
    QuantapTrackRateNotifyDecision* out);

double quantap_track_rate_unbound_pending_flush_max_age_seconds(void);

typedef struct QuantapTrackRateSoftKeepInput {
    int bitPerfectAtNotify;
    int gridCleanAtNotify;
    int cadenceAliveAtLock;
    int sessionOwnsLockRate;
    double lockedHz;
    int hasLockedHz;
    double nextSeedHz;
    int hasNextSeedHz;
    int previousKeyKind;
    int nextKeyKind;
    int identitiesDistinct;
    int albumUnchanged;
} QuantapTrackRateSoftKeepInput;

typedef struct QuantapTrackRateSoftKeepPlan {
    int softCrossTrackKeep;
    int gaplessAlbumKeep;
} QuantapTrackRateSoftKeepPlan;

void quantap_track_rate_soft_keep_plan(
    const QuantapTrackRateSoftKeepInput* input,
    QuantapTrackRateSoftKeepPlan* out);

int quantap_track_rate_grid_clean_for_pending_flush(
    int confirm16,
    int confirm24,
    int modified24);

int quantap_track_rate_grid_bit_perfect_for_store(
    int confirm16,
    int confirm24,
    int modified24);

int quantap_track_rate_locked_seed_disagrees(
    double lockedHz,
    int hasLocked,
    double seedHz,
    int hasSeed);

int quantap_track_rate_may_keep_lock_across_track(
    int sessionPhase,
    double lockedHz,
    int hasLockedHz);

int quantap_track_rate_may_remember_lock(
    double lockHz,
    int confirm16,
    int confirm24,
    int modified24);

/// 1 only for SwitchTrackRepark (keepLock must not snap DAC to avoid click).
int quantap_track_rate_may_snap_cross_track_notify(int action);

/// Host applies these in order.
enum {
    quantapHuntIdentityOpClearGapless = 1,
    quantapHuntIdentityOpResetGridRamp = 2,
    quantapHuntIdentityOpAssignIdentity = 3,
    quantapHuntIdentityOpClearPending = 4,
    quantapHuntIdentityOpRememberPending = 5,
    quantapHuntIdentityOpClearSourceOrigin = 6,
    quantapHuntIdentityOpSetParkSeed = 7,
    quantapHuntIdentityOpClearParkSeed = 8,
    quantapHuntIdentityOpAssignSeedIdentity = 9,
    quantapHuntIdentityOpClearSeedIdentity = 10,
    quantapHuntIdentityOpSubmitPark = 11,
    quantapHuntIdentityOpHardLeave = 12,
    quantapHuntIdentityOpProveClear = 13,
    quantapHuntIdentityOpWipe = 14,
    quantapHuntIdentityOpLogAdoptAfterHardLeave = 15,
    quantapHuntIdentityOpTrackKeep = 16,
    quantapHuntIdentityOpProveKeep = 17,
    quantapHuntIdentityOpKeepEgress = 18,
    quantapHuntIdentityOpLogWipeRings = 19,
    quantapHuntIdentityOpLogKeepAlbum = 20,
    quantapHuntIdentityOpLogKeepSoft = 21,
    quantapHuntIdentityOpLogKeepGrace = 22,
    quantapHuntIdentityOpLogFlushPending = 23,
    quantapHuntIdentityOpLogSwitchFlush = 24,
    quantapHuntIdentityOpLogKeepFlush = 25
};

enum { quantapHuntIdentityOpMax = 16 };

/// Below PCM floor is "no rate"; `kind` is Music file kind (NULL when no track).
typedef struct QuantapHuntIdentityCommitInput {
    int hasNextIdentity;
    int hasPreviousIdentity;
    int identitiesEqual;
    int sessionPhase;
    int hasPendingLockHz;
    double pendingLockHz;
    int hasPendingAge;
    double pendingAgeSeconds;
    double lockedHz;
    double candidateHz;
    int historyEnabled;
    int streaming;
    int tapIOArmed;
    int followsMusic;
    int albumUnchanged;
    int previousKeyKind;
    int nextKeyKind;
    int identitiesDistinct;
    int hardLeaveCommitted;
    int egressGated;
    int confirm16;
    int confirm24;
    int modified24;
    double measuredHz;
    int cadenceLost;
    int hasStored;
    double storedHz;
    /// 0 = no Now Playing track.
    int hasTrack;
    const char* _Nullable kind;
    int hasSampleRate;
    double sampleRate;
    int hasBitRate;
    int bitRate;
    int hasProbedDepth;
    int probedDepth;
    int hasProbedRate;
    double probedRate;
} QuantapHuntIdentityCommitInput;

typedef struct QuantapHuntIdentityKeepInput {
    int hardLeaveCommitted;
    int flushPending;
    int historyEnabled;
    int bitPerfectAtNotify;
    int gridCleanAtNotify;
    int hasPending;
    double pendingHz;
    int hasLockedHz;
    double lockedHz;
    int hasNextSeedHz;
    double nextSeedHz;
    int sessionPhase;
    int albumUnchanged;
    int previousKeyKind;
    int nextKeyKind;
    int identitiesDistinct;
    int egressGated;
    int confirm16;
    int confirm24;
    int modified24;
    double measuredHz;
    int cadenceLost;
    int hasTrack;
    const char* _Nullable kind;
    int hasSampleRate;
    double sampleRate;
    int hasBitRate;
    int bitRate;
    int hasProbedDepth;
    int probedDepth;
    int hasProbedRate;
    double probedRate;
} QuantapHuntIdentityKeepInput;

typedef struct QuantapHuntIdentityPlan {
    int32_t action;
    int32_t flushPending;
    int32_t identityTrusted;
    int32_t opCount;
    int32_t ops[quantapHuntIdentityOpMax];
    double parkSeedHz;
    double rememberHz;
    double submitParkHz;
    int32_t submitParkHasHz;
    int32_t softCrossTrackKeep;
    int32_t gaplessPreFence;
    int32_t gaplessAlbumKeep;
    int32_t setPhase;
    int32_t phaseCode;
} QuantapHuntIdentityPlan;

void quantap_hunt_identity_commit(
    const QuantapHuntIdentityCommitInput* _Nullable input,
    QuantapHuntIdentityPlan* _Nullable out);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_identity_keep_plan(
    const QuantapHuntIdentityKeepInput* _Nullable input,
    QuantapHuntIdentityPlan* _Nullable out);
#endif

/// Stash commit action + gapless flag for next music play-kick.
void quantap_hunt_identity_note_notify_action(int32_t action, int gaplessAlbumKeep);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 1 and clears stashed note.
int quantap_hunt_identity_take_notify_action(int32_t* _Nullable out);
int quantap_hunt_identity_taken_gapless_album_keep(void);
int32_t quantap_hunt_identity_taken_notify_action(void);
void quantap_hunt_identity_clear_notify_action(void);
/// KeepLock -> 0, Repark -> 1, else `mayMixPark`.
int quantap_hunt_identity_adjust_play_kick_may_mix_park(int mayMixPark, int32_t action);
/// 0 for same-rate gapless keep (keeps FIR); 1 otherwise.
int quantap_hunt_identity_play_kick_may_reset_fir(int32_t action, int gaplessAlbumKeep);
#endif

/// 1: stash playerInfo while delivering lock on album change; 0: commit on arrival.
int quantap_music_notify_hold_while_delivering(
    int sessionPhase,
    int identitiesDistinct,
    int albumUnchanged,
    double measuredHz,
    int cadenceLost,
    double lockedHz);

QUANTAP_C_BRIDGE_END
