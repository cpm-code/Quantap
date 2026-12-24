#include "SourceToSinkInternal.hpp"
#include "HTTPIdleRearm.h"
#include "SourceToSinkSettingsLog.hpp"
#include "AudioDeadlinePolicy.h"
#include "DACControl.h"
#include "DACAUHALDoor.h"
#include "DACDeadline.h"
#include "HALPropertyDoor.h"
#include "MixHALDoor.h"
#include "MixHALFlow.h"
#include "MixPlaybackDoor.h"
#include "DSPBlock.h"
#include "PlayPathFacts.h"
#include "SessionExecutionPlayPath.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapPath.h"
#include "QuantapRTLog.h"
#include "PCMRingDoor.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <time.h>
#include "AudioHALProperty.hpp"
#include "ControlLoop.hpp"
#include "PolicyTablesSourceToSink.h"
#include "DACControl.hpp"
#include "MixClockControl.h"
#include "SourceToSinkClockTest.h"
#include <CoreAudio/CoreAudio.h>
#include <cstring>
#include "AudioDeadlineShared.h"

namespace quantap {
namespace sourcesink {

void armStart(QuantapControl* control, const QuantapControlSessionPayload& payload) {
    if (payload.op != quantapControlSessionSettings && payload.op != quantapControlSessionStart) {
        return;
    }
    Slot* slot = claim(control);
    if (slot == nullptr) {
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    if (payload.op == quantapControlSessionStart) {
        slot->cancel.store(0, std::memory_order_release);
        slot->pendingKick = 1;
        int expected0 = 0;
        (void)slot->busy.compare_exchange_strong(expected0, 1, std::memory_order_acq_rel);
    }
}

int postStepEntryOrRunInline(Slot* slot, QuantapControl* control) {
    if (slot == nullptr) {
        return 0;
    }
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (control != nullptr &&
            quantap_control_post_run_detached(control, stepEntry, slot) != 0) {
            return 1;
        }
    }
    (void)stepEntry(slot);
    return 1;
}

int postStop(Slot* slot, int pendingKick) {
    if (slot == nullptr) {
        return 0;
    }
    slot->job = Job::kStop;
    slot->sub = JobSub::kInit;
    slot->playing = 0;
    slot->huntSweeps = 0;
    slot->pendingKick = pendingKick;
    slot->cancel.store(1, std::memory_order_release);
    if (slot->waitToken != 0) {
        quantap_control_cancel_wait(slot->control, slot->waitToken);
        return 1;
    }
    return postStepEntryOrRunInline(slot, slot->control);
}

void markDeviceChangeResumeIfPlaying(Slot* slot) {
    if (slot != nullptr && slot->playing != 0) {
        slot->resumeAfterDeviceChange.store(1, std::memory_order_release);
    }
}

void clearDeviceChangeResumeOnStop(Slot* slot) {
    if (slot != nullptr) {
        slot->resumeAfterDeviceChange.store(0, std::memory_order_release);
    }
}

void noteDeviceChangeStop(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    if (slotUpstreamSource(slot) == UpstreamSource::kFile) {
        if (slot->playing != 0 || isFilePlaybackActive() != 0) {
            slot->resumeAfterDeviceChange.store(1, std::memory_order_release);
        }
        halStopFileOnDeviceChange(slot);
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    if (slot->playing != 0) {
        markDeviceChangeResumeIfPlaying(slot);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play device-change from=%u stop=resume-when-ready",
                                (unsigned)slot->hal.unitDevice);
        (void)postStop(slot);
    }
}

namespace {

void onSessionSettings(Slot* slot, const QuantapControlSessionPayload& payload) {
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        applyStagedDSPSettings(slot);
        halApplyLiveRunCommands(slot);
        return;
    }
    const int usesLocalDAC = quantap_http_idle_rearm_uses_local_dac_now();
    if (usesLocalDAC == 0 && (slot->hal.deadline != nullptr || slot->hal.unit != nullptr)) {
        halTeardownDACOutput(slot, true);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "session-settings release Local DAC (output off)");
    }
    const int bitsChanged = slot->settings.endpointBits != payload.endpointBits;
    // Output device changed mid-play: stop and resume once new path is healthy.
    const bool steady = slot->job == Job::kMonitor || slot->job == Job::kArmed;
    const int remoteMixDump = quantap_http_idle_rearm_remote_renderer_now() != 0 &&
                              slot->hal.mixDevice != 0 && payload.outputDevice == slot->hal.mixDevice;
    const bool needOpenLocalDAC =
        slot->hal.unit == nullptr || slot->hal.deadline == nullptr;
    if (usesLocalDAC != 0 && slot->playing != 0 && steady && slot->pendingMonitor == 0 &&
        payload.outputDevice != 0 && remoteMixDump == 0) {
        if (payload.outputDevice != slot->settings.outputDevice &&
            slot->hal.unitDevice != payload.outputDevice) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "play device-change from=%u to=%u stop=resume-when-ready",
                                    (unsigned)slot->hal.unitDevice,
                                    (unsigned)payload.outputDevice);
            markDeviceChangeResumeIfPlaying(slot);
            slot->settings = payload;
            applyStagedDSPSettings(slot);
            (void)postStop(slot);
            return;
        }
        if (needOpenLocalDAC) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "session-settings reopen Local DAC device=%u",
                                    (unsigned)payload.outputDevice);
            slot->settings = payload;
            applyStagedDSPSettings(slot);
            (void)postStop(slot, 1);
            return;
        }
    }
    const int prevMult = appliedMultiplier(slot);
    slot->settings = payload;
    applyStagedDSPSettings(slot);
    const int multChanged = prevMult != appliedMultiplier(slot);
    const bool needMonitor =
        slot->control != nullptr &&
        !slot->control->isVirtual() &&
        slot->control->loop.mode() == quantap::control::ControlLoop::Mode::kThreaded &&
        slot->busy.load(std::memory_order_acquire) == 0 &&
        slot->job != Job::kMonitor && slot->job != Job::kStart && slot->job != Job::kStop &&
        (slot->hal.tap == 0 || slot->hal.ioArmed == 0);
    if (!needMonitor && slot->pendingMonitor == 0) {
        const int mayFeeder = quantap_source_to_sink_may_configure_dsp_feeder(
            slot->playing, slot->facts.lockedHz);
        const int needs = halDSPNeedsConfigure(slot);
        const int rebuild =
            mayFeeder != 0 && (multChanged != 0 || needs != 0) ? 1 : 0;
        const int skipWhy = rebuild != 0 ? 0 : (mayFeeder == 0 ? 1 : (multChanged == 0 && needs == 0 ? 2 : 3));
        logSourceToSinkSettings(
            "session-settings", slot, payload.multiplier, appliedMultiplier(slot),
            multChanged, bitsChanged, rebuild, skipWhy, slot->dspKernelStaged, needs, mayFeeder);
        if (rebuild != 0) {
            if (halConfigureDSP(slot) == 0 && slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(
                    slot->hal.deadline, 0);
            }
        } else {
            halApplyLiveRunCommands(slot);
        }
        return;
    }
    slot->pendingMonitor = 0;
    slot->job = Job::kMonitor;
    slot->sub = JobSub::kInit;
    slot->playing = 0;
    slot->cancel.store(0, std::memory_order_release);
    (void)postStepEntryOrRunInline(slot, slot->control);
}

} // namespace

void onSession(quantap::control::ControlLoop* loop, const QuantapControlSessionPayload& payload) {
    Slot* slot = findLoop(loop);
    if (slot == nullptr) {
        return;
    }
    if (payload.op == quantapControlSessionSettings) {
        onSessionSettings(slot, payload);
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    if (payload.op == quantapControlSessionStop) {
        clearDeviceChangeResumeOnStop(slot);
        (void)postStop(slot);
        return;
    }
    if (payload.op != quantapControlSessionStart || slot->pendingKick == 0) {
        return;
    }
    quantap_sourcesink_install_system_power_notify();
    if (slot->job == Job::kStart || slot->job == Job::kStop) {
        return;
    }
    slot->settings = payload;
    applyStagedDSPSettings(slot);
    slot->pendingKick = 0;
    slot->busy.store(1, std::memory_order_release);
    slot->job = Job::kStart;
    slot->sub = JobSub::kInit;
    slot->opIndex = 0;
    slot->opSub = OpSub::kEntry;
    slot->playing = 1;
    slot->cancel.store(0, std::memory_order_release);
    if (slot->waitToken != 0) {
        quantap_control_cancel_wait(slot->control, slot->waitToken);
        return;
    }
    (void)postStepEntryOrRunInline(slot, slot->control);
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

constexpr uint64_t kMonitorRetryNs = 500000000ull;
constexpr int kMonitorInstallCap = 8;

namespace {

uint32_t resolveMixDumpDevice(Slot* slot) {
    if (slot->settings.loopbackDevice != 0) {
        char name[128];
        char uid[256];
        name[0] = 0;
        uid[0] = 0;
        const int haveName =
            quantap_mix_hal_copy_device_name(slot->settings.loopbackDevice, name, sizeof(name)) ==
                    noErr
                ? 1
                : 0;
        const int haveUID =
            quantap::hal::copyCFString(
                slot->settings.loopbackDevice, kAudioDevicePropertyDeviceUID, uid, sizeof(uid)) ==
                    noErr
                ? 1
                : 0;
        if (haveName == 0 && haveUID == 0) {
            return slot->settings.loopbackDevice;
        }
        if (quantap_hal_name_is_loopback_driver(name, uid) != 0) {
            return slot->settings.loopbackDevice;
        }
    }
    halRefresh(slot);
    if (slot->hal.mixDevice != 0) {
        char name[128];
        char uid[256];
        name[0] = 0;
        uid[0] = 0;
        const int haveName =
            quantap_mix_hal_copy_device_name(slot->hal.mixDevice, name, sizeof(name)) == noErr ? 1
                                                                                               : 0;
        const int haveUID =
            quantap::hal::copyCFString(
                slot->hal.mixDevice, kAudioDevicePropertyDeviceUID, uid, sizeof(uid)) == noErr
                ? 1
                : 0;
        if (haveName == 0 && haveUID == 0) {
            return slot->hal.mixDevice;
        }
        if (quantap_hal_name_is_loopback_driver(name, uid) != 0) {
            return slot->hal.mixDevice;
        }
    }
    return 0;
}

int fillMixClockRouteDevices(QuantapMixClockRoute& route) {
    return quantap_mix_hal_fill_clock_route_devices(&route);
}

} // namespace

void halKickMusicOutputGraph(Slot* slot, int32_t force) {
    if (slot == nullptr || slot->loop == nullptr) {
        return;
    }
    if (force == 0 && slot->hal.musicGraphKicked != 0) {
        return;
    }
    const uint32_t mix = slot->hal.mixDevice;
    const uint32_t dac = slot->settings.outputDevice;
    if (mix == 0 || dac == 0 || dac == mix) {
        return;
    }
    const int tapMinted = slot->hal.tap != 0 ? 1 : 0;
    if (quantap_mix_dump_may_move_system_default(tapMinted, slot->hal.ioArmed) == 0) {
        return;
    }
    QuantapMixClockRoute route{};
    route.loopback = mix;
    route.localDAC = dac;
    route.outputDevice = mix;
    route.mayMoveDefault = 1;
    route.tapIOStartArmed = slot->hal.ioArmed;
    route.tapBoundOrMinted = tapMinted || slot->hal.ioArmed != 0 ? 1 : 0;
    if (fillMixClockRouteDevices(route) == 0) {
        return;
    }
    slot->loop->mixClock().setRoute(route);
    slot->loop->dac().systemOutput().setRouteFacts(route);
    if (slot->loop->dac().systemOutput().route(dac) != 0 ||
        slot->loop->dac().systemOutput().route(mix) != 0) {
        return;
    }
    halStealDefault(slot);
    halRefresh(slot);
    const int onMix = halDefaultOnMixDump(slot);
    slot->hal.musicGraphKicked = onMix != 0 ? 1 : 0;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play music-kick dac=%u mix=%u defaultOnMix=%d force=%d",
                            (unsigned)dac,
                            (unsigned)mix,
                            onMix,
                            (int)force);
    if (onMix == 0 && halLaunchRoute(slot) == 0) {
        slot->hal.musicGraphKicked = 1;
    }
}

int halLaunchRoute(Slot* slot) {
    if (slot == nullptr || slot->loop == nullptr) {
        return 1;
    }
    const uint32_t mix = resolveMixDumpDevice(slot);
    if (mix == 0) {
        return 1;
    }
    slot->hal.mixDevice = mix;
    const int tapMinted = slot->hal.tap != 0 ? 1 : 0;
    QuantapMixClockRoute route{};
    route.loopback = mix;
    route.localDAC = slot->settings.outputDevice;
    route.outputDevice = mix;
    route.mayMoveDefault = quantap_mix_dump_may_move_system_default(tapMinted, slot->hal.ioArmed);
    route.tapIOStartArmed = slot->hal.ioArmed;
    route.tapBoundOrMinted = tapMinted != 0 || slot->hal.ioArmed != 0 ? 1 : 0;
    if (fillMixClockRouteDevices(route) == 0) {
        return 1;
    }
    if (slot->control != nullptr) {
        quantap_control_mix_clock_set_route(slot->control, &route);
    }
    slot->loop->dac().systemOutput().setRouteFacts(route);
    const int32_t routeStatus = slot->loop->dac().systemOutput().route(mix);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play launch-route mix=%u mayMove=%d status=%d",
                            (unsigned)mix,
                            route.mayMoveDefault,
                            (int)routeStatus);
    if (routeStatus != 0) {
        return 1;
    }
    halStealDefault(slot);
    halRefresh(slot);
    halLogSourceToSinkRoute(slot, "launch");
    return halDefaultOnMixDump(slot) != 0 ? 0 : 1;
}

void monitorStep(Slot* slot) {
    if (slot->job != Job::kMonitor) {
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        slot->job = Job::kIdle;
        slot->pendingMonitor = 0;
        return;
    }
    if (slot->control != nullptr && slot->control->isVirtual()) {
        slot->job = Job::kIdle;
        slot->pendingMonitor = 0;
        return;
    }
#if QUANTAP_TEST_HOOKS
    if (testIsNativeRunner() != 0) {
        slot->job = Job::kIdle;
        slot->pendingMonitor = 0;
        return;
    }
#endif
    halRefresh(slot);
    if (slot->hal.pid <= 0) {
        if (armTimer(slot, kMonitorRetryNs) == 0) {
            slot->job = Job::kIdle;
        }
        return;
    }
    // Launch route before Create binds stream 0.
    if (halLaunchRoute(slot) != 0) {
        halLogSourceToSinkRoute(slot, "wait-route");
        if (armTimer(slot, kMonitorRetryNs) == 0) {
            slot->job = Job::kIdle;
        }
        return;
    }
    halKickMusicOutputGraph(slot);
    // Force a Nominal nudge even when Default was already on the mix dump so Music rebinds its output graph.
    slot->hal.mixKickAfterSteal = 1;
    if (slot->parkHz < quantap_pcm_min_rate()) {
        slot->parkHz = quantap_grid_hunt_order_first_hz();
    }
    // Mix Nominal + mix-clock Set before Create so Music sees hunt Hz before stream-0 binds.
    if (slot->hal.monitorMixParked == 0 || slot->hal.mixHz < quantap_pcm_min_rate() ||
        quantap_hal_rate_matches(slot->hal.mixHz, slot->parkHz) == 0) {
        halEnsureMixPark(slot, slot->hal.mixKickAfterSteal != 0 ? "kick" : "monitor");
    }
    if (slot->hal.tap == 0 && slot->hal.mixDevice != 0) {
        if (halMix(slot, quantapMixPathGridHunt) == 0) {
            if (armTimer(slot, kMonitorRetryNs) == 0) {
                slot->job = Job::kIdle;
            }
            return;
        }
    }
    if (slot->hal.tap == 0 || slot->hal.aggregate == 0) {
        if (halInstall(slot) != 0) {
            slot->tapAttempts += 1;
            if (slot->tapAttempts >= kMonitorInstallCap || armTimer(slot, kMonitorRetryNs) == 0) {
                slot->job = Job::kIdle;
                return;
            }
            return;
        }
        // Refresh immediately so chrome tapInstalled isn't stale after install.
        halRefresh(slot);
        halLogMixStreamProbe(slot);
    }
    slot->playing = 0;
    if (slot->hal.ioArmed == 0 && slot->facts.huntArmed != 0 &&
        slot->parkHz >= quantap_pcm_min_rate()) {
        if (halMix(slot, quantapMixPathGridHunt) == 0) {
            if (armTimer(slot, kMonitorRetryNs) == 0) {
                slot->job = Job::kIdle;
            }
            return;
        }
    }
    if (slot->hal.ioArmed == 0 && halArm(slot) != 0) {
        if (armTimer(slot, kMonitorRetryNs) == 0) {
            slot->job = Job::kIdle;
        }
        return;
    }
    if (slot->hal.ioArmed != 0 && slot->facts.huntArmed != 0 &&
        slot->parkHz >= quantap_pcm_min_rate()) {
        if (halAdoptTapNominal(slot) != 0 && slot->hal.deadline != nullptr) {
            halPrepare(slot);
        }
    }
    slot->tapAttempts = 0;
    slot->job = Job::kArmed;
}

} // namespace sourcesink
} // namespace quantap
