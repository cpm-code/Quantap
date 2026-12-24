#include "MixHALInternal.hpp"
#include "HALPropertyDoor.h"
#include <algorithm>
#include <cstring>
#include "HALScopedPropertyListener.hpp"
#include "MixClockControl.h"
#include "SerialQueueSources.hpp"
#include "UnfairLock.hpp"
#include <CoreAudio/AudioHardware.h>
#include <atomic>
#include <memory>
#include <mutex>
#include "QuantapRTLog.h"

namespace mixhal {

double refreshLoopbackClock(QuantapControl* loop, uint32_t loopback) {
    if (loopback == 0) {
        return 0;
    }
    double rate = 0;
    if (quantap_mix_hal_get_nominal_sample_rate(loopback, &rate) != noErr) {
        return 0;
    }
    if (rate < quantap_pcm_min_rate()) {
        return 0;
    }
    if (loop != nullptr) {
        quantap_control_mix_clock_note_loopback_hz(loop, rate);
    }
    return rate;
}

int fillClockRouteDevices(QuantapMixClockRoute& route) {
    uint32_t devs[kMaxDevices];
    uint32_t n = 0;
    if (quantap_mix_hal_copy_device_ids(devs, kMaxDevices, &n) != noErr) {
        route.deviceCount = 0;
        return 0;
    }
    const int cap = std::min(static_cast<int>(n), static_cast<int>(quantapMixClockMaxDevices));
    int wrote = 0;
    for (int i = 0; i < cap; ++i) {
        const uint32_t id = devs[i];
        QuantapMixClockDeviceFacts facts{};
        facts.id = id;
        const int inCh = channels(id, kAudioObjectPropertyScopeInput);
        const int outCh = channels(id, kAudioObjectPropertyScopeOutput);
        if (inCh < 0 || outCh < 0) {
            continue;
        }
        facts.isLoopback = (inCh > 0 && outCh > 0) ? 1 : 0;
        uint32_t transport = 0;
        const int haveTransport = quantap_mix_hal_get_transport_type(id, &transport) == noErr ? 1 : 0;
        facts.isBuiltin =
            haveTransport != 0 && transport == kAudioDeviceTransportTypeBuiltIn ? 1 : 0;
        char name[quantapMixHALNameCap];
        const int haveName = copyName(id, name, quantapMixHALNameCap);
        facts.isWireless = (haveTransport == 0 || haveName == 0) && facts.isLoopback == 0
                               ? 1
                               : quantap_hal_device_is_wireless(name, transport);
        facts.looksLikeExternalDAC =
            (facts.isLoopback == 0 && facts.isWireless == 0 &&
             facts.isBuiltin == 0 &&
             transport == kAudioDeviceTransportTypeUSB)
                ? 1
                : 0;
        facts.outputChannels = outCh;
        double rates[kMaxRates];
        int rateCount = 0;
        collectRates(id, rates, &rateCount);
        const int use = std::min(rateCount, static_cast<int>(quantapMixClockMaxRates));
        facts.rateCount = use;
        for (int r = 0; r < use; ++r) {
            facts.rates[r] = rates[r];
        }
        route.devices[wrote++] = facts;
    }
    route.deviceCount = wrote;
    return 1;
}

void publishRoute(QuantapControl* loop, const QuantapMixHALEngineIds* ids) {
    if (loop == nullptr || ids == nullptr) {
        return;
    }
    QuantapMixClockRoute route{};
    route.loopback = ids->loopback;
    route.outputDevice = ids->outputDevice;
    route.localDAC = ids->localDAC;
    route.tapDevice = ids->tapDevice;
    route.tapProcessID = ids->tapProcessID;
    route.tapASBDHz = ids->tapASBDHz;
    route.processTapCapture = ids->processTapCapture;
    route.outputIsWireless = ids->outputIsWireless;
    route.musicSharesLocalDAC = ids->musicSharesLocalDAC;
    route.mayMoveDefault = quantap_mix_dump_may_move_system_default(
        ids->tapBoundOrMinted, ids->tapIOStartArmed);
    route.tapIOStartArmed = ids->tapIOStartArmed;
    route.tapBoundOrMinted = ids->tapBoundOrMinted;
    if (fillClockRouteDevices(route) == 0) {
        return;
    }
    quantap_control_mix_clock_set_route(loop, &route);
}

uint32_t pickLoopback(uint32_t preferred) {
    uint32_t devs[kMaxDevices];
    uint32_t n = 0;
    if (quantap_mix_hal_copy_device_ids(devs, kMaxDevices, &n) != noErr) {
        if (preferred == 0) {
            return 0;
        }
        const int inCh = channels(preferred, kAudioObjectPropertyScopeInput);
        const int outCh = channels(preferred, kAudioObjectPropertyScopeOutput);
        return (inCh > 0 && outCh > 0) ? preferred : 0;
    }
    uint32_t prefID = 0;
    uint32_t driverID = 0;
    uint32_t firstID = 0;
    if (preferred != 0) {
        const int inCh = channels(preferred, kAudioObjectPropertyScopeInput);
        const int outCh = channels(preferred, kAudioObjectPropertyScopeOutput);
        if (inCh > 0 && outCh > 0) {
            return preferred;
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t id = devs[i];
        const int inCh = channels(id, kAudioObjectPropertyScopeInput);
        const int outCh = channels(id, kAudioObjectPropertyScopeOutput);
        if (inCh <= 0 || outCh <= 0) {
            continue;
        }
        char name[quantapMixHALNameCap];
        if (copyName(id, name, quantapMixHALNameCap) == 0) {
            continue;
        }
        if (quantap_hal_name_excluded_loopback(name, 0) != 0) {
            continue;
        }
        const int driver = quantap_hal_name_is_loopback_driver(name, nullptr);
        const int pref = quantap_hal_loopback_is_preferred(name, nullptr, inCh, outCh);
        if (firstID == 0) {
            firstID = id;
        }
        if (driver != 0 && driverID == 0) {
            driverID = id;
        }
        if (pref != 0 && prefID == 0) {
            prefID = id;
        }
    }
    return quantap_hal_loopback_pick_id(prefID, driverID, firstID);
}

void fillHijack(
    QuantapControl* loop,
    uint32_t loopback,
    const QuantapMixHALEngineIds* ids,
    int mayMove,
    QuantapMixHALHijackResult* out) {
    std::memset(out, 0, sizeof(*out));
    if (loopback == 0) {
        out->kind = quantapMixHALHijackMissing;
        return;
    }
    out->kind = quantapMixHALHijackOk;
    out->loopback = loopback;
    copyName(loopback, out->name, quantapMixHALNameCap);
    out->isLoopbackDriver = quantap_hal_name_is_loopback_driver(out->name, nullptr);
    out->loopbackHz = refreshLoopbackClock(loop, loopback);
    if (mayMove != 0) {
        out->systemOutputIsLoopback = 1;
    } else {
        uint32_t system = 0;
        if (quantap_mix_hal_get_default_device(
                kAudioHardwarePropertyDefaultOutputDevice, &system) == noErr) {
            out->systemOutputIsLoopback = system == loopback ? 1 : 0;
        }
    }
    if (ids != nullptr && loop != nullptr) {
        QuantapMixHALEngineIds next = *ids;
        next.loopback = loopback;
        next.outputDevice = loopback;
        publishRoute(loop, &next);
    }
}

} // namespace mixhal

extern "C" {

int32_t quantap_mix_hal_fill_clock_route_devices(QuantapMixClockRoute* route) {
    if (route == nullptr) {
        return 0;
    }
    return mixhal::fillClockRouteDevices(*route);
}

int32_t quantap_control_mix_hal_hijack_loopback(
    QuantapControl* loop,
    uint32_t preferred,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out) {
    if (out == nullptr) {
        return 1;
    }
    const uint32_t loopback = mixhal::pickLoopback(preferred);
    if (loopback == 0) {
        std::memset(out, 0, sizeof(*out));
        out->kind = quantapMixHALHijackMissing;
        return 1;
    }
    const int minted = ids != nullptr ? ids->tapBoundOrMinted : 0;
    const int armed = ids != nullptr ? ids->tapIOStartArmed : 0;
    const int mayMove = quantap_mix_dump_may_move_system_default(minted, armed);
    if (mayMove != 0) {
        if (loop != nullptr) {
            if (quantap_control_system_output_route(loop, loopback) == 0) {
                std::memset(out, 0, sizeof(*out));
                out->kind = quantapMixHALHijackMissing;
                return 1;
            }
        } else if (quantap_mix_hal_set_default_device(
                       kAudioHardwarePropertyDefaultOutputDevice, loopback) != noErr) {
            std::memset(out, 0, sizeof(*out));
            out->kind = quantapMixHALHijackMissing;
            return 1;
        }
    }
    mixhal::fillHijack(loop, loopback, ids, mayMove, out);
    return 0;
}

int32_t quantap_control_mix_hal_remember_loopback(
    QuantapControl* loop,
    uint32_t device,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out) {
    if (out == nullptr) {
        return 1;
    }
    if (device == 0) {
        std::memset(out, 0, sizeof(*out));
        out->kind = quantapMixHALHijackMissing;
        return 1;
    }
    mixhal::fillHijack(loop, device, ids, 0, out);
    return 0;
}

int32_t quantap_control_mix_hal_adopt_launch_loopback(
    QuantapControl* loop,
    uint32_t preferred,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out) {
    if (out == nullptr) {
        return 1;
    }
    const uint32_t loopback = preferred != 0 ? preferred : mixhal::pickLoopback(0);
    return quantap_control_mix_hal_remember_loopback(loop, loopback, ids, out);
}

int32_t quantap_control_mix_hal_select_loopback(
    QuantapControl* loop,
    uint32_t device,
    const QuantapMixHALEngineIds* ids,
    QuantapMixHALHijackResult* out) {
    if (out == nullptr) {
        return 1;
    }
    std::memset(out, 0, sizeof(*out));
    if (device == 0) {
        out->kind = quantapMixHALHijackMissing;
        return 1;
    }
    const int minted = ids != nullptr ? ids->tapBoundOrMinted : 0;
    const int armed = ids != nullptr ? ids->tapIOStartArmed : 0;
    const int mayRemember = quantap_mix_dump_may_move_system_default(minted, armed);
    if (mayRemember == 0) {
        out->skippedAfterAllow = 1;
        return 0;
    }
    if (loop != nullptr) {
        if (quantap_control_system_output_route(loop, device) == 0) {
            out->kind = quantapMixHALHijackMissing;
            return 1;
        }
    } else if (quantap_mix_hal_set_default_device(
                   kAudioHardwarePropertyDefaultOutputDevice, device) != noErr) {
        out->kind = quantapMixHALHijackMissing;
        return 1;
    }
    mixhal::fillHijack(loop, device, ids, 0, out);
    return 0;
}

} // extern "C"

namespace {

struct MixHALListenerState {
    std::atomic<bool> alive{true};
    quantap::support::UnfairLock lock;
    uint32_t loopback = 0;
    QuantapControl* loop = nullptr;
    QuantapMixHALListenerCallback callback = nullptr;
    void* context = nullptr;
};

struct ActiveListener {
    quantap::support::OwnedSerialQueue queue{"com.quantap.mix-hal-listener"};
    std::mutex listenerMutex;
    quantap::support::UnfairLock lock;
    quantap::hal::HALScopedPropertyListener listener;
    std::shared_ptr<MixHALListenerState> state;
    uint32_t loopback = 0;
};

ActiveListener gActive;

void detachMixListener(MixHALListenerState& state) {
    state.alive.store(false, std::memory_order_release);
    quantap::support::UnfairLockGuard guard(state.lock);
    state.loopback = 0;
    state.loop = nullptr;
    state.callback = nullptr;
    state.context = nullptr;
}

dispatch_queue_t listenerQueue() {
    return gActive.queue.get();
}

AudioObjectPropertyAddress rateAddress() {
    return AudioObjectPropertyAddress{
        kAudioDevicePropertyNominalSampleRate,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
}

void fireOnQueue(MixHALListenerState* rawState, bool useSimulated, double simulatedHz) {
    if (rawState == nullptr || !rawState->alive.load(std::memory_order_acquire)) {
        return;
    }
    uint32_t loopback = 0;
    QuantapControl* loop = nullptr;
    QuantapMixHALListenerCallback callback = nullptr;
    void* context = nullptr;
    {
        quantap::support::UnfairLockGuard guard(rawState->lock);
        if (rawState->alive.load(std::memory_order_relaxed)) {
            loopback = rawState->loopback;
            loop = rawState->loop;
            callback = rawState->callback;
            context = rawState->context;
        }
    }
    if (loopback == 0) {
        return;
    }
    const double hz = useSimulated ? simulatedHz : mixhal::refreshLoopbackClock(loop, loopback);
    if (callback != nullptr) {
        callback(context, hz);
    }
}

void fireMixListener(const std::shared_ptr<MixHALListenerState>& state) {
    fireOnQueue(state.get(), false, 0.0);
}

} // namespace

extern "C" {

int32_t quantap_mix_hal_listener_install(
    uint32_t loopback,
    QuantapControl* loop,
    QuantapMixHALListenerCallback callback,
    void* context) {
    std::lock_guard<std::mutex> listenerGuard(gActive.listenerMutex);
    {
        quantap::support::UnfairLockGuard guard(gActive.lock);
        gActive.state.reset();
        gActive.loopback = 0;
    }
    gActive.listener.reset();
    if (loopback == 0) {
        return 0;
    }
    dispatch_queue_t queue = listenerQueue();
    if (queue == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    auto state = std::make_shared<MixHALListenerState>();
    state->loopback = loopback;
    state->loop = loop;
    state->callback = callback;
    state->context = context;

    const OSStatus status = gActive.listener.install(
        loopback, rateAddress(), queue, state, fireMixListener, detachMixListener);
    if (status != noErr) {
        return status;
    }

    {
        quantap::support::UnfairLockGuard guard(gActive.lock);
        gActive.state = std::move(state);
        gActive.loopback = loopback;
    }
    return 0;
}

void quantap_mix_hal_listener_remove(void) {
    std::lock_guard<std::mutex> listenerGuard(gActive.listenerMutex);
    {
        quantap::support::UnfairLockGuard guard(gActive.lock);
        gActive.state.reset();
        gActive.loopback = 0;
    }
    gActive.listener.reset();
}

#if defined(QUANTAP_TEST_HOOKS)
void quantap_mix_hal_listener_test_fire(double simulatedHz) {
    std::shared_ptr<MixHALListenerState> state;
    {
        quantap::support::UnfairLockGuard guard(gActive.lock);
        state = gActive.state;
    }
    if (!state) {
        return;
    }
    struct FireJob {
        std::shared_ptr<MixHALListenerState> state;
        double hz = 0.0;
    };
    auto job = std::make_unique<FireJob>();
    job->state = std::move(state);
    job->hz = simulatedHz;
    quantap::support::dispatchAsyncOwned<FireJob, [](FireJob* j) {
        fireOnQueue(j->state.get(), true, j->hz);
    }>(listenerQueue(), std::move(job));
    quantap::support::drainSerialQueue(listenerQueue());
}
#endif

} // extern "C"

namespace mixhal {

int32_t applyKeepLayout(uint32_t device, double rate) {
    const double want = rate;
    if (want < quantap_pcm_min_rate()) {
        return 0;
    }
    uint32_t streams[kMaxStreams];
    uint32_t n = 0;
    if (quantap_mix_hal_copy_stream_ids(
            device, kAudioObjectPropertyScopeOutput, streams, kMaxStreams, &n) != noErr) {
        return static_cast<int32_t>(kAudioHardwareUnspecifiedError);
    }
    int32_t fail = 0;
    for (uint32_t i = 0; i < n; ++i) {
        QuantapPhysicalASBD current{};
        if (quantap_usb_get_stream_physical_format(streams[i], &current) != noErr) {
            fail = static_cast<int32_t>(kAudioHardwareUnspecifiedError);
            continue;
        }
        QuantapPhysicalASBD next{};
        quantap_usb_rate_only_physical_format(&current, want, &next);
        if (quantap_usb_physical_clock_matches(&current, &next) != 0) {
            continue;
        }
        const int32_t status = quantap_usb_set_stream_physical_format(streams[i], &next);
        QuantapPhysicalASBD got{};
        if (quantap_usb_get_stream_physical_format(streams[i], &got) == noErr &&
            quantap_usb_physical_read_back_matches(&next, &got) != 0) {
            continue;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                "mix-clock physical read-back status=%d want=%.0f/%u/%u got=%.0f/%u/%u",
                                (int)status, next.sampleRate, (unsigned)next.bitsPerChannel, (unsigned)next.bytesPerFrame,
                                got.sampleRate, (unsigned)got.bitsPerChannel, (unsigned)got.bytesPerFrame);
        fail = status != 0 ? status : static_cast<int32_t>(kAudioHardwareUnspecifiedError);
    }
    return fail;
}

int32_t applyPhysical(uint32_t device, double rate, const QuantapMixHALEngineIds* ids) {
    if (device == 0 || ids == nullptr) {
        return 0;
    }
    const int isDump = quantap_mix_dump_is_device(
        device,
        ids->loopback,
        ids->musicSharesLocalDAC,
        ids->outputDevice,
        ids->tapDevice,
        ids->localDACClock,
        ids->processTapCapture);
    const int write = quantap_mix_dump_hal_write(
        isDump, ids->tapBoundOrMinted, ids->tapIOStartArmed);
    if (write == quantapMixDumpWriteNominalOnly) {
        return 0;
    }
    // Stamp stream sample rate in place without altering channel or bit-depth layout.
    return applyKeepLayout(device, rate);
}

int32_t setNominal(
    QuantapControl* loop,
    uint32_t device,
    double rate,
    int32_t authority,
    const QuantapMixHALEngineIds* ids) {
    if (ids != nullptr && ids->sourceToSinkOwnsMusic != 0) {
        return 0;
    }
    if (device == 0 || ids == nullptr) {
        return 0;
    }
    if (quantap_mix_dump_is_music(
            device,
            ids->loopback,
            ids->musicSharesLocalDAC,
            ids->outputDevice,
            ids->tapDevice) == 0) {
        return 0;
    }
    if (quantap_mix_dump_nominal_may_set(
            1, ids->processTapCapture, authority) == 0) {
        return 0;
    }
    double rates[kMaxRates];
    int count = 0;
    collectRates(device, rates, &count);
    double current = 0;
    const int hasCurrent =
        quantap_mix_hal_get_nominal_sample_rate(device, &current) == noErr ? 1 : 0;
    QuantapMixNominalWritePlan plan{};
    quantap_mix_nominal_write_plan(
        hasCurrent, current, rate, rates, count, &plan);
    if (plan.kind != quantapMixNominalWriteWrite) {
        return 0;
    }
    const int32_t status = quantap_mix_dump_set_nominal_sample_rate(device, plan.target);
    const int32_t physical = applyPhysical(device, plan.target, ids);
    if (device == ids->loopback) {
        (void)refreshLoopbackClock(loop, device);
    }
    if (status != 0) {
        return status;
    }
    return physical;
}

} // namespace mixhal
