#include "CaptureChromePresentationBridge.h"

#include "FixedText.hpp"
#include "PresentationTable.hpp"

#include <cstring>

namespace {

constexpr const char* kHopTitle = "Source Out";
constexpr const char* kGridAlias = "TAP Out";

void paintAliasRule(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char prefix[] =
        " shows the verified 16- or 24-bit integer audio leaving the capture stage.";
    char line[256];
    copyCStr(line, sizeof(line), kHopTitle);
    copyCStr(buf, std::size_t(cap), line);
    const int32_t n = int32_t(std::strlen(buf));
    if (n > 0 && n < cap - 1) {
        copyCStr(buf + n, std::size_t(cap - n), prefix);
    }
}

const char* holdTapCard(int32_t code) {
    switch (code) {
    case quantapCaptureHoldWaitExpired:
        return "Held";
    case quantapCaptureHoldMixHuntWait:
    case quantapCaptureHoldStartHog:
    case quantapCaptureHoldKeepProve:
        return "Waiting for Source";
    default:
        return "";
    }
}

const char* holdQualityHelp(int32_t code) {
    switch (code) {
    case quantapCaptureHoldMixHuntWait:
        return "Local DAC muted while matching the Source sample rate to the track.";
    case quantapCaptureHoldStartHog:
        return "Local DAC muted while the Source clock stabilizes after Start.";
    case quantapCaptureHoldWaitExpired:
        return "Local DAC stayed muted because the Source rate never locked. Restart capture or skip to the next track.";
    case quantapCaptureHoldKeepProve:
        return "Local DAC muted — proving next track still matches the locked Source rate. Wrong "
               "rate never reaches the DAC.";
    default:
        return "";
    }
}

const char* holdMenuBar(int32_t code) {
    switch (code) {
    case quantapCaptureHoldNone:
        return "Grid idle";
    case quantapCaptureHoldMixHuntWait:
        return "Waiting for Source — silent until Source matches the file";
    case quantapCaptureHoldStartHog:
        return "Waiting for Source — Source still settling after Start";
    case quantapCaptureHoldWaitExpired:
        return "Local DAC held — Source never matched; Stop/Start ingest or skip";
    case quantapCaptureHoldKeepProve:
        return "Waiting for Source — proving next track rate before unmute";
    default:
        return "";
    }
}

const char* holdPlayReason(int32_t code) {
    switch (code) {
    case quantapCaptureHoldMixHuntWait:
        return "Local DAC is holding until Source matches the file — wait, then Play.";
    case quantapCaptureHoldStartHog:
        return "Local DAC is paused while the Source clock stabilizes after Start — wait a moment, then Play.";
    case quantapCaptureHoldWaitExpired:
        return "Local DAC stayed muted because the Source rate never locked. Restart capture or skip, then Play.";
    case quantapCaptureHoldKeepProve:
        return "Local DAC is holding while proving the next track still matches — wait, then Play.";
    default:
        return "";
    }
}

const char* menuGridLabel(int32_t code) {
    switch (code) {
    case quantapCaptureMenuGridIdle:
        return "Grid idle";
    case quantapCaptureMenuGridConfirming:
        return "Grid proving";
    case quantapCaptureMenuGridSilent:
        return "Grid silent";
    case quantapCaptureMenuGridOffUnitDyadic:
        return "Not bit-perfect";
    case quantapCaptureMenuGridBitPerfect:
        return "Grid bit-perfect";
    default:
        return "";
    }
}

} // namespace

extern "C" {

void quantap_capture_grid_vote_hop_title(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* title = (code == quantapCaptureGridVoteTapOutAlias) ? kGridAlias : kHopTitle;
    presentationCopy(buf, std::size_t(cap), title);
}

void quantap_capture_grid_vote_hop_alias_rule(char* buf, int32_t cap) { paintAliasRule(buf, cap); }

void quantap_capture_grid_vote_spectrum_source_short_help(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    char line[320];
    copyCStr(line, sizeof(line), kHopTitle);
    copyCStr(buf, std::size_t(cap), line);
    const int32_t n = int32_t(std::strlen(buf));
    if (n <= 0) return;
    copyCStr(buf + n, std::size_t(cap - n), " packed grid (int16/int24), not float Source In. ");
    const int32_t m = int32_t(std::strlen(buf));
    if (m > 0 && m < cap - 1) {
        paintAliasRule(buf + m, cap - m);
    }
}

void quantap_capture_grid_vote_spectrum_source_hop_help(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    quantap_capture_grid_vote_spectrum_source_short_help(buf, cap);
    const int32_t n = int32_t(std::strlen(buf));
    if (n > 0 && n < cap - 1) {
        copyCStr(buf + n, std::size_t(cap - n), " Solid Nyquist. With DSP off this is what goes to the DAC.");
    }
}

int32_t quantap_capture_grid_vote_hop_hover_help(const char* qualityDetail, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return 0;
    char rule[256];
    paintAliasRule(rule, int32_t(sizeof(rule)));
    if (qualityDetail == nullptr || qualityDetail[0] == '\0') {
        presentationCopy(buf, std::size_t(cap), rule);
        return int32_t(std::strlen(buf));
    }
    char line[384];
    copyCStr(line, sizeof(line), rule);
    copyCStr(buf, std::size_t(cap), line);
    const int32_t n = int32_t(std::strlen(buf));
    if (n > 0 && n < cap - 1) {
        copyCStr(buf + n, std::size_t(cap - n), " ");
        const int32_t m = int32_t(std::strlen(buf));
        if (m > 0 && m < cap - 1) {
            copyCStr(buf + m, std::size_t(cap - m), qualityDetail);
        }
    }
    return int32_t(std::strlen(buf));
}

void quantap_capture_hold_tap_card_label(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), holdTapCard(code));
}

void quantap_capture_hold_quality_help(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), holdQualityHelp(code));
}

void quantap_capture_hold_menu_bar_label(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), holdMenuBar(code));
}

void quantap_capture_hold_play_reason(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), holdPlayReason(code));
}

void quantap_capture_rate_origin_badge(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text = "DB";
    if (code == quantapCaptureRateOriginDiscovered)
        text = "Discovered";
    else if (code == quantapCaptureRateOriginFile)
        text = "File";
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_capture_rate_origin_help(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text =
        "Sample rate loaded from your track-rate history and verified bit-perfect.";
    if (code == quantapCaptureRateOriginDiscovered) {
        text = "Sample rate detected automatically by probing supported rates and verified bit-perfect.";
    } else if (code == quantapCaptureRateOriginFile) {
        text = "Sample rate taken from the Music file and verified bit-perfect.";
    }
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_capture_menu_grid_label(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), menuGridLabel(code));
}

void quantap_capture_tap_card_hunt_label(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text = "";
    switch (code) {
    case quantapCaptureTapCardHolding:
        text = "Waiting for Source";
        break;
    case quantapCaptureTapCardReclocking:
        text = "Reclocking";
        break;
    case quantapCaptureTapCardMatching:
        text = "Matching";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_capture_tap_trace_line(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text = "";
    switch (code) {
    case quantapCaptureTracePaused:
        text = "Source paused — play Music";
        break;
    case quantapCaptureTraceTapZeros:
        text = "Source silent (digital zeros) — Music is playing with digital-zero PCM";
        break;
    case quantapCaptureTraceWaitingPCM:
        text = "Waiting for Source PCM…";
        break;
    case quantapCaptureTraceSourceFailed:
        text = "Source failed";
        break;
    case quantapCaptureTraceSourceNotInstalled:
        text = "Source not installed — open Music";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

int32_t quantap_capture_tap_trace_line_failed(
    int32_t code, const char* failedMessage, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return 0;
    if (code != quantapCaptureTraceSourceFailed) {
        quantap_capture_tap_trace_line(code, buf, cap);
        return int32_t(std::strlen(buf));
    }
    const char* trimmed = failedMessage != nullptr ? failedMessage : "";
    while (*trimmed == ' ' || *trimmed == '\t' || *trimmed == '\n' || *trimmed == '\r') ++trimmed;
    std::size_t len = std::strlen(trimmed);
    while (len > 0 && (trimmed[len - 1] == ' ' || trimmed[len - 1] == '\t' || trimmed[len - 1] == '\n' || trimmed[len - 1] == '\r')) --len;
    if (len == 0) {
        presentationCopy(buf, std::size_t(cap), "Source failed");
        return int32_t(std::strlen(buf));
    }
    char line[384];
    copyCStr(line, sizeof(line), "Source failed — ");
    copyCStr(buf, std::size_t(cap), line);
    const int32_t n = int32_t(std::strlen(buf));
    if (n > 0 && n < cap - 1) {
        const std::size_t room = std::size_t(cap - n - 1);
        const std::size_t take = len < room ? len : room;
        std::memcpy(buf + n, trimmed, take);
        buf[std::size_t(n) + take] = '\0';
    }
    return int32_t(std::strlen(buf));
}

void quantap_capture_quality_silent_help(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), "Digital silence — Source floats are 0.");
}

void quantap_capture_quality_music_paused(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    quantap_capture_tap_trace_line(quantapCaptureTracePaused, buf, cap);
}

void quantap_capture_quality_sliding_off_help(char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    presentationCopy(buf, std::size_t(cap), "Samples are not aligned to a clean 16- or 24-bit integer grid (likely resampled or volume-scaled).");
}

} // extern "C"
