#pragma once

#include "PlayPathFacts.h"
#include "PackedPipeRebuildSession.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

int32_t quantap_mix_follow_may_mute_fade_wipe_via_host(void* _Nullable ctx);

int32_t quantap_mix_follow_play_path_mute_fade_wipe(void* _Nullable ctx);

int32_t quantap_mix_follow_play_path_source_to_sink_silence_fallback(void);

int32_t quantap_mix_follow_play_path_source_to_sink_listen_after_set_mix(int32_t set_mix_ok);

int32_t quantap_mix_follow_play_path_rebuild_packed_pipe(void* _Nullable ctx, const char* _Nullable reason);

int32_t quantap_mix_follow_play_path_dsp_multiplier(
    void* _Nullable ctx,
    const QuantapMixFollowFormat* _Nullable native,
    int32_t reconfigure);

int32_t quantap_mix_follow_play_path_dsp_tap_adopt(void* _Nullable ctx);

/// HTTP wire note only; `httpAdoptPackedPipe` still owns Always-24 content depth.
int32_t quantap_mix_follow_play_path_note_http(const QuantapMixFollowFormat* _Nonnull pipe);

int32_t quantap_mix_follow_play_path_note_http_host(
    void* _Nullable ctx,
    const QuantapMixFollowFormat* _Nonnull pipe);

int32_t quantap_mix_follow_play_path_needs_http_adopt(const QuantapMixFollowFormat* _Nullable pipe);

int32_t quantap_mix_follow_play_path_needs_swift_http_adopt(const QuantapMixFollowFormat* _Nullable pipe);

int32_t quantap_mix_follow_play_path_http_wire_peel(const QuantapMixFollowFormat* _Nullable pipe);

int32_t quantap_mix_follow_play_path_http_wire_peel_host(
    void* _Nullable ctx,
    const QuantapMixFollowFormat* _Nonnull pipe);

int32_t quantap_mix_follow_play_path_http_peel_host(
    void* _Nullable ctx,
    const QuantapMixFollowFormat* _Nullable pipe);

/// Always returns 0 so the host still mirrors chrome via `quantap_downstream_host`.
int32_t quantap_mix_follow_play_path_run_rebuild_downstream(void* _Nullable ctx);

/// Skips nested host chrome; returns 1 when C++ audio pass ran.
int32_t quantap_mix_follow_play_path_run_rebuild_downstream_pipe(
    void* _Nullable ctx,
    const QuantapMixFollowFormat* _Nullable pipe);

void quantap_mix_follow_play_path_hold_downstream(void);

int32_t quantap_mix_follow_play_path_set_egress_accepting(int32_t accepting);

/// Scratch must be primed on Main.
int32_t quantap_mix_follow_play_path_ready_output_flow(void* _Nullable ctx);

void quantap_mix_follow_play_path_hold_after_abort(int32_t gridHoldsEgress, int32_t gateNotReady);

int32_t quantap_mix_follow_should_hold_after_abort(int32_t grid_phase, int32_t gate_phase);

void quantap_mix_follow_play_path_hold_after_abort_for_phase(
    int32_t grid_phase,
    int32_t gate_phase);

void quantap_mix_follow_facts_overlay_play_path(QuantapMixFollowFacts* _Nonnull facts);

void quantap_mix_follow_facts_overlay_dac_transport(QuantapMixFollowFacts* _Nonnull facts);

uint64_t quantap_mix_follow_play_path_reclock_bump(void);
int32_t quantap_mix_follow_play_path_reclock_begin(double targetRate, uint64_t expected);
int32_t quantap_mix_follow_play_path_reclock_matches(double rate);
int32_t quantap_mix_follow_play_path_reclock_chrome_matches(int32_t phase);

QUANTAP_C_BRIDGE_END
