#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `CaptureChrome.StateKind` CaseIterable order.
enum {
    quantapCaptureStateIdle = 0,
    quantapCaptureStateRunning = 1,
    quantapCaptureStateSwitching = 2,
    quantapCaptureStateFailed = 3
};

/// `CaptureChrome.Tone` CaseIterable order.
enum {
    quantapCaptureToneSecondary = 0,
    quantapCaptureToneOrange = 1,
    quantapCaptureToneYellow = 2,
    quantapCaptureToneGreen = 3,
    quantapCaptureToneGray = 4,
    quantapCaptureToneBlue = 5,
    quantapCaptureToneRed = 6
};

/// `CaptureChrome.Match` CaseIterable order. -1 means no match to paint.
enum {
    quantapCaptureMatchNone = -1,
    quantapCaptureMatchEqual = 0,
    quantapCaptureMatchSrc = 1,
    quantapCaptureMatchMismatch = 2
};

void quantap_capture_quality_tail_help(
    int32_t silent,
    int32_t musicPlaying,
    int32_t slidingOff,
    int32_t slidingOn,
    int32_t mayPaintSliding,
    int32_t isInt16,
    int32_t handoff24,
    int32_t floatPCMUnitDyadic,
    char* buf,
    int32_t cap);

void quantap_capture_status_line(
    int32_t stateKind,
    int32_t halPressure,
    int32_t streaming,
    int32_t tapAllowed,
    char* buf,
    int32_t cap);

int32_t quantap_capture_status_tone(
    int32_t forcesYellow,
    int32_t forcesOrange,
    int32_t stateKind,
    int32_t halPressure,
    int32_t streaming,
    int32_t tapAllowed,
    int32_t pipeBitPerfect);

int32_t quantap_capture_rate_match(double musicHz, double tapHz, double minRate);

QUANTAP_C_BRIDGE_END
