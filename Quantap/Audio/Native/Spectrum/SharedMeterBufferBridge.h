#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// VU meter shared buffer and display-rate publish (`SharedMeterBufferBridgePump`), driven by the 120 Hz utility timers in `AnalyserUtilityPumpBridge`; Metal paint reads snapshots.

typedef struct QuantapVUMeterLane {
    float l;
    float r;
    float holdL;
    float holdR;
} QuantapVUMeterLane;

typedef struct QuantapVUMeterFrame {
    QuantapVUMeterLane tap;
    QuantapVUMeterLane dsp;
    QuantapVUMeterLane httpTx;
    QuantapVUMeterLane httpRx;
    QuantapVUMeterLane dac;
    double fill;
    double seconds;
    int holding;
} QuantapVUMeterFrame;

typedef struct QuantapDelayFrameSnap {
    int dspOn;
    int tapFrames;
    int compareFrames;
    int multiplier;
} QuantapDelayFrameSnap;

typedef struct QuantapVUMeterStore QuantapVUMeterStore;

QuantapVUMeterStore* _Nonnull quantap_vu_meter_store_create(void);
void quantap_vu_meter_store_destroy(QuantapVUMeterStore* _Nullable store);
void quantap_vu_meter_store_reset(QuantapVUMeterStore* _Nullable store);

void quantap_vu_meter_store_publish(
    QuantapVUMeterStore* _Nullable store, const QuantapVUMeterFrame* _Nonnull frame);
/// try-lock; on miss returns last successful snapshot (main-thread fallback).
void quantap_vu_meter_store_snapshot(
    QuantapVUMeterStore* _Nullable store, QuantapVUMeterFrame* _Nonnull out);

/// Display read: per-lane max of every frame published since the previous take, so a
/// 60 Hz display never drops a 120 Hz publish. try-lock; on miss returns the last read.
void quantap_vu_meter_store_take_display(
    QuantapVUMeterStore* _Nullable store, QuantapVUMeterFrame* _Nonnull out);

void quantap_vu_meter_store_publish_delay(
    QuantapVUMeterStore* _Nullable store, const QuantapDelayFrameSnap* _Nonnull snap);
void quantap_vu_meter_store_snapshot_delay(
    QuantapVUMeterStore* _Nullable store, QuantapDelayFrameSnap* _Nonnull out);

QuantapVUMeterFrame quantap_vu_meter_frame_silent(void);
QuantapDelayFrameSnap quantap_vu_meter_delay_idle(void);

/// Assembles the 120 Hz VU frame and publishes it into the shared store; utility threads only gather peaks/stats and call tick.
typedef struct QuantapVUMeterTickInputs {
    float tapL;
    float tapR;
    int dspOn;
    float dspInputL;
    float dspInputR;
    float httpTxL;
    float httpTxR;
    float httpRxL;
    float httpRxR;
    float dacL;
    float dacR;
    double fill;
    double seconds;
    int holding;
    int delayDSPOn;
    int delayTapFrames;
    int delayCompareFrames;
    int delayMultiplier;
} QuantapVUMeterTickInputs;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Delay DSP peaks by unread DAC ring time so the needle lines up with the DAC meter.
void quantap_vu_meter_store_align_dsp(
    QuantapVUMeterStore* _Nullable store,
    uint64_t nowNs,
    uint64_t delayNs,
    int dspOn,
    float inL,
    float inR,
    float* _Nullable outL,
    float* _Nullable outR);

void quantap_vu_meter_store_display_tick(
    QuantapVUMeterStore* _Nullable store, const QuantapVUMeterTickInputs* _Nonnull inputs);
#endif

QUANTAP_C_BRIDGE_END
