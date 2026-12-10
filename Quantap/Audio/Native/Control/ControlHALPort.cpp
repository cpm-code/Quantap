#include "ControlHALPort.hpp"

#include "AudioHALNominal.hpp"
#include "HALPortVolumeTargets.hpp"
#include "HALScopedPropertyListener.hpp"
#include "MixHALDoor.h"
#include "SerialQueueDispatch.hpp"
#include "TapHALDoor.h"
#include "UnfairLock.hpp"

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cmath>

namespace quantap {
namespace control {

int32_t CoreAudioHALPort::nominalRate(uint32_t device, double* outRate) {
    return hal::getNominalSampleRate(device, outRate);
}

int32_t CoreAudioHALPort::setNominalRate(uint32_t device, double rate) {
    return hal::setNominalSampleRate(device, rate);
}

int32_t CoreAudioHALPort::deviceIds(uint32_t* out, uint32_t cap, uint32_t* outCount) {
    if (outCount == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap_mix_hal_copy_device_ids(out, cap, outCount);
}

int32_t CoreAudioHALPort::transportType(uint32_t device, uint32_t* outTransport) {
    if (outTransport == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap_mix_hal_get_transport_type(device, outTransport);
}

int32_t CoreAudioHALPort::defaultDevice(uint32_t selector, uint32_t* outDevice) {
    if (outDevice == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap_mix_hal_get_default_device(selector, outDevice);
}

int32_t CoreAudioHALPort::setDefaultDevice(uint32_t selector, uint32_t device) {
    return quantap_mix_hal_set_default_device(selector, device);
}

int32_t CoreAudioHALPort::deviceUID(uint32_t device, char* out, uint32_t cap) {
    if (out == nullptr || cap == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    AudioObjectPropertyAddress address{
        kAudioDevicePropertyDeviceUID,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
    CFStringRef uid = nullptr;
    UInt32 size = static_cast<UInt32>(sizeof(CFStringRef));
    const OSStatus status = AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &uid);
    if (status != noErr || uid == nullptr) {
        return status != noErr ? status : static_cast<int32_t>(kAudioHardwareUnspecifiedError);
    }
    const Boolean ok = CFStringGetCString(uid, out, static_cast<CFIndex>(cap), kCFStringEncodingUTF8);
    CFRelease(uid);
    return ok ? 0 : static_cast<int32_t>(kAudioHardwareUnspecifiedError);
}

int32_t CoreAudioHALPort::deviceForUID(const char* uid, uint32_t* outDevice) {
    if (uid == nullptr || outDevice == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    CFStringRef key = CFStringCreateWithCString(nullptr, uid, kCFStringEncodingUTF8);
    if (key == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    AudioObjectPropertyAddress address{
        kAudioHardwarePropertyTranslateUIDToDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
    AudioObjectID device = kAudioObjectUnknown;
    UInt32 size = static_cast<UInt32>(sizeof(device));
    OSStatus status = AudioObjectGetPropertyData(
        kAudioObjectSystemObject, &address, static_cast<UInt32>(sizeof(CFStringRef)), &key, &size, &device);
    CFRelease(key);
    if (status == noErr && device == kAudioObjectUnknown) {
        status = kAudioHardwareBadDeviceError;
    }
    if (status == noErr) {
        *outDevice = device;
    }
    return status;
}

int32_t CoreAudioHALPort::bufferFrameSize(uint32_t dev, uint32_t* out) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap_tap_get_buffer_frame_size(dev, out);
}

int32_t CoreAudioHALPort::setBufferFrameSize(uint32_t dev, uint32_t frames) {
    return quantap_tap_set_buffer_frame_size(dev, frames);
}

int32_t CoreAudioHALPort::tapSourceSnapshot(
    uint32_t loopbackDevice,
    const QuantapMixClockRoute& route,
    QuantapTapSourceSnapshot* out) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out = QuantapTapSourceSnapshot{};
    if (route.processTapCapture != 0 && route.tapProcessID != 0) {
        uint32_t running = 0;
        if (quantap_tap_get_process_is_running_output(route.tapProcessID, &running) == noErr) {
            out->hasMusicIO = 1;
            out->musicRunningOutput = running != 0 ? 1 : 0;
        }
    }
    if (loopbackDevice == 0) {
        return 0;
    }
    uint32_t streams[8];
    uint32_t count = 0;
    const int32_t st = quantap_mix_hal_copy_stream_ids(
        loopbackDevice, kAudioDevicePropertyScopeOutput, streams, 8, &count);
    if (st != noErr || count == 0) {
        return st == noErr ? 0 : st;
    }
    out->stream0 = streams[0];
    QuantapPhysicalASBD asbd{};
    if (quantap_mix_hal_get_stream_format(streams[0], kAudioDevicePropertyScopeOutput, &asbd) == noErr) {
        out->physHz = asbd.sampleRate;
        out->physBits = static_cast<int32_t>(asbd.bitsPerChannel);
    }
    return 0;
}

int32_t CoreAudioHALPort::volumeTargets(uint32_t device, QuantapVolumeTargets* out) {
    return halPortVolumeTargets(device, out);
}

int32_t CoreAudioHALPort::getFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float* out) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    uint32_t size = static_cast<uint32_t>(sizeof(float));
    return quantap_hal_get_property_data(obj, sel, scope, elem, out, &size);
}

int32_t CoreAudioHALPort::setFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float value) {
    if (!std::isfinite(value)) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap_hal_set_property_data(
        obj, sel, scope, elem, &value, static_cast<uint32_t>(sizeof(float)));
}

int32_t CoreAudioHALPort::getU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t* out) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    uint32_t size = static_cast<uint32_t>(sizeof(uint32_t));
    return quantap_hal_get_property_data(obj, sel, scope, elem, out, &size);
}

int32_t CoreAudioHALPort::setU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t value) {
    return quantap_hal_set_property_data(
        obj, sel, scope, elem, &value, static_cast<uint32_t>(sizeof(uint32_t)));
}

struct ControlWatchState {
    quantap::support::UnfairLock lock;
    std::atomic<int32_t>* dirty = nullptr;
};

void detachControlWatch(ControlWatchState& state) {
    quantap::support::UnfairLockGuard guard(state.lock);
    state.dirty = nullptr;
}

void fireControlWatch(const std::shared_ptr<ControlWatchState>& state) {
    if (!state) {
        return;
    }
    quantap::support::UnfairLockGuard guard(state->lock);
    std::atomic<int32_t>* dirty = state->dirty;
    if (dirty != nullptr) {
        dirty->store(1, std::memory_order_release);
    }
}

struct ControlListListener {
    hal::HALScopedPropertyListener listener;
};

AudioObjectPropertyAddress controlListAddress() {
    return AudioObjectPropertyAddress{
        kAudioObjectPropertyControlList,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
}

struct VolumeWatchState {
    quantap::support::UnfairLock lock;
    std::atomic<int32_t>* dirty = nullptr;
    void (*wake)(void*) = nullptr;
    void* wakeCtx = nullptr;
};

void detachVolumeWatch(VolumeWatchState& state) {
    quantap::support::UnfairLockGuard guard(state.lock);
    state.dirty = nullptr;
    state.wake = nullptr;
    state.wakeCtx = nullptr;
}

void fireVolumeWatch(const std::shared_ptr<VolumeWatchState>& state) {
    if (!state) {
        return;
    }
    void (*wake)(void*) = nullptr;
    void* wakeCtx = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        std::atomic<int32_t>* dirty = state->dirty;
        wake = state->wake;
        wakeCtx = state->wakeCtx;
        if (dirty != nullptr) {
            dirty->store(1, std::memory_order_release);
        }
    }
    if (wake != nullptr) {
        wake(wakeCtx);
    }
}

struct VolumeListeners {
    hal::HALScopedPropertyListener listeners[quantapDACVolumeTargetCap];
    int32_t count = 0;
};

CoreAudioHALPort::CoreAudioHALPort() = default;

CoreAudioHALPort::~CoreAudioHALPort() {
    unwatchVolume();
    unwatchControlList();
}

void CoreAudioHALPort::unwatchControlList() {
    if (mListListener) {
        mListListener->listener.reset();
    }
    mWatchDevice = 0;
    mWatchDirty = nullptr;
}

void CoreAudioHALPort::watchControlList(uint32_t device, std::atomic<int32_t>* dirty) {
    if (device == mWatchDevice && dirty == mWatchDirty && mListListener &&
        mListListener->listener.installed()) {
        return;
    }
    unwatchControlList();
    if (device == 0 || dirty == nullptr) {
        return;
    }
    if (mWatchQueue.get() == nullptr && !mWatchQueue.create("quantap.control.volumeWatch")) {
        return;
    }
    if (!mListListener) {
        mListListener = std::make_unique<ControlListListener>();
    }
    auto state = std::make_shared<ControlWatchState>();
    state->dirty = dirty;
    if (mListListener->listener.install(
            device, controlListAddress(), mWatchQueue, state, fireControlWatch, detachControlWatch) !=
        noErr) {
        return;
    }
    mWatchDevice = device;
    mWatchDirty = dirty;
}

void CoreAudioHALPort::unwatchVolume() {
    if (mVolumeListeners) {
        for (int32_t i = 0; i < mVolumeListeners->count; ++i) {
            mVolumeListeners->listeners[i].reset();
        }
        mVolumeListeners->count = 0;
    }
}

void CoreAudioHALPort::watchVolume(
    const QuantapVolumeTargets& targets,
    std::atomic<int32_t>* dirty,
    void (*wake)(void*),
    void* wakeCtx) {
    unwatchVolume();
    if (dirty == nullptr || targets.volumeCount <= 0) {
        return;
    }
    if (mWatchQueue.get() == nullptr && !mWatchQueue.create("quantap.control.volumeWatch")) {
        return;
    }
    if (!mVolumeListeners) {
        mVolumeListeners = std::make_unique<VolumeListeners>();
    }
    auto state = std::make_shared<VolumeWatchState>();
    state->dirty = dirty;
    state->wake = wake;
    state->wakeCtx = wakeCtx;
    const int32_t cap = targets.volumeCount < quantapDACVolumeTargetCap ? targets.volumeCount
                                                                        : quantapDACVolumeTargetCap;
    for (int32_t i = 0; i < cap; ++i) {
        const auto& tgt = targets.volume[i];
        if (tgt.object == 0 || tgt.dbSel == 0) {
            continue;
        }
        const AudioObjectPropertyAddress addr{tgt.dbSel, tgt.scope, tgt.element};
        const int32_t slot = mVolumeListeners->count;
        if (mVolumeListeners->listeners[slot].install(
                tgt.object, addr, mWatchQueue, state, fireVolumeWatch, detachVolumeWatch) != noErr) {
            continue;
        }
        mVolumeListeners->count = slot + 1;
    }
}

int32_t CoreAudioHALPort::deviceLatencyFrames(uint32_t dev, uint32_t* out) {
    return quantap_hal_device_latency_frames(dev, out);
}

} // namespace control
} // namespace quantap

int32_t quantap_hal_device_latency_frames(uint32_t dev, uint32_t* out) {
    if (out == nullptr || dev == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    uint32_t deviceLat = 0;
    uint32_t safety = 0;
    uint32_t streamLat = 0;
    int read = 0;
    uint32_t size = static_cast<uint32_t>(sizeof(uint32_t));
    if (quantap_hal_get_property_data(
            dev,
            kAudioDevicePropertyLatency,
            kAudioDevicePropertyScopeOutput,
            kAudioObjectPropertyElementMain,
            &deviceLat,
            &size) != noErr) {
        deviceLat = 0;
    } else {
        read = 1;
    }
    size = static_cast<uint32_t>(sizeof(uint32_t));
    if (quantap_hal_get_property_data(
            dev,
            kAudioDevicePropertySafetyOffset,
            kAudioDevicePropertyScopeOutput,
            kAudioObjectPropertyElementMain,
            &safety,
            &size) != noErr) {
        safety = 0;
    } else {
        read = 1;
    }
    uint32_t streams[8];
    uint32_t count = 0;
    if (quantap_mix_hal_copy_stream_ids(dev, kAudioDevicePropertyScopeOutput, streams, 8, &count) == noErr &&
        count > 0) {
        size = static_cast<uint32_t>(sizeof(uint32_t));
        if (quantap_hal_get_property_data(
                streams[0],
                kAudioStreamPropertyLatency,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain,
                &streamLat,
                &size) != noErr) {
            streamLat = 0;
        } else {
            read = 1;
        }
    }
    if (read == 0) return static_cast<int32_t>(kAudioHardwareUnknownPropertyError);
    *out = deviceLat + safety + streamLat;
    return 0;
}
