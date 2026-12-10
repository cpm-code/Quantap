#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

enum { kVUMeterPeakDelayCap = 256 };

typedef struct QuantapVUMeterPeakDelay {
    uint64_t ns[kVUMeterPeakDelayCap];
    float l[kVUMeterPeakDelayCap];
    float r[kVUMeterPeakDelayCap];
    int head;
    int count;
    int held;
    float holdL;
    float holdR;
    int delayArmed;
    uint64_t smoothedDelayNs;
    uint64_t slewStampNs;
} QuantapVUMeterPeakDelay;

void quantap_vu_meter_peak_delay_reset(QuantapVUMeterPeakDelay* delay);

/// Seconds of unread DAC ring, as nanoseconds. 0 when lag or rate is not usable.
uint64_t quantap_vu_meter_peak_delay_ns(int lagFrames, double sampleRate);

/// A DAC-lag jump must not skip the playhead across several peaks in one frame.
uint64_t quantap_vu_meter_peak_delay_slew(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, uint64_t measuredNs);

void quantap_vu_meter_peak_delay_push(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, float l, float r);

/// A latency wobble must not flash silence between due peaks.
void quantap_vu_meter_peak_delay_read(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, uint64_t delayNs, float* l, float* r);

QUANTAP_EXTERN_C_END
