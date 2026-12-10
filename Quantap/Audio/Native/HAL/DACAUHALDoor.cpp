#include "DACAUHALDoor.h"
#include "AudioDeadlinePolicy.h"
#include "AudioHALAUHAL.hpp"
#include "EgressRateDoor.h"
#include "MixPlaybackDoor.h"
#include <CoreAudio/AudioHardware.h>
#include <AudioUnit/AudioUnit.h>
#include <cmath>
#include <cstring>
#include "DACQuitClose.h"
#include <atomic>
#include <cstdlib>

namespace {

constexpr int kDownstreamPresent = 1;

} // namespace

extern "C" {

int quantap_dac_auhal_volume_mode_switch(
    int wantInteger, int haveInteger, int unitLive, int physicalNeedsRestamp) {
    if (unitLive == 0) return quantapDACAUHALRebuildNone;
    if (wantInteger != haveInteger || physicalNeedsRestamp != 0) {
        return quantapDACAUHALRebuildAdoptInPlace;
    }
    return quantapDACAUHALRebuildNone;
}

int quantap_dac_auhal_client_restart_plan(
    int hasWidth,
    int haveWidth,
    int wantWidth,
    int clockAlreadySet,
    int analogOwned,
    int declined,
    int haveInteger,
    double declineRateHz,
    double currentRateHz,
    int wantInteger,
    int unitLive) {
    const int restamp = quantap_dac_auhal_physical_needs_restamp(
        hasWidth, haveWidth, wantWidth, clockAlreadySet);
    if (quantap_dac_auhal_skips_declined_usb_restart(
            analogOwned, declined, haveInteger, restamp, declineRateHz, currentRateHz) != 0) {
        return quantapDACAUHALClientRestartSkipDeclined;
    }
    if (quantap_dac_auhal_volume_mode_switch(wantInteger, haveInteger, unitLive, restamp) == quantapDACAUHALRebuildAdoptInPlace) {
        return quantapDACAUHALClientRestartAdoptInPlace;
    }
    return quantapDACAUHALClientRestartNone;
}

int quantap_dac_auhal_volume_latch_restarts_client(
    int pipeChanged, int retryAfterDecline) {
    return on(pipeChanged != 0 || retryAfterDecline != 0);
}

int quantap_dac_auhal_volume_latch_plan(
    int haveMatchPipe, int haveDepth, int wantMatchPipe, int wantDepth, int declined) {
    const int changed = on((haveMatchPipe != 0) != (wantMatchPipe != 0) || haveDepth != wantDepth);
    const int restarts = quantap_dac_auhal_volume_latch_restarts_client(changed, declined);
    return (changed != 0 ? quantapDACVolumeLatchPipeChanged : 0) | (restarts != 0 ? quantapDACVolumeLatchRestartsClient : 0);
}

int quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(int rebuildsPipe) {
    return on(rebuildsPipe != 0);
}

int quantap_dac_auhal_skips_clock_write_when_already_set(int already) {
    return on(already != 0);
}

int quantap_dac_auhal_physical_needs_restamp(
    int hasWidth, int haveWidth, int wantWidth, int clockAlreadySet) {
    if (hasWidth == 0) return 0;
    return on(haveWidth != wantWidth || clockAlreadySet == 0);
}

int quantap_dac_auhal_skips_adopt_stop_when_already_rendering(
    int clockMatched, int ringMatches, int clientRateMatched) {
    return on(clockMatched != 0 && ringMatches != 0 && clientRateMatched != 0);
}

int quantap_dac_auhal_adopt_skip_stop_plan(
    int mismatchedBefore, int ringMatches, double clientRate, double clockRate) {
    const int clockMatched =
        quantap_dac_auhal_skips_clock_write_when_already_set(mismatchedBefore == 0 ? 1 : 0);
    const int clientOK =
        (clientRate >= quantap_pcm_min_rate() && quantap_hal_rate_matches(clientRate, clockRate) != 0)
            ? 1
            : 0;
    return quantap_dac_auhal_skips_adopt_stop_when_already_rendering(
        clockMatched, ringMatches, clientOK);
}

int quantap_dac_auhal_skips_play_when_already_rendering(
    int clockMatched, int ringMatches, int clientRateMatched) {
    return quantap_dac_auhal_skips_adopt_stop_when_already_rendering(
        clockMatched, ringMatches, clientRateMatched);
}

int quantap_dac_auhal_accepts_pcm_after_play(int staySilent) {
    return on(staySilent == 0);
}

int quantap_dac_auhal_skips_mute_stop_when_already_stopped(int isLive, int hasUnit) {
    return on(hasUnit != 0 && isLive == 0);
}

int quantap_dac_auhal_may_park_silent_resume(
    int parkedSilentKeepAUHAL, int alreadySettledAtWant) {
    return on(parkedSilentKeepAUHAL != 0 && alreadySettledAtWant != 0);
}

int quantap_dac_auhal_allows_soft_reopen_play(int clientRateMatched) {
    return on(clientRateMatched != 0);
}

int quantap_dac_auhal_settled_play_action(
    int isLive, int clientRateMatched, int phaseIsSettling, int skipMixPendingFinal) {
    if (clientRateMatched != 0) {
        return isLive != 0 ? quantapDACSettledOpenEgressOnly
                           : quantapDACSettledSoftReopen;
    }
    if (phaseIsSettling != 0 || skipMixPendingFinal != 0) {
        return quantapDACSettledStaySilent;
    }
    return quantapDACSettledFullAdopt;
}

int quantap_dac_auhal_restores_wanted_gain_after_start(int staySilent) {
    return on(staySilent == 0);
}

int quantap_dac_auhal_want_integer_client(int usbOwned, int declined) {
    if (usbOwned != 0) return 1;
    return on(declined == 0);
}

int quantap_dac_auhal_skips_declined_usb_restart(
    int analogOwned,
    int declined,
    int haveInteger,
    int physicalNeedsRestamp,
    double declineRateHz,
    double currentRateHz) {
    if (analogOwned == 0 || declined == 0 || haveInteger != 0 || physicalNeedsRestamp != 0) {
        return 0;
    }
    if (liveRate(declineRateHz) && liveRate(currentRateHz) && quantap_hal_rate_matches(declineRateHz, currentRateHz) == 0) {
        return 0;
    }
    return 1;
}

int quantap_dac_auhal_clears_integer_decline(int wasOwned, int nowOwned) {
    return on(wasOwned != nowOwned);
}

int quantap_dac_auhal_clears_integer_decline_on_ready_commit(void) { return 1; }

int quantap_dac_auhal_force_integer_retry(
    int haveInteger,
    int clockMatched,
    int clientRateMatched,
    double currentRateHz,
    int phase,
    double phaseTargetHz) {
    if (haveInteger != 0) return 0;
    if (quantap_dacio_may_restart_auhal(
            phase,
            phaseTargetHz,
            currentRateHz,
            clientRateMatched,
            clockMatched,
            kDownstreamPresent,
            0.0,
            0.0) == 0) {
        return 0;
    }
    if (clockMatched != 0 && clientRateMatched != 0) return 0;
    // haveInteger is false here, so always retry when restart is allowed.
    return 1;
}

int quantap_dac_auhal_integer_retry_plan(
    int declined,
    int haveInteger,
    int clockMatched,
    int clientRateMatched,
    double declineRateHz,
    double currentRateHz,
    int phase,
    double phaseTargetHz,
    double ringRate,
    double wantRate) {
    if (quantap_dac_auhal_clears_integer_decline_on_ready_commit() == 0) return 0;
    if (quantap_dac_auhal_force_integer_retry(
            haveInteger,
            clockMatched,
            clientRateMatched,
            currentRateHz,
            phase,
            phaseTargetHz) == 0) {
        return 0;
    }
    int bits = quantapDACIntegerRetryClearDecline | quantapDACIntegerRetryForceRestart;
    if (liveRate(wantRate) && quantap_hal_rate_matches(ringRate, wantRate) == 0) {
        bits |= quantapDACIntegerRetryAlignRing;
    }
    return bits;
}

int quantap_dac_auhal_records_integer_decline(
    int wantedInteger, int adoptedFloat, int triedIntegerCandidates) {
    return on(
        wantedInteger != 0 && adoptedFloat != 0 && triedIntegerCandidates != 0);
}

int quantap_dac_auhal_writes_clock_after_unit_stopped(int alreadyMatched) {
    return on(alreadyMatched == 0);
}

/// Keeps AUHAL Initialized on live rate-hop so adopt can Set StreamFormat and Start without full reopen.
int quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(
    int isLive, int hasUnit, int clockWrite) {
    return on(isLive != 0 && hasUnit != 0 && clockWrite != 0);
}

int quantap_dac_auhal_soft_ready_stop_plan(
    int wantClock, int alreadyMatched, int isLive, int hasUnit) {
    const int willClockWrite =
        wantClock != 0 && quantap_dac_auhal_writes_clock_after_unit_stopped(alreadyMatched) != 0;
    return quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(
        isLive, hasUnit, willClockWrite ? 1 : 0);
}

int quantap_dac_auhal_runs_initialize_before_start_after_stream_format(void) {
    return 1;
}

int quantap_dac_auhal_reopens_egress_after_adopt_start(int staySilent) {
    return quantap_dac_auhal_accepts_pcm_after_play(staySilent);
}

int quantap_dac_auhal_initialize_succeeded(OSStatus status) {
    return on(status == noErr || status == kAudioUnitErr_Initialized);
}

int quantap_dac_auhal_claim_dac_writes_clock(
    int hasUnit, int isLive, int playWillFollow, int parkedSilentKeepAUHAL) {
    if (playWillFollow != 0) return 0;
    if (parkedSilentKeepAUHAL != 0) return 1;
    if (isLive != 0) return on(hasUnit == 0);
    return 1;
}

int quantap_dac_auhal_claim_dac_stops_unit(int rateChanged, int writesClock) {
    return on(rateChanged != 0 || writesClock != 0);
}

int quantap_dac_auhal_volume_mode_may_restamp_physical(int dacIOLive) {
    return on(dacIOLive == 0);
}

int quantap_dac_volume_mode_resolved(
    int hardwareAvailable,
    int storedHardware,
    int unknown,
    int alreadyUsedUSB) {
    if (hardwareAvailable == 0 || storedHardware == 0) {
        return quantapDACVolumeModeSoftware;
    }
    if (unknown != 0 && alreadyUsedUSB == 0) {
        return quantapDACVolumeModeSoftware;
    }
    return quantapDACVolumeModeHardware;
}

int quantap_dac_volume_mode_is_live(int modeHardware, int hardwareAvailable) {
    return on(modeHardware != 0 && hardwareAvailable != 0);
}

int quantap_dac_volume_handoff(int wasLive, int nowLive) {
    if (wasLive == 0 && nowLive != 0) {
        return quantapDACVolumeHandoffSoftwareToHardware;
    }
    if (wasLive != 0 && nowLive == 0) {
        return quantapDACVolumeHandoffHardwareToSoftware;
    }
    return quantapDACVolumeHandoffNone;
}

int quantap_dac_volume_should_drop_session_pick(
    uint32_t previousID,
    const char* previousUID,
    uint32_t id,
    const char* uid) {
    const char* a = previousUID != nullptr ? previousUID : "";
    const char* b = uid != nullptr ? uid : "";
    if (previousID != id) return 1;
    return on(std::strcmp(a, b) != 0);
}

int quantap_dac_volume_needs_row(int hasUID, int hasStoredRow) {
    return on(hasUID != 0 && hasStoredRow == 0);
}

int quantap_dac_volume_picker(int restoredHardware, int sessionWantsHardware) {
    return sessionWantsHardware != 0 ? quantapDACVolumeModeHardware
                                     : (restoredHardware != 0 ? quantapDACVolumeModeHardware
                                                              : quantapDACVolumeModeSoftware);
}

int quantap_unknown_dac_should_warn(int isUnknown, int hasUID, int uidIgnored) {
    if (isUnknown == 0) return 0;
    if (hasUID == 0) return 1;
    return on(uidIgnored == 0);
}

int quantap_unknown_dac_should_quiet_start(int hasUID, int uidInQuietList) {
    if (hasUID == 0) return 1;
    return on(uidInQuietList == 0);
}

int quantap_unknown_dac_can_dont_warn_again(int hasUID, int uidAcked) {
    return on(hasUID != 0 && uidAcked != 0);
}

int quantap_unknown_dac_should_remember(int hasUID, int dontWarnAgain, int allowed) {
    return on(allowed != 0 && dontWarnAgain != 0 && hasUID != 0);
}

int quantap_dac_volume_profile_allows_auto_select(int isUnknown) {
    return on(isUnknown == 0);
}

int quantap_dac_auhal_output_play(int hasUnit, int sameDevice) {
    if (hasUnit == 0) return quantapDACAUHALRebuildMintNewUnit;
    if (sameDevice != 0) return quantapDACAUHALRebuildAdoptInPlace;
    return quantapDACAUHALRebuildMintNewUnit;
}

int quantap_dac_auhal_loopback_start(int hasUnit) {
    return hasUnit != 0 ? quantapDACAUHALRebuildAdoptInPlace
                        : quantapDACAUHALRebuildMintNewUnit;
}

} // extern "C"

extern "C" {

int quantap_dac_silent_switch_always_resume_accepting(void) { return 1; }

int quantap_dac_silent_switch_settles_device_rate_before_resume(void) { return 1; }

int quantap_dac_adopt_mutes_before_stop(void) { return 1; }

int quantap_dac_adopt_settles_device_rate_before_start(void) { return 1; }

double quantap_dac_adopt_device_rate_settle_seconds(void) { return 1.5; }

int quantap_dac_adopt_restores_playback_after_start(int wasAccepting) {
    return on(wasAccepting != 0);
}

int quantap_dac_adopt_nests_integer_retry_inside_silent_switch(void) { return 1; }

int quantap_dac_adopt_fades_software_gain_on_silent_resume(void) { return 1; }

int quantap_dac_adopt_skips_restamp_when_clock_matched(void) { return 1; }

int quantap_dac_adopt_heals_feature_unit_only_after_clock_write(void) { return 1; }

int quantap_dac_adopt_heals_feature_unit_after_clock_write(int staySilent) {
    return on(
        quantap_dac_adopt_heals_feature_unit_only_after_clock_write() != 0 && staySilent == 0);
}

int quantap_dac_auhal_claim_plan(
    int hasUnit, int isLive, int playWillFollow, int parkedSilentKeepAUHAL, int rateChanged) {
    const int write = quantap_dac_auhal_claim_dac_writes_clock(
        hasUnit, isLive, playWillFollow, parkedSilentKeepAUHAL);
    int bits = 0;
    if (write != 0) bits |= quantapDACClaimWritesClock;
    const int stop = isLive != 0
                         ? quantap_dac_auhal_claim_dac_stops_unit(rateChanged, write)
                         : (hasUnit != 0 && write != 0 ? 1 : 0);
    if (stop != 0) bits |= quantapDACClaimStopsUnit;
    return bits;
}

int quantap_dac_auhal_post_start_plan(int staySilent) {
    int bits = 0;
    if (quantap_dac_auhal_restores_wanted_gain_after_start(staySilent) != 0) {
        bits |= quantapDACPostStartRestoreGain;
    }
    if (quantap_dac_auhal_reopens_egress_after_adopt_start(staySilent) != 0) {
        bits |= quantapDACPostStartReopenEgress;
    }
    return bits;
}

int quantap_dac_auhal_park_silent_resume_plan(
    int parkedSilentKeepAUHAL, int alreadySettledAtWant, int staySilent) {
    if (quantap_dac_auhal_may_park_silent_resume(
            parkedSilentKeepAUHAL, alreadySettledAtWant) == 0) {
        return 0;
    }
    int bits = quantapDACParkResumeDo;
    if (quantap_dac_auhal_accepts_pcm_after_play(staySilent) != 0) {
        bits |= quantapDACParkResumeAcceptPCM;
    }
    return bits;
}

int quantap_dac_auhal_adopt_unit_stop_plan(
    int isLive, int hasUnit, int wantClock, int alreadyMatched) {
    if (quantap_dac_auhal_skips_mute_stop_when_already_stopped(isLive, hasUnit) != 0) {
        return quantapDACAdoptUnitStopSkip;
    }
    if (quantap_dac_auhal_soft_ready_stop_plan(wantClock, alreadyMatched, isLive, hasUnit) != 0) {
        return quantapDACAdoptUnitStopSoftReady;
    }
    return quantapDACAdoptUnitStopFull;
}

int quantap_dac_silent_switch_enter_plan(int alreadySilent, float gain) {
    if (alreadySilent != 0) return 0;
    int bits = quantapDACSilentEnterHold;
    if (quantap_dacio_should_fade_out_before_silent_hold(1, gain) != 0) {
        bits |= quantapDACSilentEnterFadeOut;
    }
    if (quantap_dac_silent_switch_always_resume_accepting() != 0) {
        bits |= quantapDACSilentEnterResumeAccepting;
    }
    return bits;
}

int quantap_dac_silent_switch_resume_gain_plan(int analogOwned, float gain) {
    if (analogOwned != 0) return quantapDACSilentResumeBitPerfect;
    if (!(gain > 0.f)) return quantapDACSilentResumeNone;
    if (quantap_dac_adopt_fades_software_gain_on_silent_resume() != 0) {
        return quantapDACSilentResumeFade;
    }
    return quantapDACSilentResumeSnap;
}
int quantap_dac_mute_teardown_plan(int alreadySilent, float gain) {
    if (alreadySilent != 0) {
        return quantapDACMuteTeardownHold | quantapDACMuteTeardownStop;
    }
    int bits = quantapDACMuteTeardownHold | quantapDACMuteTeardownStop;
    if (quantap_dacio_should_fade_out_before_silent_hold(1, gain) != 0) {
        bits |= quantapDACMuteTeardownFadeOut;
    }
    return bits;
}

} // extern "C"

#if !defined(QUANTAP_TEST_HOOKS)
#include <csignal>
#include <dispatch/dispatch.h>
#endif

namespace {

std::atomic<QuantapDACQuitCloseFn> gQuitClose{quantap_dac_quit_close};
std::atomic<int> gHooksInstalled{0};

#if !defined(QUANTAP_TEST_HOOKS)
void onQuitSignal(void*) {
    quantap_dac_quit_hooks_fire();
    signal(SIGTERM, SIG_DFL);
    raise(SIGTERM);
}
#endif

} // namespace

extern "C" int quantap_dac_quit_close_apply_step(QuantapDACQuitCloseState* state, int step) {
    if (state == nullptr) {
        return 0;
    }
    if (step == quantapDACQuitStepMute) {
        state->muted = 1;
        return 1;
    }
    if (step == quantapDACQuitStepStop) {
        if (state->muted == 0) {
            return 0;
        }
        state->stopped = 1;
        return 1;
    }
    if (step == quantapDACQuitStepRestore) {
        if (state->muted == 0 || state->stopped == 0) {
            return 0;
        }
        state->restored = 1;
        return 1;
    }
    return 0;
}

extern "C" void quantap_dac_quit_hooks_install(QuantapDACQuitCloseFn close) {
    gQuitClose.store(close != nullptr ? close : quantap_dac_quit_close, std::memory_order_release);
#if !defined(QUANTAP_TEST_HOOKS)
    if (gHooksInstalled.exchange(1) != 0) {
        return;
    }
    atexit(quantap_dac_quit_hooks_fire);
    signal(SIGTERM, SIG_IGN);
    dispatch_source_t src = dispatch_source_create(
        DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0,
        dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0));
    if (src == nullptr) {
        return;
    }
    dispatch_source_set_event_handler_f(src, &onQuitSignal);
    dispatch_resume(src);
#endif
}

extern "C" void quantap_dac_quit_hooks_fire(void) {
    QuantapDACQuitCloseFn close = gQuitClose.load(std::memory_order_acquire);
    if (close != nullptr) {
        close();
    }
}
