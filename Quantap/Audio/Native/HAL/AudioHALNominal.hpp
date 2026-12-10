#pragma once

#include <CoreAudio/AudioHardware.h>

#include <stdint.h>

#if QUANTAP_TEST_HOOKS
#include "AudioHALNominalTest.h"
#endif

/// Public C door symbols stay for the Swift bridge; C++ callers use these bodies.
namespace quantap {
namespace hal {

inline AudioObjectPropertyAddress nominalSampleRateAddress() {
    return AudioObjectPropertyAddress{
        kAudioDevicePropertyNominalSampleRate,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
}

template <typename T>
inline int32_t getMainProperty(
    uint32_t object,
    AudioObjectPropertySelector selector,
    T* out,
    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (out == nullptr) return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    if (object == 0) return static_cast<int32_t>(kAudioHardwareBadObjectError);
    AudioObjectPropertyAddress address{selector, scope, element};
    UInt32 size = static_cast<UInt32>(sizeof(T));
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, out);
}

template <typename T>
inline int32_t setMainProperty(
    uint32_t object,
    AudioObjectPropertySelector selector,
    const T& value,
    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (object == 0) return static_cast<int32_t>(kAudioHardwareBadObjectError);
    AudioObjectPropertyAddress address{selector, scope, element};
    return AudioObjectSetPropertyData(
        object, &address, 0, nullptr, static_cast<UInt32>(sizeof(T)), &value);
}

inline int32_t setNominalSampleRate(uint32_t device, double rate) {
    if (device == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
#if QUANTAP_TEST_HOOKS
    int32_t hooked = 0;
    if (quantap_mix_hal_test_try_set(device, rate, &hooked) != 0) {
        return hooked;
    }
#endif
    AudioObjectPropertyAddress address = nominalSampleRateAddress();
    Float64 value = rate;
    return AudioObjectSetPropertyData(
        device,
        &address,
        0,
        nullptr,
        static_cast<UInt32>(sizeof(value)),
        &value);
}

inline int32_t getNominalSampleRate(uint32_t device, double* out_rate) {
    if (out_rate == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (device == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
#if QUANTAP_TEST_HOOKS
    int32_t hooked = 0;
    if (quantap_mix_hal_test_try_get(device, out_rate, &hooked) != 0) {
        return hooked;
    }
#endif
    AudioObjectPropertyAddress address = nominalSampleRateAddress();
    Float64 value = 0;
    UInt32 size = static_cast<UInt32>(sizeof(value));
    const OSStatus status = AudioObjectGetPropertyData(
        device,
        &address,
        0,
        nullptr,
        &size,
        &value);
    if (status == noErr) {
        *out_rate = value;
    }
    return status;
}

} // namespace hal
} // namespace quantap
