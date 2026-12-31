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

QUANTAP_C_BRIDGE_END
