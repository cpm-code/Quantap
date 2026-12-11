#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

void quantap_output_restore_clear(const char* path);

int32_t quantap_output_restore_at_launch(const char* path);

QUANTAP_C_BRIDGE_END
