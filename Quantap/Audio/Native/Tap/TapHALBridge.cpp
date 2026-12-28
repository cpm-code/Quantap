#include "TapHALBridge.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALNominal.hpp"
#include "AudioHALProperty.hpp"
#include "TapPathHandoff.h"
#include "QuantapHeap.hpp"
#include "QuantapThreadPolicy.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <unistd.h>

namespace {

// Framework symbol is ObjC-header-only; declare for C++ call sites.
extern "C" OSStatus AudioHardwareCreateProcessTap(void* inDescription, AudioObjectID* outTapID)
    API_AVAILABLE(macos(14.2)) API_UNAVAILABLE(ios, watchos, tvos);

extern "C" OSStatus AudioHardwareDestroyProcessTap(AudioObjectID inTapID)
    API_AVAILABLE(macos(14.2)) API_UNAVAILABLE(ios, watchos, tvos);

} // namespace

extern "C" OSStatus quantap_tap_translate_pid_to_process(
    pid_t pid, AudioObjectID* out_process) {
    if (out_process == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    if (pid <= 0) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *out_process = kAudioObjectUnknown;
    AudioObjectPropertyAddress address{
        kAudioHardwarePropertyTranslatePIDToProcessObject,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
    pid_t qualifier = pid;
    AudioObjectID objectID = kAudioObjectUnknown;
    UInt32 size = static_cast<UInt32>(sizeof(objectID));
    const OSStatus status = AudioObjectGetPropertyData(
        kAudioObjectSystemObject,
        &address,
        static_cast<UInt32>(sizeof(qualifier)),
        &qualifier,
        &size,
        &objectID);
    if (status != noErr) {
        return status;
    }
    if (objectID == kAudioObjectUnknown) {
        return static_cast<OSStatus>(kAudioHardwareBadDeviceError);
    }
    *out_process = objectID;
    return status;
}

extern "C" OSStatus quantap_tap_create_process_tap(void* description, AudioObjectID* out_tap) {
    if (description == nullptr || out_tap == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *out_tap = kAudioObjectUnknown;
    return AudioHardwareCreateProcessTap(description, out_tap);
}

extern "C" OSStatus quantap_tap_create_aggregate(
    CFDictionaryRef description,
    AudioObjectID* out_device) {
    if (description == nullptr || out_device == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *out_device = kAudioObjectUnknown;
    return AudioHardwareCreateAggregateDevice(description, out_device);
}

#if QUANTAP_TEST_HOOKS
extern int gTapHALTestOn;
extern int gTapHALStartFails;
extern int gTapHALBufferFails;
extern double gTapHALRate;
extern uint32_t gTapHALBuffer;
#endif

extern "C" OSStatus quantap_tap_device_start(AudioObjectID device, AudioDeviceIOProcID procID) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        (void)procID;
        return gTapHALStartFails != 0 ? static_cast<OSStatus>(kAudioHardwareIllegalOperationError)
                                      : noErr;
    }
#endif
    return AudioDeviceStart(device, procID);
}

extern "C" OSStatus quantap_tap_create_io_proc(
    AudioObjectID device,
    AudioDeviceIOProc proc,
    void* clientData,
    AudioDeviceIOProcID* outProcID) {
    if (device == kAudioObjectUnknown || proc == nullptr || outProcID == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *outProcID = nullptr;
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)clientData;
        *outProcID = reinterpret_cast<AudioDeviceIOProcID>(static_cast<uintptr_t>(1));
        return noErr;
    }
#endif
    return AudioDeviceCreateIOProcID(device, proc, clientData, outProcID);
}

extern "C" OSStatus quantap_tap_set_buffer_frame_size(AudioObjectID device, UInt32 frames) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        if (gTapHALBufferFails != 0) {
            return static_cast<OSStatus>(kAudioHardwareUnsupportedOperationError);
        }
        gTapHALBuffer = frames;
        return noErr;
    }
#endif
    return quantap::hal::setUInt32(
        device,
        kAudioDevicePropertyBufferFrameSize,
        kAudioObjectPropertyScopeGlobal,
        frames);
}

extern "C" OSStatus quantap_tap_get_buffer_frame_size(AudioObjectID device, UInt32* out_frames) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        if (out_frames == nullptr) {
            return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        }
        *out_frames = gTapHALBuffer;
        return noErr;
    }
#endif
    return quantap::hal::getUInt32(
        device,
        kAudioDevicePropertyBufferFrameSize,
        kAudioObjectPropertyScopeGlobal,
        out_frames);
}

extern "C" OSStatus quantap_tap_get_buffer_frame_size_range(
    AudioObjectID device,
    Float64* out_min,
    Float64* out_max) {
    return quantap::hal::getAudioValueRange(
        device,
        kAudioDevicePropertyBufferFrameSizeRange,
        kAudioObjectPropertyScopeGlobal,
        out_min,
        out_max);
}

#if QUANTAP_TEST_HOOKS
extern int gTapHALTestOn;
extern int gTapHALRunningGetFails;
extern int gTapHALRunning;
#endif

extern "C" OSStatus quantap_tap_get_device_is_running(
    AudioObjectID device, UInt32* out_running) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        if (out_running == nullptr) {
            return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        }
        if (gTapHALRunningGetFails != 0) {
            return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        }
        *out_running = gTapHALRunning != 0 ? 1u : 0u;
        return noErr;
    }
#endif
    return quantap::hal::getUInt32(
        device,
        kAudioDevicePropertyDeviceIsRunning,
        kAudioObjectPropertyScopeGlobal,
        out_running);
}

extern "C" OSStatus quantap_tap_get_process_is_running_output(
    AudioObjectID process, UInt32* out_running) {
    return quantap::hal::getUInt32(
        process,
        kAudioProcessPropertyIsRunningOutput,
        kAudioObjectPropertyScopeGlobal,
        out_running);
}

extern "C" OSStatus quantap_tap_get_format(AudioObjectID tap, QuantapPhysicalASBD* out) {
    if (out == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    AudioStreamBasicDescription asbd{};
    const OSStatus status = quantap::hal::getASBD(
        tap, kAudioTapPropertyFormat, kAudioObjectPropertyScopeGlobal, &asbd);
    if (status != noErr) {
        return status;
    }
    *out = quantap::hal::podFromASBD(asbd);
    return status;
}

extern "C" OSStatus quantap_tap_set_ioproc_output_enabled(
    AudioObjectID device,
    AudioDeviceIOProcID procID,
    int enabled) {
    if (device == kAudioObjectUnknown || procID == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    AudioObjectPropertyAddress streamsAddress{
        kAudioDevicePropertyStreams,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain};
    UInt32 streamsBytes = 0;
    OSStatus status = AudioObjectGetPropertyDataSize(
        device, &streamsAddress, 0, nullptr, &streamsBytes);
    if (status != noErr) return status;
    const UInt32 count = streamsBytes / static_cast<UInt32>(sizeof(AudioObjectID));
    if (count == 0) return noErr;

    const size_t bytes =
        sizeof(AudioHardwareIOProcStreamUsage) + sizeof(UInt32) * (count > 0 ? count - 1 : 0);
    QuantapHeapPtr<uint8_t> raw = quantapHeapCalloc<uint8_t>(bytes);
    if (raw == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    auto* usage = reinterpret_cast<AudioHardwareIOProcStreamUsage*>(raw.get());
    usage->mIOProc = reinterpret_cast<void*>(procID);
    usage->mNumberStreams = count;
    for (UInt32 i = 0; i < count; ++i) {
        usage->mStreamIsOn[i] = enabled ? 1u : 0u;
    }
    AudioObjectPropertyAddress address{
        kAudioDevicePropertyIOProcStreamUsage,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain};
    status = AudioObjectSetPropertyData(
        device,
        &address,
        0,
        nullptr,
        static_cast<UInt32>(bytes),
        raw.get());
    return status;
}

extern "C" void quantap_tap_destroy_aggregate(AudioObjectID device) {
    if (device == kAudioObjectUnknown) {
        return;
    }
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        return;
    }
#endif
    (void)AudioHardwareDestroyAggregateDevice(device);
}

extern "C" void quantap_tap_destroy_process_tap(AudioObjectID tap) {
    if (tap == kAudioObjectUnknown) {
        return;
    }
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        return;
    }
#endif
    (void)AudioHardwareDestroyProcessTap(tap);
}

#if QUANTAP_TEST_HOOKS
int gTapHALTestOn = 0;
int gTapHALStopFails = 0;
int gTapHALDestroyFails = 0;
int gTapHALRunningGetFails = 0;
int gTapHALRunning = 0;
int gTapHALStartFails = 0;
int gTapHALBufferFails = 0;
double gTapHALRate = 0;
uint32_t gTapHALBuffer = 0;

extern "C" void quantap_tap_hal_test_enable(int on) {
    gTapHALTestOn = on != 0 ? 1 : 0;
    if (gTapHALTestOn == 0) {
        gTapHALStopFails = 0;
        gTapHALDestroyFails = 0;
        gTapHALRunningGetFails = 0;
        gTapHALRunning = 0;
        gTapHALStartFails = 0;
        gTapHALBufferFails = 0;
        gTapHALRate = 0;
        gTapHALBuffer = 0;
    }
}

extern "C" void quantap_tap_hal_test_set_start_fails(int on) {
    gTapHALStartFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_tap_hal_test_set_stop_fails(int on) {
    gTapHALStopFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_tap_hal_test_set_destroy_fails(int on) {
    gTapHALDestroyFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_tap_hal_test_set_running_get_fails(int on) {
    gTapHALRunningGetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_tap_hal_test_set_running(int on) {
    gTapHALRunning = on != 0 ? 1 : 0;
}

extern "C" void quantap_tap_hal_test_set_buffer_fails(int on) {
    gTapHALBufferFails = on != 0 ? 1 : 0;
}
#endif

extern "C" OSStatus quantap_tap_device_stop(AudioObjectID device, AudioDeviceIOProcID procID) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        (void)procID;
        return gTapHALStopFails != 0 ? static_cast<OSStatus>(kAudioHardwareIllegalOperationError)
                                     : noErr;
    }
#endif
    return AudioDeviceStop(device, procID);
}

extern "C" OSStatus quantap_tap_destroy_io_proc(AudioObjectID device, AudioDeviceIOProcID procID) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        (void)procID;
        return gTapHALDestroyFails != 0 ? static_cast<OSStatus>(kAudioHardwareIllegalOperationError)
                                        : noErr;
    }
#endif
    return AudioDeviceDestroyIOProcID(device, procID);
}

extern "C" int32_t quantap_tap_get_nominal_sample_rate(uint32_t device, double* out_rate) {
    if (out_rate == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        *out_rate = gTapHALRate;
        return 0;
    }
#endif
    return quantap::hal::getNominalSampleRate(device, out_rate);
}

extern "C" int32_t quantap_tap_set_nominal_sample_rate(uint32_t device, double rate) {
#if QUANTAP_TEST_HOOKS
    if (gTapHALTestOn != 0) {
        (void)device;
        gTapHALRate = rate;
        return 0;
    }
#endif
    return quantap::hal::setNominalSampleRate(device, rate);
}

static std::atomic<int> gTapHALBufferDouble{0};

extern "C" void quantap_tap_hal_buffer_double_set(int on) {
    gTapHALBufferDouble.store(on ? 1 : 0, std::memory_order_release);
}

extern "C" int quantap_tap_hal_buffer_double_enabled(void) {
    return gTapHALBufferDouble.load(std::memory_order_acquire);
}

extern "C" void quantap_tap_hal_workgroup_set(int on) {
    quantap_thread_workgroup_set_enabled(on);
}

extern "C" uint32_t quantap_tap_hal_buffer_frames(double rate) {
    const double minR = quantap_pcm_min_rate();
    const double hz = std::isfinite(rate) ? std::max(rate, minR) : minR;
    const int doubled = gTapHALBufferDouble.load(std::memory_order_acquire);
    const double period = doubled != 0 ? 0.020 : 0.010;
    const int minFrames = doubled != 0 ? 1024 : 512;
    const int maxFrames = doubled != 0 ? static_cast<int>(quantapTapMaxIOFrames) : 4096;
    const int raw = static_cast<int>(std::llround(hz * period));
    int frames = minFrames;
    while (frames < raw && frames < maxFrames) {
        frames *= 2;
    }
    return static_cast<uint32_t>(frames);
}

extern "C" int quantap_tap_io_keep_buffer(uint32_t current, uint32_t want) {
    return current >= want && current <= (uint32_t)quantapTapMaxIOFrames ? 1 : 0;
}

extern "C" uint32_t quantap_tap_io_read_quantum(double liveHz) {
    const double hz = quantap_pcm_live_rate_or(liveHz, quantap_pcm_min_rate());
    return quantap_tap_hal_buffer_frames(hz);
}

extern "C" int quantap_tap_io_may_consume(int queuedFrames, double liveHz) {
    return queuedFrames >= static_cast<int>(quantap_tap_io_read_quantum(liveHz)) ? 1 : 0;
}

extern "C" int quantap_bit_exact_diagnostic_may_follow_music_clock(int active) {
    return active == 0 ? 1 : 0;
}

extern "C" int quantap_tap_io_running_wait_is_live(int armed, int tapPresent) {
    return (armed != 0 && tapPresent != 0) ? 1 : 0;
}

extern "C" void quantap_tap_install_create(
    void* description, CFDictionaryRef aggregate, QuantapTapInstallCreateResult* out) {
    if (out == nullptr) return;
    const OSStatus illegal = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    *out = QuantapTapInstallCreateResult{};
    out->tapStatus = illegal;
    out->aggregateStatus = illegal;
    if (description == nullptr) return;
    out->tapStatus = quantap_tap_create_process_tap(description, &out->tap);
    if (out->tapStatus != noErr || out->tap == kAudioObjectUnknown) return;
    if (aggregate == nullptr) return;
    out->aggregateStatus = quantap_tap_create_aggregate(aggregate, &out->aggregate);
    if (out->aggregateStatus != noErr) out->aggregate = kAudioObjectUnknown;
}

extern "C" void quantap_audio_tap_canonical_planar_float32(
    double sampleRate, uint32_t channels, AudioStreamBasicDescription* out) {
    if (out == nullptr) return;
    *out = AudioStreamBasicDescription{};
    out->mSampleRate = sampleRate;
    out->mFormatID = kAudioFormatLinearPCM;
    out->mFormatFlags = static_cast<AudioFormatFlags>(kAudioFormatFlagIsFloat) |
                        static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked) |
                        static_cast<AudioFormatFlags>(kAudioFormatFlagIsNonInterleaved) |
                        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    out->mBitsPerChannel = 32;
    out->mChannelsPerFrame = channels;
    out->mFramesPerPacket = 1;
    out->mBytesPerFrame = 4;
    out->mBytesPerPacket = 4;
}

extern "C" void quantap_audio_tap_canonical_integer_pcm(
    double sampleRate,
    uint32_t channels,
    uint32_t bitsPerChannel,
    int32_t packed,
    AudioStreamBasicDescription* out) {
    if (out == nullptr) return;
    *out = AudioStreamBasicDescription{};
    out->mSampleRate = sampleRate;
    out->mFormatID = kAudioFormatLinearPCM;
    AudioFormatFlags flags = static_cast<AudioFormatFlags>(kAudioFormatFlagIsSignedInteger) |
                             static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    if (packed != 0) {
        flags |= static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked);
    }
    out->mFormatFlags = flags;
    out->mBitsPerChannel = bitsPerChannel;
    out->mChannelsPerFrame = channels;
    out->mFramesPerPacket = 1;
    const uint32_t bytesPerSample = packed != 0 ? (bitsPerChannel + 7u) / 8u : 4u;
    out->mBytesPerFrame = bytesPerSample * channels;
    out->mBytesPerPacket = out->mBytesPerFrame;
}
