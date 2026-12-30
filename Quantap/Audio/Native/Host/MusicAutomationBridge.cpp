#include "MusicAutomationBridge.h"
#include "TextOps.hpp"

#include <CoreServices/CoreServices.h>

#include <cctype>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <string>
#include <string_view>

#include "FixedText.hpp"

using quantap::textOps::isAsciiWs;
using quantap::textOps::lower;
using quantap::textOps::trim;

namespace {

constexpr const char* kMusicBundleID = "com.apple.Music";

bool parseLocalePosition(const char* raw, double* out) {
    if (raw == nullptr || out == nullptr) return false;
    const std::string_view trimmed = trim(std::string_view(raw), isAsciiWs);
    if (trimmed.empty()) return false;
    std::string norm;
    norm.reserve(trimmed.size());
    const size_t lastComma = trimmed.rfind(',');
    const size_t lastDot = trimmed.rfind('.');
    if (lastComma != std::string_view::npos && lastDot == std::string_view::npos) {
        // AppleScript formats real numbers with the user's locale decimal separator (e.g., "12,34").
        for (char c : trimmed) {
            if (c == ' ' || c == '\t') continue;
            norm.push_back(c == ',' ? '.' : c);
        }
    } else if (lastComma != std::string_view::npos && lastDot != std::string_view::npos) {
        if (lastComma > lastDot) {
            for (char c : trimmed) {
                if (c == '.' || c == ' ' || c == '\t') continue;
                norm.push_back(c == ',' ? '.' : c);
            }
        } else {
            for (char c : trimmed) {
                if (c == ',' || c == ' ' || c == '\t') continue;
                norm.push_back(c);
            }
        }
    } else {
        norm.assign(trimmed);
    }
    char* end = nullptr;
    const double pos = std::strtod(norm.c_str(), &end);
    if (end != norm.c_str() + norm.size() || !std::isfinite(pos)) return false;
    *out = pos;
    return true;
}

bool isPlayingToken(const char* raw) {
    if (raw == nullptr) {
        return false;
    }
    std::string state = std::string(trim(lower(raw != nullptr ? std::string_view(raw) : std::string_view{}), isAsciiWs));
    if (state.empty()) {
        return false;
    }
    if (state.find("pause") != std::string::npos) {
        return false;
    }
    if (state.find("stop") != std::string::npos) {
        return false;
    }
    if (state == "false" || state == "no" || state == "0") {
        return false;
    }
    if (state == "true" || state == "yes" || state == "1") {
        return true;
    }
    if (state == "playing" || state == "play") {
        return true;
    }
    if (state.find("playing") != std::string::npos) {
        return true;
    }
    if (state.find("fast") != std::string::npos) {
        return true;
    }
    if (state.find("rewind") != std::string::npos) {
        return true;
    }
    return false;
}

} // namespace

int32_t quantap_music_automation_access(int32_t ask_user_if_needed) {
    AEAddressDesc address{};
    const OSStatus created = AECreateDesc(
        typeApplicationBundleID,
        kMusicBundleID,
        std::strlen(kMusicBundleID),
        &address);
    if (created != noErr) {
        return quantapMusicAutomationQueryFailed;
    }
    const OSStatus status = AEDeterminePermissionToAutomateTarget(
        &address,
        AEEventClass(typeWildCard),
        AEEventID(typeWildCard),
        ask_user_if_needed != 0);
    AEDisposeDesc(&address);
    switch (status) {
    case noErr:
        return quantapMusicAutomationGranted;
    case OSStatus(errAEEventNotPermitted):
        return quantapMusicAutomationDenied;
    case OSStatus(errAEEventWouldRequireUserConsent):
        return quantapMusicAutomationNeedsPrompt;
    default:
        return quantapMusicAutomationQueryFailed;
    }
}

int32_t quantap_music_automation_restart_if_past(
    int32_t automation,
    double already_at_zero_seconds) {
    if (automation != quantapMusicAutomationGranted) {
        return 0;
    }
    const double cap = (std::isfinite(already_at_zero_seconds) && already_at_zero_seconds >= 0.0)
                           ? already_at_zero_seconds
                           : 0.25;
    char source[1024] = {};
    (void)formatInto(
        source,
        "tell application \"Music\"\n"
        "  set needScrub to true\n"
        "  try\n"
        "    set pos to player position\n"
        "    if pos >= 0 and pos <= {} and player state is playing then\n"
        "      set needScrub to false\n"
        "    end if\n"
        "  end try\n"
        "  if not needScrub then\n"
        "    return \"atZero\"\n"
        "  end if\n"
        "  try\n"
        "    set player position to 0\n"
        "    if player state is not playing then\n"
        "      play\n"
        "    end if\n"
        "    return \"liveScrubbed\"\n"
        "  on error\n"
        "    return \"fail\"\n"
        "  end try\n"
        "end tell\n",
        cap);
    char value[32] = {};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(source, value, sizeof(value));
    if (ran.ok == 0) {
        return 0;
    }
    if (std::strcmp(value, "atZero") == 0) {
        return 1;
    }
    if (std::strcmp(value, "scrubbed") == 0) {
        return 2;
    }
    if (std::strcmp(value, "liveScrubbed") == 0) {
        return 3;
    }
    return 0;
}

int32_t quantap_music_automation_play_after_restart(int32_t automation) {
    if (automation != quantapMusicAutomationGranted) {
        return 0;
    }
    constexpr const char* kSource =
        "tell application \"Music\"\n"
        "  try\n"
        "    play\n"
        "    if player state is playing then\n"
        "      return \"playing\"\n"
        "    end if\n"
        "    play\n"
        "    if player state is playing then\n"
        "      return \"playing\"\n"
        "    end if\n"
        "    return \"notPlaying\"\n"
        "  on error\n"
        "    return \"fail\"\n"
        "  end try\n"
        "end tell\n";
    char value[32] = {};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(kSource, value, sizeof(value));
    if (ran.ok == 0) {
        return 0;
    }
    return std::strcmp(value, "playing") == 0 ? 1 : 0;
}

void quantap_music_automation_probe(
    int32_t automation,
    QuantapMusicAutomationProbe* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapMusicAutomationProbe{};
    if (automation != quantapMusicAutomationGranted) {
        out->availableFlag = 0;
        out->isPlayingFlag = 0;
        out->hasPosition = 0;
        out->positionSecondsValue = 0;
        const char* reason = automation == quantapMusicAutomationDenied        ? "denied"
                             : automation == quantapMusicAutomationNeedsPrompt ? "needsPrompt"
                                                                               : "queryFailed";
        copyCStr(out->reasonBuf, reason);
        return;
    }
    constexpr const char* kSource =
        "tell application \"Music\"\n"
        "  try\n"
        "    set pos to player position\n"
        "    set st to player state as string\n"
        "    return (pos as string) & \"|\" & st\n"
        "  on error\n"
        "    return \"unavailable\"\n"
        "  end try\n"
        "end tell\n";
    char value[256] = {};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(kSource, value, sizeof(value));
    // Automation granted: soft read failure → treat as not-at-zero (still scrub).
    if (ran.ok == 0 || value[0] == '\0' || std::strcmp(value, "unavailable") == 0) {
        out->availableFlag = 1;
        out->isPlayingFlag = 1;
        out->hasPosition = 0;
        out->positionSecondsValue = 0;
        out->reasonBuf[0] = '\0';
        return;
    }
    char* pipe = std::strchr(value, '|');
    const char* stateRaw = "";
    if (pipe != nullptr) {
        *pipe = '\0';
        stateRaw = pipe + 1;
    }
    double pos = 0.0;
    const bool parsedPos = parseLocalePosition(value, &pos);
    out->availableFlag = 1;
    out->isPlayingFlag = isPlayingToken(stateRaw) ? 1 : 0;
    out->reasonBuf[0] = '\0';
    if (parsedPos) {
        out->hasPosition = 1;
        out->positionSecondsValue = pos;
    } else {
        out->hasPosition = 0;
        out->positionSecondsValue = 0;
    }
}

namespace {

bool parseBoolToken(std::string_view token, int32_t* out) {
    const std::string normalized = std::string(trim(lower(token), isAsciiWs));
    if (normalized == "true" || normalized == "1") {
        *out = 1;
        return true;
    }
    if (normalized == "false" || normalized == "0") {
        *out = 0;
        return true;
    }
    return false;
}

bool parseVolumeToken(const char* begin, const char* endExpected, int32_t* out) {
    char* end = nullptr;
    const long vol = std::strtol(begin, &end, 10);
    if (end == begin || end != endExpected || vol < 0 || vol > 100) {
        return false;
    }
    *out = static_cast<int32_t>(vol);
    return true;
}

void parseVolumeScript(
    const char* raw,
    int32_t target_volume,
    int32_t* outcome_out,
    int32_t* volume_out,
    int32_t* did_write_out,
    int32_t* before_volume_out,
    int32_t* was_muted_out) {
    if (outcome_out == nullptr || volume_out == nullptr || did_write_out == nullptr) {
        return;
    }
    *outcome_out = quantapMusicVolumeOutcomeScriptFailed;
    *volume_out = -1;
    *did_write_out = 0;
    if (before_volume_out != nullptr) {
        *before_volume_out = -1;
    }
    if (was_muted_out != nullptr) {
        *was_muted_out = -1;
    }
    if (raw == nullptr || raw[0] == '\0') {
        return;
    }
    while (*raw && std::isspace(static_cast<unsigned char>(*raw))) {
        ++raw;
    }
    if (raw[0] == '\0' || std::strncmp(raw, "fail", 4) == 0 || std::strncmp(raw, "airplay", 7) == 0) {
        return;
    }
    const char* pipe = std::strchr(raw, '|');
    if (pipe == nullptr) {
        return;
    }
    const std::string tag(raw, pipe);
    const char* afterStart = pipe + 1;
    const char* pipe2 = std::strchr(afterStart, '|');
    if (tag == "already") {
        int32_t vol = -1;
        if (pipe2 != nullptr || !parseVolumeToken(afterStart, afterStart + std::strlen(afterStart), &vol)) {
            return;
        }
        *volume_out = vol;
        *did_write_out = 0;
        if (before_volume_out != nullptr) {
            *before_volume_out = vol;
        }
        if (was_muted_out != nullptr) {
            *was_muted_out = 0;
        }
        *outcome_out = (vol == target_volume)
                           ? quantapMusicVolumeOutcomeAlreadyMax
                           : quantapMusicVolumeOutcomeSetUnconfirmed;
        return;
    }
    if (tag == "set") {
        int32_t afterVol = -1;
        if (pipe2 == nullptr) {
            if (!parseVolumeToken(afterStart, afterStart + std::strlen(afterStart), &afterVol)) {
                return;
            }
        } else {
            if (!parseVolumeToken(afterStart, pipe2, &afterVol)) {
                return;
            }
            const char* beforeStart = pipe2 + 1;
            const char* pipe3 = std::strchr(beforeStart, '|');
            if (pipe3 == nullptr) {
                return;
            }
            int32_t beforeVol = -1;
            int32_t wasMuted = -1;
            if (!parseVolumeToken(beforeStart, pipe3, &beforeVol) ||
                !parseBoolToken(std::string_view(pipe3 + 1), &wasMuted)) {
                return;
            }
            if (before_volume_out != nullptr) {
                *before_volume_out = beforeVol;
            }
            if (was_muted_out != nullptr) {
                *was_muted_out = wasMuted;
            }
        }
        *volume_out = afterVol;
        *did_write_out = 1;
        *outcome_out = (afterVol == target_volume)
                           ? quantapMusicVolumeOutcomeSetConfirmed
                           : quantapMusicVolumeOutcomeSetUnconfirmed;
        return;
    }
}

} // namespace

void quantap_music_automation_parse_volume_script(
    const char* raw,
    int32_t target_volume,
    int32_t* outcome_out,
    int32_t* volume_out,
    int32_t* did_write_out) {
    parseVolumeScript(raw, target_volume, outcome_out, volume_out, did_write_out, nullptr, nullptr);
}

void quantap_music_automation_force_volume(
    int32_t automation,
    int32_t target_volume,
    int32_t* outcome_out,
    int32_t* volume_out,
    int32_t* did_write_out,
    int32_t* before_volume_out,
    int32_t* was_muted_out) {
    if (outcome_out == nullptr || volume_out == nullptr || did_write_out == nullptr) {
        return;
    }
    *outcome_out = quantapMusicVolumeOutcomeScriptFailed;
    *volume_out = -1;
    *did_write_out = 0;
    if (before_volume_out != nullptr) {
        *before_volume_out = -1;
    }
    if (was_muted_out != nullptr) {
        *was_muted_out = -1;
    }
    if (automation != quantapMusicAutomationGranted) {
        *outcome_out = quantapMusicVolumeOutcomeAutomationDenied;
        return;
    }
    char source[896];
    (void)formatInto(
        source,
        "tell application \"Music\"\n"
        "  try\n"
        "    set apList to (AirPlay devices whose selected is true)\n"
        "    repeat with d in apList\n"
        "      if (kind of d as string) is not \"computer\" then\n"
        "        return \"airplay\"\n"
        "      end if\n"
        "    end repeat\n"
        "    set wasMuted to mute\n"
        "    set cur to sound volume\n"
        "    if wasMuted is false and cur is {} then\n"
        "      return \"already|\" & (cur as string)\n"
        "    end if\n"
        "    if wasMuted is true then\n"
        "      set mute to false\n"
        "    end if\n"
        "    set sound volume to {}\n"
        "    set afterVol to sound volume\n"
        "    return \"set|\" & (afterVol as string) & \"|\" & (cur as string) & \"|\" & (wasMuted as string)\n"
        "  on error\n"
        "    return \"fail\"\n"
        "  end try\n"
        "end tell\n",
        target_volume,
        target_volume);
    char value[64] = {};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(source, value, sizeof(value));
    if (ran.ok == 0) {
        *outcome_out = quantapMusicVolumeOutcomeScriptFailed;
        return;
    }
    parseVolumeScript(
        value, target_volume, outcome_out, volume_out, did_write_out, before_volume_out, was_muted_out);
}

void quantap_music_automation_parse_controls_script(
    const char* raw,
    int32_t* volume_out,
    int32_t* eq_enabled_out) {
    if (volume_out == nullptr || eq_enabled_out == nullptr) {
        return;
    }
    *volume_out = -1;
    *eq_enabled_out = -1;
    if (raw == nullptr) {
        return;
    }
    while (*raw == ' ' || *raw == '\t' || *raw == '\n' || *raw == '\r') {
        ++raw;
    }
    if (raw[0] == '\0' || std::strncmp(raw, "fail", 4) == 0) {
        return;
    }
    const char* pipe = std::strchr(raw, '|');
    if (pipe == nullptr) {
        return;
    }
    char* end = nullptr;
    const long vol = std::strtol(raw, &end, 10);
    if (end > raw && end == pipe && vol >= 0 && vol <= 100) {
        *volume_out = static_cast<int32_t>(vol);
    }
    const std::string eq = std::string(trim(lower(std::string_view(pipe + 1)), isAsciiWs));
    if (eq == "true" || eq == "1") {
        *eq_enabled_out = 1;
    } else if (eq == "false" || eq == "0") {
        *eq_enabled_out = 0;
    }
}

void quantap_music_automation_read_controls(
    int32_t automation,
    int32_t* volume_out,
    int32_t* eq_enabled_out) {
    if (volume_out == nullptr || eq_enabled_out == nullptr) {
        return;
    }
    *volume_out = -1;
    *eq_enabled_out = -1;
    if (automation != quantapMusicAutomationGranted) {
        return;
    }
    constexpr const char* kSource =
        "tell application \"Music\"\n"
        "  try\n"
        "    set v to sound volume\n"
        "    set eqOn to EQ enabled\n"
        "    return (v as string) & \"|\" & (eqOn as string)\n"
        "  on error\n"
        "    return \"fail\"\n"
        "  end try\n"
        "end tell\n";
    char value[64] = {};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(kSource, value, sizeof(value));
    if (ran.ok == 0) {
        return;
    }
    quantap_music_automation_parse_controls_script(value, volume_out, eq_enabled_out);
}

int quantap_music_automation_lifecycle_action(int event, int musicAlreadyLive) {
    switch (event) {
    case quantapMusicAutomationEventSessionStart:
    case quantapMusicAutomationEventMixRateSwitch:
    case quantapMusicAutomationEventBecomeActive:
    case quantapMusicAutomationEventMusicLaunch:
        return quantapMusicAutomationActionSkip;
    case quantapMusicAutomationEventMusicQuit:
        return musicAlreadyLive != 0 ? quantapMusicAutomationActionSkip
                                     : quantapMusicAutomationActionDropTap;
    default:
        return quantapMusicAutomationActionSkip;
    }
}

int quantap_music_volume_force_gate(int permitsTell, int automation) {
    if (permitsTell == 0) {
        return quantapMusicVolumeForceSkipAllowOnce;
    }
    if (automation != quantapMusicAutomationGranted) {
        return quantapMusicVolumeForceSkipAutomation;
    }
    return quantapMusicVolumeForceForce;
}

int quantap_music_volume_force_route_safe(
    int tapInstalled,
    int ioArmed,
    int musicPIDLive,
    int mixDumpIsLoopback,
    int defaultOnMixDump) {
    return (tapInstalled != 0 && ioArmed != 0 && musicPIDLive != 0 &&
            mixDumpIsLoopback != 0 && defaultOnMixDump != 0)
               ? 1
               : 0;
}
