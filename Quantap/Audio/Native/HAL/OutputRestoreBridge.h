#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_output_restore_clear(const char* path);
#endif

int32_t quantap_output_restore_at_launch(const char* path);

QUANTAP_C_BRIDGE_END
