#pragma once

// DAC output clock writer used by Source->Sink: physical-then-nominal rate, with a one-entry skip cache.

#include "DACAUHALBridge.h"
#include "DACDeadline.h"
#include "USBPhysicalFormatBridge.h"

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Last clock the writer set or found already set; a cheap hit skips the full HAL check.
typedef struct QuantapOutputClockSkipView {
    int hasEntry;
    uint32_t device;
    double rate;
    int bitDepth;
    int matchPipe;
    int hasWantDeviceBits;
    int wantDeviceBits;
    double target;
    int depth;
} QuantapOutputClockSkipView;

int quantap_local_dac_program_set_output_sample_rate(
    uint32_t device,
    double rate,
    int bitDepth,
    int matchPipeDepth,
    int hasWantDeviceBits,
    int wantDeviceBits,
    int isMusicMixDump);

QUANTAP_C_BRIDGE_END
