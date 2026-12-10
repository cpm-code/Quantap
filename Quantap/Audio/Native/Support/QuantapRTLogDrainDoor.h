#pragma once

#include "QuantapRTLog.h"

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Utility-queue RT MPSC drain (pop, health/DSP format, probe dispatch); the host registers chrome callbacks only and never pops on the live drain path.

typedef struct QuantapRTLogDrainDoor QuantapRTLogDrainDoor;

typedef void (*QuantapRTLogDrainHealthFn)(void* _Nullable context, const char* _Nonnull line);
typedef void (*QuantapRTLogDrainDSPFn)(void* _Nullable context, const char* _Nonnull line);
typedef void (*QuantapRTLogDrainProbeFn)(
    void* _Nullable context,
    const QuantapRTLogRecord* _Nonnull record);

QuantapRTLogDrainDoor* _Nonnull quantap_rt_log_drain_door_create(void);
void quantap_rt_log_drain_door_destroy(QuantapRTLogDrainDoor* _Nullable door);

void quantap_rt_log_drain_door_set_health(
    QuantapRTLogDrainDoor* _Nullable door,
    QuantapRTLogDrainHealthFn _Nullable fn,
    void* _Nullable context);
void quantap_rt_log_drain_door_set_dsp(
    QuantapRTLogDrainDoor* _Nullable door,
    QuantapRTLogDrainDSPFn _Nullable fn,
    void* _Nullable context);
void quantap_rt_log_drain_door_set_probe(
    QuantapRTLogDrainDoor* _Nullable door,
    QuantapRTLogDrainProbeFn _Nullable fn,
    void* _Nullable context);

/// Pop the MPSC queue until empty. Idempotent when already empty.
void quantap_rt_log_drain_door_once(QuantapRTLogDrainDoor* _Nullable door);

/// Repeating timer on `queue` at `quantap_rt_log_drain_interval_ms`. Skipped
/// under XCTest (`XCTestConfigurationFilePath`). Idempotent on the same queue.
void quantap_rt_log_drain_door_start(QuantapRTLogDrainDoor* _Nullable door, dispatch_queue_t _Nonnull queue);
void quantap_rt_log_drain_door_stop(QuantapRTLogDrainDoor* _Nullable door);

int quantap_rt_log_drain_interval_ms(void);
const char* _Nonnull quantap_rt_log_drain_queue_label(void);

QUANTAP_C_BRIDGE_END
