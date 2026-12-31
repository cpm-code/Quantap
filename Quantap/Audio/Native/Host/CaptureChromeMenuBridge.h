#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `MenuBarStatus.Rate` CaseIterable order.
enum {
    quantapCaptureMenuRateUnknown = 0,
    quantapCaptureMenuRateCapable = 1,
    quantapCaptureMenuRateIncapable = 2
};

/// `MenuBarStatus.Client` CaseIterable order.
enum {
    quantapCaptureMenuClientIdle = 0,
    quantapCaptureMenuClientInteger = 1,
    quantapCaptureMenuClientFloat = 2
};

/// `matchCode` is `CaptureChrome.Match`, or -2 when a format is missing.
void quantap_capture_match_row(
    int32_t stateKind,
    int32_t musicSource,
    int32_t musicTrackKnown,
    int32_t hasWarning,
    const char* outputWarning,
    const char* musicRateLabel,
    const char* tapRateLabel,
    int32_t matchCode,
    char* buf,
    int32_t cap);

int32_t quantap_capture_menu_grid(
    int32_t streaming,
    int32_t holdCause,
    int32_t silent,
    int32_t modified24,
    int32_t slidingOn,
    int32_t scrubProving);

int32_t quantap_capture_menu_rate(
    double sampleRate,
    double minRate,
    int32_t noSharedModes,
    int32_t pcmRateOpen,
    int32_t isUnknown,
    int32_t containsRate,
    int32_t listed);

int32_t quantap_capture_menu_client(int32_t isInteger, int32_t isIdle, int32_t integerDeclined);

int32_t quantap_capture_trace_waiting_resolve(
    int32_t tapSilent, int32_t musicPlaying, int32_t stateKind);

QUANTAP_C_BRIDGE_END
