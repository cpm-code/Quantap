#pragma once

#include <stdint.h>

#include "HardLeaveCommitExecution.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef QuantapHardLeaveCommitBindings QuantapSessionExecutionPlayBindings;
typedef QuantapHardLeaveCommitGateState QuantapSessionExecutionHuntStepGateState;
typedef struct QuantapReadyOutputFacts QuantapReadyOutputFacts;

typedef struct QuantapSessionExecutionKeepNotifyState {
    int32_t setKeepEgressPending;
    int32_t deferPendingOpen;
    int32_t clearKeepEgressPending;
    int32_t clearPreserveLockPending;
    int32_t clearMixHuntWaitHold;
    int32_t holdDownstreamPlayPath;
    int32_t reopenDownstreamAfterOpen;
    int32_t reopenDownstreamAfterHuntGate;
    int32_t reopenDownstreamFadeHeld;
    int32_t reopenDownstreamLabelStale;
} QuantapSessionExecutionKeepNotifyState;

void quantap_session_execution_wipe_hunt_egress_rings(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings);

void quantap_session_execution_hold_downstream_play_path(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings);

int32_t quantap_mix_follow_play_path_mute_fade_wipe(void* _Nullable ctx);

void quantap_play_path_publish(const QuantapSessionExecutionPlayBindings* _Nullable bindings);
void quantap_play_path_publish_ready_facts(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings,
    const QuantapReadyOutputFacts* _Nullable facts);
void quantap_play_path_clear(void);
void quantap_play_path_clear_owner(void* _Nullable owner);
int quantap_play_path_is_published(void);
int quantap_play_path_hold_downstream(void);
int quantap_play_path_hold_count(void);
void quantap_play_path_hold_count_reset(void);

void quantap_play_path_publish_hunt_sensors(void);
int quantap_play_path_copy(QuantapSessionExecutionPlayBindings* _Nullable out);

void quantap_session_execution_apply_hunt_step_gate(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings,
    const char* _Nonnull reason,
    QuantapSessionExecutionHuntStepGateState* _Nullable outState);

const char* quantap_session_execution_hunt_step_gate_reason(int32_t gateExec);

void quantap_session_execution_keep_notify_apply_open_egress(
    QuantapSessionExecutionKeepNotifyState* _Nullable outState);

void quantap_session_execution_apply_stale_wrong_hz_open_egress(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings,
    QuantapSessionExecutionKeepNotifyState* _Nullable outState);

void quantap_session_execution_reopen_downstream_after_proven_gate(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings,
    int32_t fadeHeld,
    QuantapSessionExecutionKeepNotifyState* _Nullable outState);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}

#include "ReclockState.h"
#include "SessionExecutionRunContext.h"

inline QuantapReclockBox* _Nullable quantapSessionExecutionPlayReclockBox(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings) {
    return bindings != nullptr ? static_cast<QuantapReclockBox*>(bindings->reclockBox) : nullptr;
}

/// Prefer the published reclock box; the disableIngest thunk is a test-only fallback when no box is bound.
inline void quantapSessionExecutionDisablePlayPathIngest(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings) {
    if (bindings == nullptr) {
        return;
    }
    if (QuantapReclockBox* box = quantapSessionExecutionPlayReclockBox(bindings)) {
        quantap_reclock_box_disable_ingest(box);
        return;
    }
    if (bindings->disableIngest != nullptr) {
        bindings->disableIngest(bindings->ctx);
    }
}

#endif /* __cplusplus */
