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

void* _Nullable quantap_play_path_host_ctx(void);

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

inline const QuantapSessionExecutionPlayBindings* _Nullable quantapSessionExecutionResolvePlayBindings(
    const QuantapSessionExecutionRunContext* _Nullable run_ctx,
    const QuantapSessionExecutionPlayBindings* _Nullable bindings) {
    if (bindings != nullptr) {
        return bindings;
    }
    if (run_ctx != nullptr && run_ctx->playBindings != nullptr) {
        return run_ctx->playBindings;
    }
    return nullptr;
}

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

inline const QuantapSessionExecutionPlayBindings* _Nullable quantapSessionExecutionResolvePlayBindingsOrPublished(
    const QuantapSessionExecutionRunContext* _Nullable run_ctx,
    const QuantapSessionExecutionPlayBindings* _Nullable bindings) {
    const QuantapSessionExecutionPlayBindings* resolved =
        quantapSessionExecutionResolvePlayBindings(run_ctx, bindings);
    if (resolved != nullptr) {
        return resolved;
    }
    static thread_local QuantapSessionExecutionPlayBindings published{};
    published = QuantapSessionExecutionPlayBindings{};
    if (quantap_play_path_copy(&published) != 0) {
        return &published;
    }
    return nullptr;
}

#endif /* __cplusplus */
