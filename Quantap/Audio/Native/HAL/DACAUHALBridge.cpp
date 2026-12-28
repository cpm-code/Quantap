#include "DACAUHALBridge.h"
#include "AudioDeadlinePolicy.h"
#include "AudioHALAUHAL.hpp"
#include "EgressRateBridge.h"
#include "MixPlaybackBridge.h"
#include <CoreAudio/AudioHardware.h>
#include <AudioUnit/AudioUnit.h>
#include <cmath>
#include <cstring>
#include "DACQuitClose.h"
#include <atomic>
#include <cstdlib>

extern "C" {

int quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(int rebuildsPipe) {
    return on(rebuildsPipe != 0);
}

int quantap_dac_auhal_want_integer_client(int usbOwned, int declined) {
    if (usbOwned != 0) return 1;
    return on(declined == 0);
}

int quantap_dac_auhal_initialize_succeeded(OSStatus status) {
    return on(status == noErr || status == kAudioUnitErr_Initialized);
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

int quantap_dac_silent_switch_enter_plan(int alreadySilent, float gain) {
    if (alreadySilent != 0) return 0;
    int bits = quantapDACSilentEnterHold | quantapDACSilentEnterResumeAccepting;
    if (quantap_dacio_should_fade_out_before_silent_hold(1, gain) != 0) {
        bits |= quantapDACSilentEnterFadeOut;
    }
    return bits;
}

int quantap_dac_silent_switch_resume_gain_plan(int analogOwned, float gain) {
    if (analogOwned != 0) return quantapDACSilentResumeBitPerfect;
    if (!(gain > 0.f)) return quantapDACSilentResumeNone;
    return quantapDACSilentResumeFade;
}

} // extern "C"

#if !defined(QUANTAP_TEST_HOOKS)
#include <csignal>
#include <dispatch/dispatch.h>
#endif

namespace {

std::atomic<QuantapDACQuitCloseFn> gQuitClose{quantap_dac_quit_close};

#if !defined(QUANTAP_TEST_HOOKS)
std::atomic<int> gHooksInstalled{0};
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
