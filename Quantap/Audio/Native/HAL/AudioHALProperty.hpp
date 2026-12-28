#pragma once

#include <CoreAudio/AudioHardware.h>
#include <CoreFoundation/CoreFoundation.h>

#include "QuantapHeap.hpp"
#include "USBPhysicalFormatBridge.h"

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <vector>

namespace quantap {
namespace hal {

inline AudioObjectPropertyAddress address(
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    return AudioObjectPropertyAddress{selector, scope, element};
}

inline int hasProperty(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (object == 0) {
        return 0;
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    return AudioObjectHasProperty(object, &addr) ? 1 : 0;
}

inline int32_t isPropertySettable(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioObjectPropertyElement element,
    int* out_settable) {
    if (out_settable == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out_settable = 0;
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    if (!AudioObjectHasProperty(object, &addr)) {
        return noErr;
    }
    Boolean settable = false;
    const OSStatus status =
        AudioObjectIsPropertySettable(object, &addr, &settable);
    if (status == noErr) {
        *out_settable = settable ? 1 : 0;
    }
    return status;
}

inline int32_t getPropertyDataSize(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioObjectPropertyElement element,
    uint32_t* out_size) {
    if (out_size == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out_size = 0;
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    UInt32 size = 0;
    const OSStatus status =
        AudioObjectGetPropertyDataSize(object, &addr, 0, nullptr, &size);
    if (status == noErr) {
        *out_size = size;
    }
    return status;
}

inline int32_t getPropertyData(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioObjectPropertyElement element,
    void* out,
    uint32_t* in_out_byte_size) {
    if (in_out_byte_size == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    UInt32 size = *in_out_byte_size;
    const OSStatus status =
        AudioObjectGetPropertyData(object, &addr, 0, nullptr, &size, out);
    if (status == noErr) {
        *in_out_byte_size = size;
    }
    return status;
}

inline int32_t setPropertyData(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioObjectPropertyElement element,
    const void* data,
    uint32_t byte_size) {
    if (data == nullptr || byte_size == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    UInt32 size = byte_size;
    return AudioObjectSetPropertyData(
        object, &addr, 0, nullptr, size, const_cast<void*>(data));
}

inline int32_t deviceStreamChannelCount(
    AudioObjectID device, AudioObjectPropertyScope scope, int32_t* out_count) {
    if (out_count == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out_count = 0;
    if (device == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr =
        address(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    OSStatus status = AudioObjectGetPropertyDataSize(device, &addr, 0, nullptr, &size);
    if (status != noErr || size == 0) {
        return status != noErr ? status : noErr;
    }
    QuantapHeapPtr<uint8_t> raw = quantapHeapCalloc<uint8_t>(size);
    if (raw == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    status = AudioObjectGetPropertyData(device, &addr, 0, nullptr, &size, raw.get());
    if (status == noErr) {
        constexpr size_t kHeaderSize = offsetof(AudioBufferList, mBuffers);
        if (size < kHeaderSize) {
            return static_cast<int32_t>(kAudioHardwareBadPropertySizeError);
        }
        const auto* list = reinterpret_cast<const AudioBufferList*>(raw.get());
        const size_t maxBuffers = (size - kHeaderSize) / sizeof(AudioBuffer);
        if (list->mNumberBuffers > maxBuffers) {
            return static_cast<int32_t>(kAudioHardwareBadPropertySizeError);
        }
        int total = 0;
        for (UInt32 i = 0; i < list->mNumberBuffers; ++i) {
            total += static_cast<int>(list->mBuffers[i].mNumberChannels);
        }
        *out_count = total;
    }
    return status;
}

template <typename T>
inline int32_t getPod(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    T* out,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    T value{};
    UInt32 size = static_cast<UInt32>(sizeof(value)); // NOLINT(bugprone-sizeof-expression)
    const OSStatus status =
        AudioObjectGetPropertyData(object, &addr, 0, nullptr, &size, &value);
    if (status == noErr) {
        *out = value;
    }
    return status;
}

template <typename T>
inline int32_t setPod(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    const T& value,
    AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope, element);
    T stored = value;
    return AudioObjectSetPropertyData(
        object,
        &addr,
        0,
        nullptr,
        static_cast<UInt32>(sizeof(stored)),
        &stored);
}

inline int32_t getUInt32(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    uint32_t* out) {
    return getPod(object, selector, scope, out);
}

inline int32_t setUInt32(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    uint32_t value) {
    return setPod(object, selector, scope, value);
}

inline int32_t getASBD(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioStreamBasicDescription* out) {
    return getPod(object, selector, scope, out);
}

inline int32_t copyCFString(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    char* out,
    uint32_t out_cap) {
    if (out == nullptr || out_cap == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    out[0] = '\0';
    CFStringRef cfName = nullptr;
    const int32_t status =
        getPod(object, selector, kAudioObjectPropertyScopeGlobal, &cfName);
    if (status != noErr || cfName == nullptr) {
        return status != noErr ? status
                               : static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    const Boolean ok = CFStringGetCString(
        cfName, out, static_cast<CFIndex>(out_cap), kCFStringEncodingUTF8);
    CFRelease(cfName);
    if (!ok) {
        out[0] = '\0';
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return noErr;
}

inline int32_t getAudioValueRange(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    Float64* out_min,
    Float64* out_max) {
    if (out_min == nullptr || out_max == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    AudioValueRange range{};
    const int32_t status = getPod(object, selector, scope, &range);
    if (status == noErr) {
        *out_min = range.mMinimum;
        *out_max = range.mMaximum;
    }
    return status;
}

inline AudioStreamBasicDescription asbdFromPod(const QuantapPhysicalASBD& pod) {
    AudioStreamBasicDescription asbd{};
    asbd.mSampleRate = pod.sampleRate;
    asbd.mFormatID = pod.formatID;
    asbd.mFormatFlags = pod.formatFlags;
    asbd.mBytesPerPacket = pod.bytesPerPacket;
    asbd.mFramesPerPacket = pod.framesPerPacket;
    asbd.mBytesPerFrame = pod.bytesPerFrame;
    asbd.mChannelsPerFrame = pod.channelsPerFrame;
    asbd.mBitsPerChannel = pod.bitsPerChannel;
    asbd.mReserved = pod.reserved;
    return asbd;
}

inline QuantapPhysicalASBD podFromASBD(const AudioStreamBasicDescription& asbd) {
    QuantapPhysicalASBD pod{};
    pod.sampleRate = asbd.mSampleRate;
    pod.formatID = asbd.mFormatID;
    pod.formatFlags = asbd.mFormatFlags;
    pod.bytesPerPacket = asbd.mBytesPerPacket;
    pod.framesPerPacket = asbd.mFramesPerPacket;
    pod.bytesPerFrame = asbd.mBytesPerFrame;
    pod.channelsPerFrame = asbd.mChannelsPerFrame;
    pod.bitsPerChannel = asbd.mBitsPerChannel;
    pod.reserved = asbd.mReserved;
    return pod;
}

template <typename T>
inline int32_t copyPropertyArray(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    T* out,
    uint32_t cap,
    uint32_t* out_count) {
    if (out_count == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out_count = 0;
    if (cap > 0 && out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (object == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    AudioObjectPropertyAddress addr = address(selector, scope);
    UInt32 size = 0;
    OSStatus status = AudioObjectGetPropertyDataSize(object, &addr, 0, nullptr, &size);
    if (status != noErr) {
        return status;
    }
    const uint32_t available = size / static_cast<UInt32>(sizeof(T));
    *out_count = available;
    if (available == 0 || cap == 0) {
        return noErr;
    }
    if (available <= cap) {
        size = static_cast<UInt32>(available * sizeof(T));
        status = AudioObjectGetPropertyData(object, &addr, 0, nullptr, &size, out);
        if (status == noErr) {
            *out_count = size / static_cast<UInt32>(sizeof(T));
        }
        return status;
    }
    QuantapHeapPtr<T> buf = quantapHeapCalloc<T>(available);
    if (buf == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    size = static_cast<UInt32>(available * sizeof(T));
    status = AudioObjectGetPropertyData(object, &addr, 0, nullptr, &size, buf.get());
    if (status == noErr) {
        const uint32_t got = size / static_cast<UInt32>(sizeof(T));
        *out_count = got;
        const uint32_t n = got < cap ? got : cap;
        for (uint32_t i = 0; i < n; ++i) {
            out[i] = buf.get()[i];
        }
    }
    return status;
}

inline int32_t copyObjectIDs(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    uint32_t* out,
    uint32_t cap,
    uint32_t* out_count) {
    static_assert(sizeof(AudioObjectID) == sizeof(uint32_t));
    return copyPropertyArray<uint32_t>(object, selector, scope, out, cap, out_count);
}

inline int32_t copyAudioValueRanges(
    AudioObjectID object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope scope,
    AudioValueRange* out,
    uint32_t cap,
    uint32_t* out_count) {
    return copyPropertyArray<AudioValueRange>(object, selector, scope, out, cap, out_count);
}

inline void insertRate(double* list, int* n, int cap, double rate, double minRate) {
    if (!std::isfinite(rate) || n == nullptr || *n >= cap) return;
    const double rounded = std::round(rate);
    if (!(rounded >= minRate)) return;
    for (int i = 0; i < *n; ++i) {
        if (list[i] == rounded) return;
    }
    list[(*n)++] = rounded;
}

inline std::vector<AudioStreamRangedDescription> copyStreamRangedFormats(
    uint32_t stream, uint32_t selector) {
    if (stream == 0) return {};
    const uint32_t elements[] = {
        kAudioObjectPropertyElementMain, kAudioObjectPropertyElementWildcard};
    for (uint32_t element : elements) {
        uint32_t size = 0;
        if (getPropertyDataSize(stream, selector, kAudioObjectPropertyScopeGlobal, element, &size) != noErr ||
            size < sizeof(AudioStreamRangedDescription)) {
            continue;
        }
        const size_t count = size / sizeof(AudioStreamRangedDescription);
        std::vector<AudioStreamRangedDescription> items(count);
        uint32_t bytes = static_cast<uint32_t>(count * sizeof(AudioStreamRangedDescription));
        if (getPropertyData(stream, selector, kAudioObjectPropertyScopeGlobal, element, items.data(), &bytes) != noErr) {
            continue;
        }
        const size_t got = bytes / sizeof(AudioStreamRangedDescription);
        if (got < items.size()) items.resize(got);
        if (!items.empty()) return items;
    }
    return {};
}

} // namespace hal
} // namespace quantap
