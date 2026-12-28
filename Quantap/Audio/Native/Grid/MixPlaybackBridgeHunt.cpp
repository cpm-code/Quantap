#include "MixPlaybackBridge.h"
#include "TextOps.hpp"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "GridHuntListen.h"
#include "PlayPathFacts.h"
#include "PolicyTables.h"
#include "TapDepthBridge.h"

#include <array>
#include <cmath>
#include <ranges>
#include <string_view>

#include "PresentationTable.hpp"

#include <span>
#include "FixedText.hpp"

namespace {

struct PersistRow {
    int32_t code;
    const char* persist;
};

constexpr auto kGridVerdictPersist = std::to_array<PersistRow>({
    {quantapMixClockHuntGridVerdictUnresolved, "none"},
    {quantapMixClockHuntGridVerdictPerfect16, "perfect16"},
    {quantapMixClockHuntGridVerdictPerfect24, "perfect24"},
    {quantapMixClockHuntGridVerdictModified, "modified"},
    {quantapMixClockHuntGridVerdictSilent, "silent"},
    {quantapMixClockHuntGridVerdictDark, "dark"},
});

constexpr auto kLocalDACFactPersist = std::to_array<PersistRow>({
    {quantapMixClockLocalDACFactKeep, "keep"},
    {quantapMixClockLocalDACFactLevel, "level"},
    {quantapMixClockLocalDACFactRestamp, "restamp"},
    {quantapMixClockLocalDACFactHold, "hold"},
    {quantapMixClockLocalDACFactSkip, "skip"},
});

void persistEnum(int32_t code, std::span<const PersistRow> rows, char* out, int cap, const char* fallback) {
    if (out == nullptr || cap <= 0) return;
    const PersistRow* row = presentationFindByCode(rows, code);
    const char* name = row != nullptr && row->persist != nullptr ? row->persist : fallback;
    copyCStr(out, size_t(cap), name);
}

} // namespace

namespace {

constexpr int c(bool value) { return value ? 1 : 0; }

int tapMissVsWant(double measuredHz, double tapNativeHz, double wantS, int behind) {
    const double minR = quantap_pcm_min_rate();
    const auto mismatch = behind ? quantap_tap_hunt_is_behind : quantap_tap_hunt_is_ahead;
    if (mismatch(measuredHz, wantS) != 0) {
        return behind ? quantapMixCadenceMissTapBehind : quantapMixCadenceMissTapAhead;
    }
    if (tapNativeHz >= minR && mismatch(tapNativeHz, wantS) != 0) {
        return behind ? quantapMixCadenceMissTapBehind : quantapMixCadenceMissTapAhead;
    }
    return quantapMixCadenceMissCadenceMismatch;
}

} // namespace

extern "C" {

int quantap_mix_hunt_unmute_action(int liveAction, int heldLocalDAC) {
    if (heldLocalDAC == 0) return liveAction;
    if (liveAction == quantapMixSwitchKeepPlaying) {
        return quantapMixSwitchRestoreLevel;
    }
    return liveAction;
}

namespace {

using quantap::textOps::asciiIcontains;

bool hayHas(const char* hay, std::string_view needle) {
    return hay != nullptr && asciiIcontains(std::string_view(hay), needle);
}

bool hayHasAny(const char* hay, const char* uid, std::span<const char* const> needles) {
    return std::ranges::any_of(needles, [&](std::string_view needle) {
        return hayHas(hay, needle) || (uid != nullptr && asciiIcontains(std::string_view(uid), needle));
    });
}

} // namespace

int quantap_hal_monitor_refresh_action(
    int previousGone, int uidReappeared, int usesLocalDAC, int uidsDiffer, int newUIDPresent) {
    if (previousGone != 0) {
        return uidReappeared != 0 ? quantapHALMonitorRefreshReplug : quantapHALMonitorRefreshUnplug;
    }
    if (usesLocalDAC != 0 && uidsDiffer != 0 && newUIDPresent != 0) {
        return quantapHALMonitorRefreshPreferredAppear;
    }
    return quantapHALMonitorRefreshNone;
}

void quantap_hal_monitor_refresh_plan(
    uint32_t liveID,
    uint32_t selectedAtStartID,
    uint32_t monPickID,
    int liveListed,
    int previousGone,
    int uidReappeared,
    int usesLocalDAC,
    int uidsDiffer,
    int newUIDPresent,
    int previousAndLiveUIDDiffer,
    int previousAndMonPickUIDDiffer,
    uint32_t* outChosenID,
    int* outAction,
    int* outResetVolumePick) {
    const int userMoved = c(liveID != selectedAtStartID && liveListed != 0);
    const uint32_t chosen = userMoved != 0 ? liveID : monPickID;
    if (outChosenID) *outChosenID = chosen;
    if (outAction) {
        *outAction = userMoved != 0
                         ? quantapHALMonitorRefreshNone
                         : quantap_hal_monitor_refresh_action(
                               previousGone, uidReappeared, usesLocalDAC, uidsDiffer, newUIDPresent);
    }
    if (outResetVolumePick) {
        const int uidChanged =
            userMoved != 0 ? previousAndLiveUIDDiffer : previousAndMonPickUIDDiffer;
        *outResetVolumePick = c(chosen != liveID || uidChanged != 0);
    }
}

int quantap_hal_monitor_pick_should_retarget(uint32_t previous, uint32_t picked) {
    return c(picked != 0 && picked != previous);
}

int quantap_hal_name_excluded_loopback(const char* name, int isOwnVirtualDevice) {
    if (isOwnVirtualDevice != 0) return 1;
    static constexpr auto kExclude =
        std::to_array<const char*>({"zoom", "microsoft teams", "teams audio", "hue sync"});
    return c(name != nullptr && hayHasAny(name, nullptr, kExclude));
}

int quantap_hal_name_is_loopback_driver(const char* name, const char* uid) {
    return c(hayHas(name, "blackhole") || hayHas(uid, "blackhole"));
}

int quantap_hal_loopback_is_preferred(
    const char* name, const char* uid, int inputChannels, int outputChannels) {
    if (quantap_hal_name_excluded_loopback(name, 0) != 0 || quantap_hal_name_is_loopback_driver(name, uid) == 0) {
        return 0;
    }
    if (quantap_hal_loopback_channels_preferred(inputChannels, outputChannels) != 0) return 1;
    static constexpr auto kNeedles = std::to_array<const char*>({"2ch", "2 ch", "2-ch"});
    return c(hayHasAny(name, uid, kNeedles));
}

int quantap_hal_device_is_wireless(const char* name, uint32_t transportType) {
    static constexpr auto kNeedles = std::to_array<const char*>({"airpod", "airplay", "bluetooth"});
    return hayHasAny(name, nullptr, kNeedles) != 0 ? 1 : quantap_hal_transport_is_wireless(transportType);
}

int quantap_hal_device_is_display(const char* name, uint32_t transportType) {
    switch (transportType) {
    case 0x68646D69u: // 'hdmi'
    case 0x64707274u: // 'dprt'
        return 1;
    default:
        break;
    }
    static constexpr auto kNeedles = std::to_array<const char*>({"hdmi", "displayport"});
    return hayHasAny(name, nullptr, kNeedles) != 0 ? 1 : 0;
}

int quantap_hal_monitor_output_is_unsafe(const char* name, uint32_t transportType) {
    if (quantap_hal_device_is_builtin(name, transportType) != 0) return 1;
    if (quantap_hal_device_is_wireless(name, transportType) != 0) return 1;
    if (quantap_hal_device_is_display(name, transportType) != 0) return 1;
    return 0;
}

int quantap_hal_monitor_may_pick(const char* name, uint32_t transportType) {
    if (quantap_hal_device_is_wireless(name, transportType) != 0) return 0;
    if (quantap_hal_device_is_display(name, transportType) != 0) return 0;
    return 1;
}

int quantap_hal_device_is_builtin(const char* name, uint32_t transportType) {
    if (transportType == 0x626C746Eu) return 1;
    static constexpr auto kNeedles = std::to_array<const char*>(
        {"macbook", "mac mini", "mac studio", "imac", "built-in"});
    return hayHasAny(name, nullptr, kNeedles) ? 1 : 0;
}

void quantap_tap_shell_wait_plan(
    double* ioTimeoutSeconds,
    uint64_t* ioPollNanoseconds,
    uint64_t* cadencePollNanoseconds,
    int* rateWaitAttempts,
    int* slowLogMilliseconds) {
    if (ioTimeoutSeconds) *ioTimeoutSeconds = 90.0;
    if (ioPollNanoseconds) *ioPollNanoseconds = 250ull * 1000ull * 1000ull;
    if (cadencePollNanoseconds) *cadencePollNanoseconds = 50ull * 1000ull * 1000ull;
    if (rateWaitAttempts) *rateWaitAttempts = 40;
    if (slowLogMilliseconds) *slowLogMilliseconds = 500;
}

uint64_t quantap_mix_cadence_wait_poll_nanoseconds(void) {
    return 50ull * 1000ull * 1000ull;
}

int quantap_mix_cadence_wait_poll(
    int cancelled,
    int generationMatches,
    int huntHoldsUntilLock,
    int cadenceMatches,
    int mixStampTrusted) {
    if (cancelled != 0 || generationMatches == 0) return quantapMixCadenceWaitAbort;
    if (huntHoldsUntilLock != 0) return quantapMixCadenceWaitYieldToHunt;
    if (cadenceMatches != 0 || mixStampTrusted != 0) return quantapMixCadenceWaitComplete;
    return quantapMixCadenceWaitKeepWaiting;
}

int quantap_cancelled_wait_step(int cancelled) {
    return cancelled != 0 ? quantapCancelledWaitStop : quantapCancelledWaitProceed;
}

int quantap_mix_cadence_wait_miss_why(
    double wantHz,
    double mixHz,
    double measuredHz,
    int lost,
    int ioStartArmed,
    double tapNativeHz) {
    const double minR = quantap_pcm_min_rate();
    const double wantS = wantHz >= minR ? quantap_sanitized_rate(wantHz, kPCMMinRate) : 0.0;
    if (ioStartArmed == 0) return quantapMixCadenceMissIONotArmed;
    if (lost != 0) return quantapMixCadenceMissCadenceLost;
    if (measuredHz < minR) return quantapMixCadenceMissCadenceUnset;
    if (wantS < minR) return quantapMixCadenceMissCadenceMismatch;
    if (mixHz < minR || quantap_hal_rate_matches(mixHz, wantS) == 0) {
        return quantapMixCadenceMissMixNotAtWant;
    }
    const int behind = tapMissVsWant(measuredHz, tapNativeHz, wantS, 1);
    if (behind != quantapMixCadenceMissCadenceMismatch) {
        return behind;
    }
    return tapMissVsWant(measuredHz, tapNativeHz, wantS, 0);
}

double quantap_mix_cadence_wait_budget_seconds(double wantHz) {
    const double minR = quantap_pcm_min_rate();
    const double want = wantHz >= minR ? quantap_sanitized_rate(wantHz, minR) : minR;
    const int need = quantap_grid_hunt_lock_confirm_needed(want);
    const double window = quantap_grid_hunt_cadence_window_seconds(want);
    return window * static_cast<double>(need > 0 ? need : 1);
}

int quantap_mix_cadence_wait_max_polls(double wantHz) {
    const double step =
        static_cast<double>(quantap_mix_cadence_wait_poll_nanoseconds()) / 1000000000.0;
    if (!(step > 0.0)) return 1;
    const double budget = quantap_mix_cadence_wait_budget_seconds(wantHz);
    const int polls = static_cast<int>(std::ceil(budget / step));
    return polls > 1 ? polls : 1;
}

int quantap_write_mix_clock_may_refresh_nominal(
    int path,
    int hasPath,
    int tapIOStartArmed,
    int authorityMaySet) {
    if (hasPath == 0) {
        return 1;
    }
    if (path != quantapMixPathDisplayTimer) {
        return 1;
    }
    if (tapIOStartArmed == 0) {
        return 1;
    }
    if (authorityMaySet != 0) {
        return 1;
    }
    return 0;
}

void quantap_mix_clock_hunt_grid_verdict_persist(int32_t code, char* out, int cap) {
    persistEnum(code, std::span{kGridVerdictPersist}, out, cap, "none");
}

int32_t quantap_mix_clock_hunt_grid_verdict_parse(const char* raw) {
    return presentationParse(raw, std::span{kGridVerdictPersist});
}

void quantap_mix_clock_local_dac_fact_persist(int32_t code, char* out, int cap) {
    persistEnum(code, std::span{kLocalDACFactPersist}, out, cap, "hold");
}

int32_t quantap_mix_clock_local_dac_fact_parse(const char* raw) {
    return presentationParse(raw, std::span{kLocalDACFactPersist});
}

double quantap_grid_hunt_rate_hz(int32_t code) {
    if (code < 0 || code >= kPCMHuntRateCount) return 0;
    return kPCMRates[code];
}

int32_t quantap_grid_hunt_rate_from_raw(int64_t raw) {
    if (raw < 0 || raw > 5) return int32_t(-1);
    return int32_t(raw);
}

} // extern "C"
