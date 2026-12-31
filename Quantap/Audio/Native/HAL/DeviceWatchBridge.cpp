#include "DeviceWatchBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "HALScopedPropertyListener.hpp"
#include "SerialQueueSources.hpp"
#include "UnfairLock.hpp"

#include <atomic>
#include <memory>
#include <new>

namespace {

struct DeviceWatchState {
    std::atomic<bool> alive{true};
    quantap::support::UnfairLock lock;
    QuantapDeviceWatchCallback callback = nullptr;
    void* context = nullptr;
};

AudioObjectPropertyAddress devicesAddress() {
    return AudioObjectPropertyAddress{
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
}

void detachDeviceWatch(DeviceWatchState& state) {
    state.alive.store(false, std::memory_order_release);
    quantap::support::UnfairLockGuard guard(state.lock);
    state.callback = nullptr;
    state.context = nullptr;
}

void fireDeviceWatch(const std::shared_ptr<DeviceWatchState>& state) {
    if (!state || !state->alive.load(std::memory_order_acquire)) {
        return;
    }
    QuantapDeviceWatchCallback callback = nullptr;
    void* context = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        callback = state->alive.load(std::memory_order_relaxed) ? state->callback : nullptr;
        context = state->context;
    }
    if (callback != nullptr) {
        quantap_sourcesink_silence_bound_output_if_missing();
        callback(context);
    }
}

} // namespace

struct QuantapDeviceWatch {
    quantap::support::OwnedSerialQueue queue;
    quantap::hal::HALScopedPropertyListener listener;
};

OSStatus quantap_device_watch_start(
    QuantapDeviceWatchCallback callback,
    void* context,
    QuantapDeviceWatch** out_watch) {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    if (callback == nullptr || out_watch == nullptr) {
        return illegal;
    }
    *out_watch = nullptr;

    auto watchOwned = std::unique_ptr<QuantapDeviceWatch>(new (std::nothrow) QuantapDeviceWatch{});
    if (watchOwned == nullptr) {
        return illegal;
    }
    QuantapDeviceWatch* watch = watchOwned.get();
    if (!watch->queue.create("com.quantap.device-watch")) {
        return illegal;
    }

    auto state = std::make_shared<DeviceWatchState>();
    state->callback = callback;
    state->context = context;
    const OSStatus status = watch->listener.install(
        AudioObjectID(kAudioObjectSystemObject),
        devicesAddress(),
        watch->queue,
        state,
        fireDeviceWatch,
        detachDeviceWatch);
    if (status != noErr) {
        return status;
    }
    *out_watch = watchOwned.release();
    return noErr;
}

OSStatus quantap_device_watch_stop(QuantapDeviceWatch* watch) {
    if (watch == nullptr) {
        return noErr;
    }
    auto owned = std::unique_ptr<QuantapDeviceWatch>(watch);
    return noErr;
}
