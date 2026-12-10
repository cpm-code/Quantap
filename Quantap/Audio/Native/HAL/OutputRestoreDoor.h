#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Crash-safe System Default restore file; first saved device per selector wins.
int32_t quantap_output_restore_note(const char* path, uint32_t selector, uint32_t saved, uint32_t routed);

void quantap_output_restore_clear(const char* path);

int32_t quantap_output_restore_at_launch(const char* path);

QUANTAP_C_BRIDGE_END
