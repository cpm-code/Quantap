#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapPipeSourceSnapshot;
struct QuantapHardLeaveState;
struct QuantapSessionExecutionSnapshot;

void quantap_session_orch_reset(void);
void quantap_session_orch_read_snapshot(struct QuantapSessionExecutionSnapshot* _Nullable out);

void quantap_session_orch_set_hold_cause(int32_t code);
int32_t quantap_session_orch_hold_cause(void);

void quantap_session_orch_set_reclock_phase(int32_t code);
int32_t quantap_session_orch_reclock_phase(void);

void quantap_session_orch_set_session_phase(int32_t code);
int32_t quantap_session_orch_session_phase(void);

void quantap_session_orch_set_source_rate_origin(int has, int32_t code);
int quantap_session_orch_source_rate_origin(int32_t* _Nullable out_code);
void quantap_session_orch_clear_source_rate_origin(void);

void quantap_session_orch_set_prove_state(int32_t code);
int32_t quantap_session_orch_prove_state(void);
void quantap_session_orch_set_prove_kind(int32_t code);
int32_t quantap_session_orch_prove_kind(void);
void quantap_session_orch_set_gapless_pre_fence(int on);
int quantap_session_orch_gapless_pre_fence(void);
void quantap_session_orch_set_scrub_fresh_window(int on);
int quantap_session_orch_scrub_fresh_window(void);
void quantap_session_orch_set_scrub_fresh_confirm_baseline(int32_t baseline);
int32_t quantap_session_orch_scrub_fresh_confirm_baseline(void);
void quantap_session_orch_set_scrub_seek_pending(int on);
int quantap_session_orch_scrub_seek_pending(void);

void quantap_session_orch_hard_leave_store(const struct QuantapHardLeaveState* _Nullable state);
void quantap_session_orch_hard_leave_copy(struct QuantapHardLeaveState* _Nullable out);

void quantap_pipe_source_snapshot_bind(struct QuantapPipeSourceSnapshot* _Nullable snapshot);
void quantap_pipe_source_snapshot_unbind(struct QuantapPipeSourceSnapshot* _Nullable snapshot);
int32_t quantap_pipe_source_bound_phase(void);
double quantap_pipe_source_bound_locked_hz(void);
int quantap_pipe_source_snapshot_is_bound(void);
void quantap_pipe_source_snapshot_leave_lock_rate(void);

void quantap_pipe_source_snapshot_publish_fields(
    int hasPhase, int32_t phase, int hasLocked, double lockedHz);

QUANTAP_C_BRIDGE_END
