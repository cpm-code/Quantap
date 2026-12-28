#include "MixPlaybackBridge.h"

#include "AudioDeadlinePolicy.h"
#include "EgressRateBridge.h"
#include "GridHuntListen.h"
#include "PresentationTable.hpp"

#include <array>
#include <cmath>
#include <initializer_list>
#include <span>

namespace {

constexpr int c(bool v) { return v ? 1 : 0; }

constexpr uint32_t pickFirst(std::initializer_list<uint32_t> ids) {
    for (uint32_t id : ids) {
        if (id != 0) {
            return id;
        }
    }
    return 0;
}

struct EgressReasonRow {
    int32_t code;
    uint8_t staysSilent;
    uint8_t clockOnly;
};

constexpr auto kEgressReason = std::to_array<EgressReasonRow>({
    {quantapEgressReasonPipeReadyOff, 1, 0},
    {quantapEgressReasonPipeReadyOn, 1, 0},
    {quantapEgressReasonVolumeWire, 0, 1},
    {quantapEgressReasonReadyOutput, 1, 0},
    {quantapEgressReasonHuntPlay, 1, 0},
    {quantapEgressReasonColdStart, 1, 0},
});

constexpr auto kLocalDACStopAction = std::to_array<int32_t>({
    quantapLocalDACStopIOKeepHog,
    quantapLocalDACStopIOKeepHog,
    quantapLocalDACStopReleaseAndDispose,
    quantapLocalDACStopReleaseAndDispose,
    quantapLocalDACStopReleaseAndDispose,
});

constexpr auto kMixClockLocalDACFact = std::to_array<int32_t>({
    quantapMixClockLocalDACFactKeep,
    quantapMixClockLocalDACFactLevel,
    quantapMixClockLocalDACFactRestamp,
    quantapMixClockLocalDACFactHold,
});

int egressFlag(int reason, uint8_t EgressReasonRow::* field) {
    if (const EgressReasonRow* row = presentationFindByCode(std::span{kEgressReason}, reason)) {
        return row->*field;
    }
    return 0;
}

} // namespace

extern "C" {

int quantap_mix_switch_playback_action(
    int mayUnmute,
    int packMatches,
    int outputLive,
    int pipeMatches,
    int clockMatches,
    int dacRendering,
    int digitallySilent) {
    if (mayUnmute == 0) return quantapMixSwitchHoldMuted;
    // Hold muted until packed pipe Hz and bit depth match the locked candidate.
    if (packMatches == 0) return quantapMixSwitchHoldMuted;
    if (outputLive == 0 || pipeMatches == 0 || clockMatches == 0) {
        return quantapMixSwitchRestampOutput;
    }
    if (dacRendering != 0 && digitallySilent == 0) return quantapMixSwitchKeepPlaying;
    if (dacRendering != 0) return quantapMixSwitchRestoreLevel;
    return quantapMixSwitchRestampOutput;
}

int quantap_local_dac_stop_action(int reason) {
    if (reason >= 0 && static_cast<std::size_t>(reason) < kLocalDACStopAction.size()) {
        return kLocalDACStopAction[static_cast<std::size_t>(reason)];
    }
    return quantapLocalDACStopReleaseAndDispose;
}

int quantap_mix_clock_local_dac_fact(int action, int skipped) {
    if (skipped != 0) return quantapMixClockLocalDACFactSkip;
    if (action >= 0 && static_cast<std::size_t>(action) < kMixClockLocalDACFact.size()) {
        return kMixClockLocalDACFact[static_cast<std::size_t>(action)];
    }
    return quantapMixClockLocalDACFactHold;
}

int quantap_dsp_endpoint_reconcile_action(
    int sessionOn,
    int storedOn,
    int blocked,
    int userChoseOff,
    int globalOff,
    int hunting,
    int gridPlaying,
    int handingOff) {
    if (blocked != 0) {
        return sessionOn != 0 ? quantapDSPEndpointSessionOffPreserveStore
                              : quantapDSPEndpointKeep;
    }
    if (userChoseOff != 0 || globalOff != 0) return quantapDSPEndpointKeep;
    // Defer DSP upsample restore until grid hunt locks.
    if (hunting != 0) return quantapDSPEndpointKeep;
    if (gridPlaying == 0 && handingOff == 0) return quantapDSPEndpointKeep;
    if (storedOn != 0 && sessionOn == 0) return quantapDSPEndpointRestoreOnFromStore;
    return quantapDSPEndpointKeep;
}

int quantap_egress_clock_stays_silent(int reason) {
    return egressFlag(reason, &EgressReasonRow::staysSilent);
}

int quantap_egress_clock_clock_only(int reason) {
    return egressFlag(reason, &EgressReasonRow::clockOnly);
}

int quantap_local_dac_should_stop_for_device_change(
    uint32_t bound,
    uint32_t want,
    int isLiveOrExclusive) {
    return c(isLiveOrExclusive != 0 && want != 0 && bound != 0 && bound != want);
}

int quantap_local_dac_nominal_lags_pipe(
    int haveValid,
    double have,
    double want) {
    const double minR = quantap_pcm_min_rate();
    if (!(want >= minR) || haveValid == 0 || !(have >= minR)) return 0;
    return quantap_hal_rate_matches(have, want) == 0 ? 1 : 0;
}

int quantap_local_dac_may_reopen_clock_only(int dacIOLive) {
    return dacIOLive == 0 ? 1 : 0;
}

double quantap_local_dac_packed_sample_rate(int dspOn, double dspOutputHz, double sourceHz) {
    if (dspOn != 0 && dspOutputHz >= quantap_pcm_min_rate()) return dspOutputHz;
    return sourceHz;
}

int quantap_local_dac_shows_lane_rate(double laneHz, double deviceHz) {
    const double minR = quantap_pcm_min_rate();
    if (!(laneHz >= minR) || !(deviceHz >= minR)) return 0;
    return c(quantap_hal_rate_matches(laneHz, deviceHz) == 0);
}

int quantap_dac_digitally_silent_with_fade(
    int snapshotSilent,
    int egressAccepting,
    int fadeFramesTotal,
    float fadeTo) {
    int silent = snapshotSilent != 0 ? 1 : 0;
    const int fadingUp = c(fadeFramesTotal > 0 && fadeTo > 0.0005f);
    if (egressAccepting != 0 && fadingUp != 0) silent = 0;
    return silent;
}

int quantap_local_dac_endpoint_volume_should_apply(int haveStored, double stored) {
    return c(haveStored != 0 && std::isfinite(stored));
}

int quantap_local_dac_endpoint_volume_should_write(double clamped, double current) {
    return c(std::fabs(clamped - current) > 0.0005);
}

int quantap_local_dac_endpoint_store_may_touch(int hasUID) {
    return c(hasUID != 0);
}

int quantap_local_dac_endpoint_store_may_set(int hasUID, int patchNonEmpty) {
    return c(hasUID != 0 && patchNonEmpty != 0);
}

void quantap_local_dac_oversample_arm_off_plan(
    double mixHz,
    double* outMixHz,
    int* outAllow) {
    const double minR = quantap_pcm_min_rate();
    if (outMixHz) {
        *outMixHz = mixHz >= minR ? quantap_sanitized_rate(mixHz, minR) : 0.0;
    }
    if (outAllow) *outAllow = 0;
}

void quantap_local_dac_oversample_arm_on_plan(double* outMixHz, int* outAllow) {
    if (outMixHz) *outMixHz = 0.0;
    if (outAllow) *outAllow = 1;
}

int quantap_local_dac_rate_matches_pipe(double have, double want) {
    const double minR = quantap_pcm_min_rate();
    if (!(want >= minR) || !(have >= minR)) return 0;
    return c(quantap_hal_rate_matches(have, want) != 0);
}

int quantap_local_dac_format_matches(
    double aRate,
    int aDepth,
    int aChannels,
    int aFloat,
    double bRate,
    int bDepth,
    int bChannels,
    int bFloat) {
    return c(
        aDepth == bDepth && aChannels == bChannels && (aFloat != 0) == (bFloat != 0) &&
        quantap_hal_rate_matches(aRate, bRate) != 0);
}

int quantap_local_dac_ring_matches_play_format(
    int isLive,
    double ringRate,
    int ringDepth,
    int ringChannels,
    int ringFloat,
    double wantRate,
    int wantDepth,
    int wantChannels,
    int wantFloat) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantRate >= minR) || isLive == 0) return 0;
    return quantap_local_dac_format_matches(
        ringRate, ringDepth, ringChannels, ringFloat, wantRate, wantDepth, wantChannels, wantFloat);
}

int quantap_local_dac_is_rendering_rate(int isLive, double ringHz, double wantHz) {
    return c(isLive != 0 && quantap_local_dac_rate_matches_pipe(ringHz, wantHz) != 0);
}

int quantap_dac_retarget_should_abort(
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int cancelled) {
    return c(cancelled != 0 || jobGeneration != currentGeneration);
}

int quantap_dac_retarget_supersedes(int incomingJob, int runningJob) {
    switch (incomingJob) {
    case quantapDACRetargetJobDeviceList:
        return c(runningJob == quantapDACRetargetJobDeviceList);
    case quantapDACRetargetJobDACPick:
        return 1;
    case quantapDACRetargetJobPipeRetarget:
        return c(runningJob != quantapDACRetargetJobDeviceList);
    default:
        return 0;
    }
}

void quantap_dac_retarget_incoming_plan(
    int incomingJob,
    int* outCancelDeviceList,
    int* outCancelDACRetarget,
    int* outGenerationKind) {
    if (outCancelDeviceList) {
        *outCancelDeviceList = quantap_dac_retarget_supersedes(
            incomingJob, quantapDACRetargetJobDeviceList);
    }
    if (outCancelDACRetarget) {
        *outCancelDACRetarget = c(
            quantap_dac_retarget_supersedes(incomingJob, quantapDACRetargetJobDACPick) != 0 || quantap_dac_retarget_supersedes(
                                                                                                   incomingJob, quantapDACRetargetJobPipeRetarget) != 0);
    }
    if (outGenerationKind) {
        *outGenerationKind = incomingJob == quantapDACRetargetJobDeviceList
                                 ? quantapDACRetargetGenDeviceList
                                 : quantapDACRetargetGenDACRetarget;
    }
}

uint32_t quantap_hal_monitor_resolve_id(
    uint32_t previous,
    int previousListed,
    uint32_t preferredMatch,
    uint32_t fallback,
    int fallbackListed,
    uint32_t firstID) {
    if (previous != 0 && previousListed != 0) return previous;
    if (preferredMatch != 0) return preferredMatch;
    if (fallback != 0 && fallbackListed != 0) return fallback;
    return firstID;
}

int quantap_hal_monitor_contains(uint32_t id, int listed) {
    return c(id != 0 && listed != 0);
}

int quantap_hal_monitor_sort_rank(
    int looksLikeExternalDAC, int profileUnknown, int looksLikeBuiltin) {
    if (looksLikeExternalDAC != 0 && profileUnknown == 0) return 0;
    if (looksLikeBuiltin != 0) return 1;
    if (looksLikeExternalDAC != 0) return 2;
    return 3;
}

uint32_t quantap_hal_monitor_safe_fallback_id(
    uint32_t measuredID, uint32_t builtinID, uint32_t knownID) {
    if (measuredID != 0) return measuredID;
    if (knownID != 0 && knownID != builtinID) return knownID;
    return 0;
}

int quantap_hal_monitor_may_adopt_replacement(uint32_t id, int outputIsUnsafe) {
    return (id != 0 && outputIsUnsafe == 0) ? 1 : 0;
}

uint32_t quantap_hal_loopback_pick_id(
    uint32_t preferredID,
    uint32_t driverID,
    uint32_t firstID) {
    return pickFirst({preferredID, driverID, firstID});
}

uint32_t quantap_hal_alert_output_id(uint32_t builtinID, uint32_t firstID) {
    return pickFirst({builtinID, firstID});
}

uint32_t quantap_hal_music_mix_id(
    uint32_t loopbackID,
    uint32_t builtinID,
    uint32_t hardwareID,
    uint32_t firstID) {
    return pickFirst({loopbackID, builtinID, hardwareID, firstID});
}

int quantap_hal_transport_is_wireless(uint32_t transportType) {
    // CoreAudio kAudioDeviceTransportTypeBluetooth / BluetoothLE / AirPlay.
    switch (transportType) {
    case 0x626C7565u: // 'blue'
    case 0x626C6561u: // 'blea'
    case 0x61697270u: // 'airp'
        return 1;
    default:
        return 0;
    }
}

int quantap_hal_rate_matches(double have, double want) {
    return c(pcmRatesMatch(have, want));
}

int quantap_hal_loopback_sort_rank(int isPreferred, int isDriver) {
    if (isPreferred != 0) return 0;
    if (isDriver != 0) return 1;
    return 2;
}

int quantap_hal_loopback_channels_preferred(int inputChannels, int outputChannels) {
    return c(inputChannels == 2 && outputChannels == 2);
}

int quantap_local_dac_pipe_bit_depth(int bitDepth) {
    return bitDepth == 0 ? 24 : bitDepth;
}

int quantap_local_dac_ring_channels(int channels) {
    return channels < 2 ? 2 : channels;
}

double quantap_software_volume_ramp_seconds(void) { return 0.02; }

double quantap_local_dac_fade_default_seconds(void) { return 0.015; }

double quantap_local_dac_volume_handoff_delay_seconds(void) { return 0.20; }

int quantap_local_dac_pcm_release_max_attempts(void) { return 16; }

double quantap_local_dac_pcm_release_retry_seconds(void) { return 0.05; }

double quantap_local_dac_physical_settle_poll_seconds(void) { return 0.02; }

void quantap_local_dac_dsp_off_gated_rate(
    double wantHz, int dspOn, double mixHz, double* outRate, int* outBlockedOversampled) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantHz >= minR) || dspOn != 0 || isHuntRate(wantHz) != 0) {
        if (outRate) *outRate = wantHz;
        if (outBlockedOversampled) *outBlockedOversampled = 0;
        return;
    }
    const double mix = mixHz >= minR ? quantap_sanitized_rate(mixHz, minR) : 0.0;
    if (outRate) *outRate = (mix >= minR && isHuntRate(mix) != 0) ? mix : wantHz;
    if (outBlockedOversampled) *outBlockedOversampled = 1;
}

void quantap_local_dac_dsp_off_follow_pack_rate(
    double wantHz, double packHz, int dspOn, double* outRate, int* outFollowed) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantHz >= minR) || dspOn != 0 || !(packHz >= minR) || isHuntRate(packHz) == 0 || isHuntRate(wantHz) != 0) {
        if (outRate) *outRate = wantHz;
        if (outFollowed) *outFollowed = 0;
        return;
    }
    if (outRate) *outRate = quantap_sanitized_rate(packHz, minR);
    if (outFollowed) *outFollowed = 1;
}

void quantap_local_dac_dsp_off_refuse_plan(
    int followed, int changes, int blockedOversampled, int* outMayEmit, int* outEmitBlockLine) {
    if (outMayEmit) *outMayEmit = (followed != 0 || changes != 0 || blockedOversampled != 0) ? 1 : 0;
    if (outEmitBlockLine) *outEmitBlockLine = (changes != 0 || blockedOversampled != 0) ? 1 : 0;
}

int quantap_idle_local_dac_arm_should_claim(int usesLocalDAC, int isExclusive, int isLive) {
    return (usesLocalDAC != 0 || isExclusive != 0 || isLive != 0) ? 1 : 0;
}

int quantap_idle_local_dac_arm_may_write_clock(int holdsUnproven) {
    return holdsUnproven == 0 ? 1 : 0;
}

int quantap_dsp_pipe_may_commit_prepare(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn) {
    return c(sessionDSPOn == 0 && jobGeneration == currentGeneration);
}

int quantap_dsp_pipe_may_commit_on(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn) {
    return c(sessionDSPOn != 0 && jobGeneration == currentGeneration);
}

int quantap_dsp_toggle_live_buffer_should_defer_shrink(int streaming, int togglingOff, int willRebuild) {
    return (streaming != 0 && togglingOff != 0 && willRebuild != 0) ? 1 : 0;
}

} // extern "C"
