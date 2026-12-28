#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// `GridSessionEvent` CaseIterable order.
typedef enum QuantapGridSessionEvent : int32_t {
    quantapGridSessionEventTapAlive __attribute__((swift_name("tapAlive"))) = 0,
    quantapGridSessionEventMayPlay __attribute__((swift_name("mayPlay"))) = 1,
    quantapGridSessionEventColdStep __attribute__((swift_name("coldStep"))) = 2,
    quantapGridSessionEventPackLagRefuse __attribute__((swift_name("packLagRefuse"))) = 3,
    quantapGridSessionEventHandoffUnmute __attribute__((swift_name("handoffUnmute"))) = 4,
    quantapGridSessionEventRehuntArmed __attribute__((swift_name("rehuntArmed"))) = 5,
    quantapGridSessionEventProvenSeedConflict __attribute__((swift_name("provenSeedConflict"))) = 6,
    quantapGridSessionEventPause __attribute__((swift_name("pause"))) = 7,
    quantapGridSessionEventUnpause __attribute__((swift_name("unpause"))) = 8,
    quantapGridSessionEventHoldTimeout __attribute__((swift_name("holdTimeout"))) = 9,
    quantapGridSessionEventTrackKeep __attribute__((swift_name("trackKeep"))) = 10,
    quantapGridSessionEventTrackRepark __attribute__((swift_name("trackRepark"))) = 11,
    quantapGridSessionEventStop __attribute__((swift_name("stop"))) = 12
} __attribute__((enum_extensibility(open))) QuantapGridSessionEvent;

/// `GridSessionEffect` CaseIterable order.
typedef enum QuantapGridSessionEffect : int32_t {
    quantapGridSessionEffectPark __attribute__((swift_name("park"))) = 0,
    quantapGridSessionEffectLock __attribute__((swift_name("lock"))) = 1,
    quantapGridSessionEffectAdoptSeed __attribute__((swift_name("adoptSeed"))) = 2,
    quantapGridSessionEffectRehunt __attribute__((swift_name("rehunt"))) = 3,
    quantapGridSessionEffectUnmute __attribute__((swift_name("unmute"))) = 4,
    quantapGridSessionEffectHold __attribute__((swift_name("hold"))) = 5,
    quantapGridSessionEffectWait __attribute__((swift_name("wait"))) = 6,
    quantapGridSessionEffectKeepLock __attribute__((swift_name("keepLock"))) = 7,
    quantapGridSessionEffectRepark __attribute__((swift_name("repark"))) = 8
} __attribute__((enum_extensibility(open))) QuantapGridSessionEffect;

/// `GridPlayingMode` CaseIterable order.
enum {
    quantapGridPlayingModePauseHold = 0,
    quantapGridPlayingModeProven = 1
};

enum { quantapGridSessionMaxEffects = 4 };

int quantap_grid_session_owns_lock_rate(int phase);

int quantap_grid_session_may_rehunt(int phase);

int quantap_grid_session_may_adopt_seed(
    int playingMode, int historyEnabled, int gridBitPerfect);

int quantap_grid_session_holds_until_lock(int phase);

int quantap_grid_session_holds_egress_until_proven(int phase);

int quantap_grid_session_may_egress_proven_gate(int phase);

/// Ready USB dual: streaming -> egress-until-proven; monitoring -> until-lock.
int quantap_grid_session_holds_pipe_ready_usb(int phase, int streaming);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_session_may_program_pipe_ready_usb(int phase, int streaming);
#endif

/// Same gate from C++ stores (bound pipe-source phase, else play-path phase); missing stores fail closed.
int quantap_grid_session_may_program_pipe_ready_usb_now(void);

int quantap_grid_session_may_progress_after_lock(int phase);

/// Residual off-grid chrome stays proven, not leave-lock.
int quantap_grid_session_classify_playing_mode(
    int silent, int musicIO);

/// Normative transition table. Returns effect count (0..quantapGridSessionMaxEffects); invalid args -> 0.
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
    int* outEffects);

/// `GridCadenceDuty` bit mask (proveGate / packSafety / meterOnly).
enum {
    quantapGridCadenceDutyNone = 0,
    quantapGridCadenceDutyProveGate = 1,
    quantapGridCadenceDutyPackSafety = 2,
    quantapGridCadenceDutyMeterOnly = 4
};

int quantap_grid_session_may_arm_pending_keep_egress(int phase);

int quantap_grid_session_cadence_duties(int phase);

int quantap_grid_session_cadence_gates_prove(int phase);

/// Dark Cadence pauses pack during hunt/hop lag; lock-owned -> never.
int quantap_grid_session_cadence_pauses_pack(int phase, int cadenceAliveAtCandidate);

int quantap_grid_session_cadence_may_decide_keep_wipe(int phase);

int quantap_grid_session_cadence_may_leave_lock(void);

int quantap_grid_session_soft_album_keep_ignores_cadence(int phase);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_grid_hunt_generation_should_abort_apply(
    uint64_t jobEpoch,
    uint64_t currentEpoch,
    int cancelled);

/// Skip park fade when mix already sits on `targetHz` while hunting that rate (`previousPhase` is before park).
int quantap_grid_hunt_generation_skips_fade(
    double mixHz,
    double targetHz,
    int previousPhase,
    double previousCandidateHz);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
