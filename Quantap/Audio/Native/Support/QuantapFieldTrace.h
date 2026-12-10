#pragma once

#include "QuantapRTLog.h"

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// IOProc-safe trace producer: enqueues a deferred note, and formatting and file I/O run on the drain queue.
/// Same implementation as `quantap_rt_log_notef`; use for non-TAP diagnostics.
#define QUANTAP_FIELD_TRACE_NOTEF(...) \
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentSettings, __VA_ARGS__)

QUANTAP_EXTERN_C_END
