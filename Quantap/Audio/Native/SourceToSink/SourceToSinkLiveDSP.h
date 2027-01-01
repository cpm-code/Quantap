#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Lock-free live DSP setters that update the running graph without a control-loop rebuild.
void quantap_source_to_sink_set_loudness(uint64_t code);
void quantap_source_to_sink_set_crossfeed(int32_t code);
void quantap_source_to_sink_set_binaural(int32_t code);
void quantap_source_to_sink_set_limit_ceiling(double db);

QUANTAP_C_BRIDGE_END
