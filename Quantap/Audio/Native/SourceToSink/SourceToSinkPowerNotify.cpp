#include "SourceToSinkClockTest.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DACQuitClose.h"
#include "DSPLoudness.h"
#include "PCMFanoutRT.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "QuantapPCMSplice.hpp"
#include "QuantapRTLog.h"
#include "SourceToSinkControl.hpp"
#include "SourceToSinkInternal.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#if !defined(QUANTAP_NATIVE_CPP_TEST)
namespace quantap {
namespace sourcesink {
namespace power {

io_connect_t gPowerRoot = 0;

void systemPowerCallback(void*, io_service_t, natural_t messageType, void* argument) {
    const intptr_t note = (intptr_t)argument;
    if (messageType == kIOMessageCanSystemSleep) {
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemWillSleep) {
        quantap_sourcesink_note_system_power(1);
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemHasPoweredOn) {
        quantap_sourcesink_note_system_power(0);
    }
}

} // namespace power
} // namespace sourcesink
} // namespace quantap
#endif

extern "C" int quantap_sourcesink_power_notify_keep(int rootConnected, int portReady) {
    return (rootConnected != 0 && portReady != 0) ? 1 : 0;
}

extern "C" void quantap_sourcesink_note_system_power(int asleep) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power asleep=%d", asleep != 0 ? 1 : 0);
    quantap::sourcesink::noteSystemPower(quantap::sourcesink::live(), asleep);
}

namespace {
std::atomic<int> gPowerNotifyInstalled{0};
std::mutex gPowerNotifyLock;
#if defined(QUANTAP_NATIVE_CPP_TEST)
int gPowerNotifyAttempts = 0;
int gPowerNotifyForceFail = 0;
#endif
} // namespace

extern "C" void quantap_sourcesink_install_system_power_notify(void) {
    if (gPowerNotifyInstalled.load(std::memory_order_acquire) != 0) {
        return;
    }
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    if (gPowerNotifyInstalled.load(std::memory_order_relaxed) != 0) {
        return;
    }
#if defined(QUANTAP_NATIVE_CPP_TEST)
    gPowerNotifyAttempts += 1;
    if (gPowerNotifyForceFail != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power register-fail");
        return;
    }
    gPowerNotifyInstalled.store(1, std::memory_order_release);
#else
    IONotificationPortRef port = nullptr;
    io_object_t notifier = 0;
    using quantap::sourcesink::power::gPowerRoot;
    using quantap::sourcesink::power::systemPowerCallback;
    gPowerRoot = IORegisterForSystemPower(nullptr, &port, systemPowerCallback, &notifier);
    if (quantap_sourcesink_power_notify_keep(gPowerRoot != 0 ? 1 : 0, port != nullptr ? 1 : 0) == 0) {
        if (notifier != 0) {
            IOObjectRelease(notifier);
        }
        if (port != nullptr) {
            IONotificationPortDestroy(port);
        }
        if (gPowerRoot != 0) {
            IOServiceClose(gPowerRoot);
            gPowerRoot = 0;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power register-fail");
        return;
    }
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(port), kCFRunLoopCommonModes);
    gPowerNotifyInstalled.store(1, std::memory_order_release);
#endif
}

#if defined(QUANTAP_NATIVE_CPP_TEST)
extern "C" void quantap_sourcesink_test_power_notify_reset(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    gPowerNotifyInstalled.store(0, std::memory_order_release);
    gPowerNotifyAttempts = 0;
    gPowerNotifyForceFail = 0;
}

extern "C" void quantap_sourcesink_test_power_notify_force_fail(int fail) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    gPowerNotifyForceFail = fail != 0 ? 1 : 0;
}

extern "C" int quantap_sourcesink_test_power_notify_installed(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    return gPowerNotifyInstalled.load(std::memory_order_acquire);
}

extern "C" int quantap_sourcesink_test_power_notify_attempts(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    return gPowerNotifyAttempts;
}
#endif

namespace quantap {
namespace sourcesink {

namespace {
bool outputFadeEnabled() { return quantap_pcm_splice_fade_remove_get() == 0; }
} // namespace

bool halDoPShouldMute(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr) {
        return false;
    }
    QuantapDACVolumeRequest req{};
    if (quantap_control_dac_copy_last_volume(slot->control, &req) == 0) {
        return false;
    }
    return quantap::dac::dopShouldMute(req, 0, 1);
}

void halOutputFadeOut(Slot* slot, bool waitBriefly) {
    if (slot == nullptr || slot->hal.deadline == nullptr) return;
    if (slot->hal.dopPassthrough != 0) {
        quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.0f);
        return;
    }
    if (!outputFadeEnabled()) {
        quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.0f);
        return;
    }
    const int fadeOutMs = quantap_pcm_output_fade_out_ms_get();
    const int fadeOut = quantap_pcm_output_fade_frames_for_ms(fadeOutMs, halEgressRate(slot));
    if (fadeOut <= 0) {
        quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.0f);
        return;
    }
    quantap_dac_deadline_fade(slot->hal.deadline, 0.0f, fadeOut);
    if (waitBriefly && slot->hal.unitRunning != 0) {
        const int waitMs = std::min(fadeOutMs, quantap::pcm::kOutputFadeMaxMs);
        if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
    }
}

void halOutputRestoreGain(Slot* slot, const char* why) {
    if (slot == nullptr) return;
    if (halMayAcceptEgress(slot) == 0) {
        if (slot->hal.deadline != nullptr) quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
        return;
    }
    if (slot->hal.dopPassthrough != 0) {
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_snap_gain(slot->hal.deadline, halDoPShouldMute(slot) ? 0.0f : 1.0f);
            quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 1);
        }
        if (slot->control != nullptr) {
            QuantapDACControlSnapshot snap{};
            quantap_control_dac_snapshot(slot->control, &snap);
            if (snap.analogOwned != 0) {
                quantap_control_dac_resume(slot->control, 1.0f);
            }
        }
        return;
    }
    auto* deadline = slot->hal.deadline;
    uint64_t loudnessCode = 0;
    {
        std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
        loudnessCode = slot->dspLive.loudnessCode;
    }
    if (deadline != nullptr && slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr &&
        ((loudnessCode >> quantapLoudnessCodeBalanceShift) & quantapLoudnessCodeBalanceMask) != 0) {
        deadline->softBalance.store(0, std::memory_order_release);
    }
    float gain = 0.0f;
    bool muted = false;
    (void)halResolveRestorePlaybackGain(slot, &gain, &muted);
    if (muted || !(gain > 0.0f)) {
        if (deadline != nullptr) {
            quantap_dac_deadline_snap_gain(deadline, 0.0f);
            quantap_dac_deadline_set_egress_accepting(deadline, 1);
        }
        if (slot->control != nullptr) quantap_control_dac_snap_gain(slot->control, 0.0f);
        return;
    }
    const int fadeIn = outputFadeEnabled()
                           ? quantap_pcm_output_fade_frames_for_ms(quantap_pcm_output_fade_in_ms_get(), halEgressRate(slot))
                           : 0;
    if (fadeIn <= 0 || deadline == nullptr) {
        if (deadline != nullptr) {
            quantap_dac_deadline_snap_gain(deadline, gain);
            quantap_dac_deadline_set_egress_accepting(deadline, 1);
        }
        const char* tag = why != nullptr && why[0] != '\0' ? why : "output-restore";
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play gain snap value=%.3f why=%s", gain, tag);
        if (slot->control != nullptr) {
            QuantapDACControlSnapshot snap{};
            quantap_control_dac_snapshot(slot->control, &snap);
            if (snap.analogOwned != 0) {
                quantap_control_dac_resume(slot->control, gain);
            } else {
                quantap_control_dac_snap_gain(slot->control, gain);
            }
        }
        return;
    }
    quantap_dac_deadline_snap_gain(deadline, 0.0f);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_fade(deadline, gain, fadeIn);
    if (slot->control != nullptr) {
        QuantapDACControlSnapshot snap{};
        quantap_control_dac_snapshot(slot->control, &snap);
        if (snap.analogOwned != 0) {
            quantap_control_dac_resume(slot->control, gain);
        } else {
            quantap_control_dac_fade_frames(slot->control, gain, fadeIn);
        }
    }
}

std::mutex& quitCloseMutex() {
    // Heap-allocated so atexit() handlers never lock a destroyed static mutex.
    static auto* const mu = new std::mutex();
    return *mu;
}

extern "C" void quantap_dac_quit_close(void) {
    if (gQuitCloseStarted.exchange(1, std::memory_order_acq_rel) != 0) {
        return;
    }
    std::lock_guard<std::mutex> quitGuard(quitCloseMutex());
    Slot* slot = live();
    QuantapControl* control = slot != nullptr ? slot->control : nullptr;
    if (control != nullptr) {
        quantap_control_stop(control);
    }
    halStopFileFeeder();
    if (slot != nullptr) {
        QuantapDACQuitCloseState state{};
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepMute);
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepStop);
        if (control != nullptr) {
            unbindSlot(control);
        } else {
            halRelease(slot);
        }
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepRestore);
    }
    if (control != nullptr) {
        quantap_control_system_output_restore_now(control);
    }
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral, quantapLogComponentDAC, "play quit-close muted=1 stopped=1 restored=1");
}

} // namespace sourcesink
} // namespace quantap
