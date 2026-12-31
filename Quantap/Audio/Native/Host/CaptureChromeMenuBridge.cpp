#include "CaptureChromeMenuBridge.h"

#include "CaptureChromePresentationBridge.h"
#include "CaptureChromeStatusBridge.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"

#include <cmath>

extern "C" {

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
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    if (stateKind == quantapCaptureStateIdle || stateKind == quantapCaptureStateFailed) {
        presentationCopy(
            buf,
            std::size_t(cap),
            (musicSource != 0 && musicTrackKnown != 0) ? "Track known — Source idle"
                                                       : "Waiting for Music");
        return;
    }
    if (hasWarning != 0) {
        presentationCopy(buf, std::size_t(cap), outputWarning != nullptr ? outputWarning : "");
        return;
    }
    if (musicRateLabel == nullptr || musicRateLabel[0] == '\0' || tapRateLabel == nullptr || tapRateLabel[0] == '\0' || matchCode < 0) {
        presentationCopy(buf, std::size_t(cap), "—");
        return;
    }
    if (matchCode == quantapCaptureMatchEqual) {
        (void)formatInto(std::span<char>(buf, std::size_t(cap)), "Rate match · {}", tapRateLabel);
        return;
    }
    if (matchCode == quantapCaptureMatchSrc) {
        (void)formatInto(
            std::span<char>(buf, std::size_t(cap)),
            "Resampled · Music {} → Source {}",
            musicRateLabel,
            tapRateLabel);
        return;
    }
    presentationCopy(buf, std::size_t(cap), "Mismatch");
}

int32_t quantap_capture_menu_grid(
    int32_t streaming,
    int32_t holdCause,
    int32_t silent,
    int32_t modified24,
    int32_t slidingOn,
    int32_t scrubProving) {
    if (streaming == 0) {
        return quantapCaptureMenuGridIdle;
    }
    switch (holdCause) {
    case quantapCaptureHoldMixHuntWait:
    case quantapCaptureHoldStartHog:
    case quantapCaptureHoldKeepProve:
        return quantapCaptureMenuGridHolding;
    case quantapCaptureHoldWaitExpired:
        return quantapCaptureMenuGridHeld;
    default:
        break;
    }
    if (silent != 0) {
        return quantapCaptureMenuGridSilent;
    }
    if (modified24 != 0) {
        return quantapCaptureMenuGridOffUnitDyadic;
    }
    if (slidingOn != 0 && scrubProving == 0) {
        return quantapCaptureMenuGridBitPerfect;
    }
    return quantapCaptureMenuGridConfirming;
}

int32_t quantap_capture_menu_rate(
    double sampleRate,
    double minRate,
    int32_t noSharedModes,
    int32_t pcmRateOpen,
    int32_t isUnknown,
    int32_t containsRate,
    int32_t listed) {
    if (!std::isfinite(sampleRate) || !(sampleRate >= minRate)) {
        return quantapCaptureMenuRateUnknown;
    }
    if (noSharedModes != 0) {
        return quantapCaptureMenuRateIncapable;
    }
    if (pcmRateOpen != 0) {
        return quantapCaptureMenuRateCapable;
    }
    if (isUnknown != 0) {
        return quantapCaptureMenuRateUnknown;
    }
    if (containsRate != 0) {
        return quantapCaptureMenuRateCapable;
    }
    return listed != 0 ? quantapCaptureMenuRateIncapable : quantapCaptureMenuRateUnknown;
}

int32_t quantap_capture_menu_client(int32_t isInteger, int32_t isIdle, int32_t integerDeclined) {
    if (isInteger != 0) {
        return quantapCaptureMenuClientInteger;
    }
    if (isIdle != 0) {
        return integerDeclined != 0 ? quantapCaptureMenuClientFloat : quantapCaptureMenuClientIdle;
    }
    return quantapCaptureMenuClientFloat;
}

int32_t quantap_capture_trace_waiting_resolve(
    int32_t tapSilent, int32_t musicPlaying, int32_t stateKind) {
    if (tapSilent != 0) {
        return musicPlaying != 0 ? quantapCaptureTraceTapZeros : quantapCaptureTracePaused;
    }
    if (stateKind == quantapCaptureStateRunning || stateKind == quantapCaptureStateSwitching) {
        return quantapCaptureTraceWaitingPCM;
    }
    if (stateKind == quantapCaptureStateFailed) {
        return quantapCaptureTraceSourceFailed;
    }
    return quantapCaptureTraceSourceNotInstalled;
}

} // extern "C"
