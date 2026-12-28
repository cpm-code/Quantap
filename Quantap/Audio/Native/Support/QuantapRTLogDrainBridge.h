#pragma once

#include "QuantapRTLog.h"

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Utility-queue RT MPSC drain (pop, health/DSP format, probe dispatch); the host registers chrome callbacks only and never pops on the live drain path.

typedef struct QuantapRTLogDrainBridge QuantapRTLogDrainBridge;

typedef void (*QuantapRTLogDrainHealthFn)(void* _Nullable context, const char* _Nonnull line);
typedef void (*QuantapRTLogDrainDSPFn)(void* _Nullable context, const char* _Nonnull line);
typedef void (*QuantapRTLogDrainProbeFn)(
    void* _Nullable context,
    const QuantapRTLogRecord* _Nonnull record);

QuantapRTLogDrainBridge* _Nonnull quantap_rt_log_drain_bridge_create(void);
void quantap_rt_log_drain_bridge_destroy(QuantapRTLogDrainBridge* _Nullable bridge);

void quantap_rt_log_drain_bridge_set_health(
    QuantapRTLogDrainBridge* _Nullable bridge,
    QuantapRTLogDrainHealthFn _Nullable fn,
    void* _Nullable context);
void quantap_rt_log_drain_bridge_set_dsp(
    QuantapRTLogDrainBridge* _Nullable bridge,
    QuantapRTLogDrainDSPFn _Nullable fn,
    void* _Nullable context);
void quantap_rt_log_drain_bridge_set_probe(
    QuantapRTLogDrainBridge* _Nullable bridge,
    QuantapRTLogDrainProbeFn _Nullable fn,
    void* _Nullable context);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Pop the MPSC queue until empty. Idempotent when already empty.
void quantap_rt_log_drain_bridge_once(QuantapRTLogDrainBridge* _Nullable bridge);
#endif

/// Repeating timer on `queue` at `quantap_rt_log_drain_interval_ms`. Skipped
/// under XCTest (`XCTestConfigurationFilePath`). Idempotent on the same queue.
void quantap_rt_log_drain_bridge_start(QuantapRTLogDrainBridge* _Nullable bridge, dispatch_queue_t _Nonnull queue);
void quantap_rt_log_drain_bridge_stop(QuantapRTLogDrainBridge* _Nullable bridge);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_rt_log_drain_interval_ms(void);
const char* _Nonnull quantap_rt_log_drain_queue_label(void);
#endif

QUANTAP_C_BRIDGE_END
