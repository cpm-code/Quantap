#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Max-since-last-take peak latches for PCM ring VU / display meters.

typedef struct QuantapPCMRingMeter QuantapPCMRingMeter;

QuantapPCMRingMeter* _Nullable quantap_pcm_ring_meter_create(void);
void quantap_pcm_ring_meter_destroy(QuantapPCMRingMeter* _Nullable meter);

void quantap_pcm_ring_meter_reset(QuantapPCMRingMeter* _Nullable meter);

void quantap_pcm_ring_meter_note_ingest(
    QuantapPCMRingMeter* _Nullable meter, float l, float r);
void quantap_pcm_ring_meter_note_output(
    QuantapPCMRingMeter* _Nullable meter, float l, float r);

void quantap_pcm_ring_meter_take_ingest(
    QuantapPCMRingMeter* _Nullable meter, float* _Nonnull outL, float* _Nonnull outR);
void quantap_pcm_ring_meter_take_display(
    QuantapPCMRingMeter* _Nullable meter, float* _Nonnull outL, float* _Nonnull outR);

void quantap_pcm_ring_meter_peek_ingest_slices(
    QuantapPCMRingMeter* _Nullable meter, float* _Nonnull outL, float* _Nonnull outR);

/// Live play-pack ring wipe must run under `quantap_fanout_begin_wipe_barrier`.
int quantap_fanout_live_pack_wipe_requires_barrier(void);

/// Names the CI check `scripts/check-fanout-live-pack-wipe-barrier.py`.
const char* quantap_fanout_live_pack_wipe_barrier_check_script(void);

/// Off-tail hunt wipe must barrier-wipe before `fanout.stop` (no copy during wipe).
int quantap_fanout_off_tail_barrier_before_stop(void);

QUANTAP_C_BRIDGE_END
