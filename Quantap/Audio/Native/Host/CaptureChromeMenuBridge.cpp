#include "CaptureChromeMenuBridge.h"

#include "CaptureChromePresentationBridge.h"
#include "CaptureChromeStatusBridge.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "ReclockState.h"

#include <cmath>

#include "GridHuntListen.h"

extern "C" {

int32_t quantap_capture_rate_origin_resolve(
    double seedHz, int32_t hasSeed, double lockedHz, int32_t historyEnabled, int32_t hasFileSeed) {
    if (!std::isfinite(lockedHz) || quantap_grid_hunt_rate_mask_bit(lockedHz) < 0) {
        return -1;
    }
    if (hasSeed != 0 && std::isfinite(seedHz)) {
        const int seed = quantap_grid_hunt_rate_mask_bit(seedHz);
        if (seed >= 0 && seed == quantap_grid_hunt_rate_mask_bit(lockedHz)) {
            if (hasFileSeed != 0) return quantapCaptureRateOriginFile;
            if (historyEnabled != 0) return quantapCaptureRateOriginDB;
        }
    }
    return quantapCaptureRateOriginDiscovered;
}

int32_t quantap_capture_rate_origin_tone(int32_t code) {
    return code == quantapCaptureRateOriginDiscovered ? quantapCaptureToneGreen
                                                      : quantapCaptureToneBlue;
}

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

void quantap_tap_buffer_caption(
    int32_t holding, double queuedSeconds, double targetSeconds, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    if (holding != 0) {
        (void)formatInto(std::span<char>(buf, std::size_t(cap)), "{:.2f}s buffered", queuedSeconds);
        return;
    }
    (void)formatInto(
        std::span<char>(buf, std::size_t(cap)),
        "{:.2f}s queued · {:.2f}s live",
        queuedSeconds,
        targetSeconds);
}

void quantap_tap_buffer_help(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    presentationCopy(buf, std::size_t(cap), "Audio buffered ahead of playback. Shows queued vs. target buffer depth while live, or pre-roll buffer during setup.");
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

int32_t quantap_capture_menu_grid_tone(int32_t gridCode) {
    switch (gridCode) {
    case quantapCaptureMenuGridHolding:
    case quantapCaptureMenuGridHeld:
        return quantapCaptureToneYellow;
    case quantapCaptureMenuGridOffUnitDyadic:
        return quantapCaptureToneOrange;
    case quantapCaptureMenuGridBitPerfect:
        return quantapCaptureToneGreen;
    default:
        return quantapCaptureToneGray;
    }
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

int32_t quantap_capture_menu_rate_tone(int32_t rateCode) {
    switch (rateCode) {
    case quantapCaptureMenuRateCapable:
        return quantapCaptureToneGreen;
    case quantapCaptureMenuRateIncapable:
        return quantapCaptureToneBlue;
    default:
        return quantapCaptureToneGray;
    }
}

void quantap_capture_menu_rate_label(
    int32_t rateCode, const char* rateLabel, int32_t hasLiveRate, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    const char* label = rateLabel != nullptr ? rateLabel : "";
    if (rateCode == quantapCaptureMenuRateCapable) {
        if (hasLiveRate != 0 && label[0] != '\0') {
            (void)formatInto(std::span<char>(buf, std::size_t(cap)), "Renderer {}", label);
        } else {
            presentationCopy(buf, std::size_t(cap), "Renderer can take this rate");
        }
        return;
    }
    if (rateCode == quantapCaptureMenuRateIncapable) {
        if (hasLiveRate != 0 && label[0] != '\0') {
            (void)formatInto(std::span<char>(buf, std::size_t(cap)), "Renderer has no {}", label);
        } else {
            presentationCopy(buf, std::size_t(cap), "Renderer cannot take this rate");
        }
        return;
    }
    presentationCopy(buf, std::size_t(cap), "Renderer rate unknown");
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

int32_t quantap_capture_menu_client_tone(int32_t clientCode) {
    switch (clientCode) {
    case quantapCaptureMenuClientInteger:
        return quantapCaptureToneGreen;
    case quantapCaptureMenuClientFloat:
        return quantapCaptureToneOrange;
    default:
        return quantapCaptureToneGray;
    }
}

void quantap_capture_menu_client_label(int32_t clientCode, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    const char* text = "DAC client idle";
    if (clientCode == quantapCaptureMenuClientInteger) {
        text = "DAC integer";
    } else if (clientCode == quantapCaptureMenuClientFloat) {
        text = "DAC float";
    }
    presentationCopy(buf, std::size_t(cap), text);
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

int32_t quantap_capture_tap_card_hunt_resolve(
    int32_t streaming, int32_t phase, int32_t holdIsHolding) {
    if (streaming == 0) {
        return -1;
    }
    if (holdIsHolding != 0) {
        return quantapCaptureTapCardHolding;
    }
    if (phase == quantapReclockReclocking) {
        return quantapCaptureTapCardReclocking;
    }
    if (phase == quantapReclockMatching) {
        return quantapCaptureTapCardMatching;
    }
    return -1;
}

} // extern "C"
