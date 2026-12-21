#include "DACAUHALDoor.h"
#include "DACAUHALDoorTest.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALAUHAL.hpp"
#include "MixPlaybackDoor.h"
#include "QuantapRTLog.h"
#include "QuantapThreadPolicy.hpp"

#include <AudioUnit/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include <cstring>

namespace {

OSStatus illegalNullUnit() {
    return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
}

bool integerClientLayout(const AudioStreamBasicDescription& asbd) {
    if (asbd.mFormatID != 0 && asbd.mFormatID != kAudioFormatLinearPCM) return false;
    if ((asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0) return false;
    if ((asbd.mFormatFlags & kAudioFormatFlagIsBigEndian) != 0) return false;
    if ((asbd.mFormatFlags & kAudioFormatFlagIsSignedInteger) == 0) return false;
    const int channels = static_cast<int>(asbd.mChannelsPerFrame);
    if (channels < 1) return false;
    const bool planar = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const int container = planar
                              ? static_cast<int>(asbd.mBytesPerFrame)
                              : static_cast<int>(asbd.mBytesPerFrame) / channels;
    if (container < 2 || container > 4) return false;
    return asbd.mBitsPerChannel >= 16;
}

void floatInputClient(double rate, AudioStreamBasicDescription* out) {
    std::memset(out, 0, sizeof(*out));
    out->mSampleRate = rate;
    out->mFormatID = kAudioFormatLinearPCM;
    out->mFormatFlags = static_cast<UInt32>(kAudioFormatFlagsNativeFloatPacked) | static_cast<UInt32>(kAudioFormatFlagIsNonInterleaved);
    out->mBytesPerPacket = 4;
    out->mFramesPerPacket = 1;
    out->mBytesPerFrame = 4;
    out->mChannelsPerFrame = 2;
    out->mBitsPerChannel = 32;
}

bool physicalMatchesClock(const AudioStreamBasicDescription& physical, double clock) {
    const double floor = quantap_pcm_min_rate();
    return physical.mSampleRate >= floor && clock >= floor && quantap_hal_rate_matches(physical.mSampleRate, clock) != 0;
}

} // namespace

extern "C" {

OSStatus quantap_dac_auhal_stop(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_stop(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    quantap_thread_workgroup_clear();
    return AudioOutputUnitStop(unit);
}

OSStatus quantap_dac_auhal_uninitialize(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_uninitialize(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    return AudioUnitUninitialize(unit);
}

OSStatus quantap_dac_auhal_initialize(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_initialize(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    return AudioUnitInitialize(unit);
}

void quantap_dac_auhal_initialize_with_float_fallback(
    AudioUnit unit,
    AudioStreamBasicDescription client,
    int triedInteger,
    int integerLayout,
    int alreadyInitializedOK,
    const AudioStreamBasicDescription* fallback,
    QuantapDACInitFallback* out) {
    if (out == nullptr) return;
    *out = QuantapDACInitFallback{};
    out->client = client;
    out->triedInteger = triedInteger;
    auto succeeded = [&](OSStatus status) {
        if (alreadyInitializedOK != 0) return quantap_dac_auhal_initialize_succeeded(status) != 0;
        return status == noErr;
    };
    OSStatus status = quantap_dac_auhal_initialize(unit);
    if (!succeeded(status) && integerLayout != 0) {
        out->triedInteger = 1;
        quantap_dac_auhal_uninitialize(unit);
        if (fallback == nullptr) {
            out->status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
            out->formatRejected = 1;
            return;
        }
        AudioStreamBasicDescription next = *fallback;
        status = quantap_dac_auhal_set_stream_format_input(unit, &next);
        if (status != noErr) {
            out->status = status;
            out->formatRejected = 1;
            return;
        }
        out->client = next;
        status = quantap_dac_auhal_initialize(unit);
    }
    out->status = status;
}

OSStatus quantap_dac_auhal_start(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_start(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    const OSStatus status = AudioOutputUnitStart(unit);
    if (status == noErr) {
        AudioDeviceID dacDevice = kAudioObjectUnknown;
        UInt32 devSize = sizeof(AudioDeviceID);
        if (AudioUnitGetProperty(
                unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &dacDevice, &devSize) ==
                noErr &&
            dacDevice != kAudioObjectUnknown) {
            AudioObjectPropertyAddress address{
                kAudioDevicePropertyIOThreadOSWorkgroup,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain};
            os_workgroup_t workgroup = nullptr;
            UInt32 size = sizeof(os_workgroup_t);
            if (AudioObjectGetPropertyData(dacDevice, &address, 0, nullptr, &size, &workgroup) == noErr &&
                workgroup != nullptr) {
                quantap_thread_workgroup_publish(dacDevice, workgroup);
                quantap_rt_log_notef_at(
                    quantapLogAmountGeneral, quantapLogComponentDAC, "dac workgroup dev=%u", (unsigned)dacDevice);
            }
        }
    }
    return status;
}

OSStatus quantap_dac_auhal_stop_uninitialize(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_stop_uninitialize(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    OSStatus stopped = quantap_dac_auhal_stop(unit);
    if (stopped != noErr) {
        stopped = quantap_dac_auhal_stop(unit);
    }
    if (stopped != noErr) {
        return stopped;
    }
    return quantap_dac_auhal_uninitialize(unit);
}

OSStatus quantap_dac_auhal_set_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* asbd) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_set_stream_format_input(unit, asbd, &ts)) return ts;
#endif
    if (unit == nullptr || asbd == nullptr) return illegalNullUnit();
    return AudioUnitSetProperty(
        unit,
        kAudioUnitProperty_StreamFormat,
        kAudioUnitScope_Input,
        0,
        asbd,
        static_cast<UInt32>(sizeof(*asbd)));
}

OSStatus quantap_dac_auhal_get_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* out_asbd) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_get_stream_format_input(unit, out_asbd, &ts)) return ts;
#endif
    if (unit == nullptr || out_asbd == nullptr) return illegalNullUnit();
    UInt32 size = static_cast<UInt32>(sizeof(*out_asbd));
    return AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, out_asbd, &size);
}

OSStatus quantap_dac_auhal_find_hal_output(AudioComponent* out) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_find_hal_output(out, &ts)) return ts;
#endif
    return quantap::auhal::findHALOutput(out);
}

OSStatus quantap_dac_auhal_instance_new(
    AudioComponent component, AudioComponentInstance* outUnit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_instance_new(outUnit, &ts)) return ts;
#endif
    if (component == nullptr || outUnit == nullptr) return illegalNullUnit();
    *outUnit = nullptr;
    return AudioComponentInstanceNew(component, outUnit);
}

OSStatus quantap_dac_auhal_enable_output_io(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_enable_output_io(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    UInt32 enable = 1;
    return AudioUnitSetProperty(
        unit,
        kAudioOutputUnitProperty_EnableIO,
        kAudioUnitScope_Output,
        0,
        &enable,
        static_cast<UInt32>(sizeof(enable)));
}

OSStatus quantap_dac_auhal_set_current_device(AudioUnit unit, AudioDeviceID device) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_set_current_device(unit, device, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    AudioDeviceID value = device;
    return AudioUnitSetProperty(
        unit,
        kAudioOutputUnitProperty_CurrentDevice,
        kAudioUnitScope_Global,
        0,
        &value,
        static_cast<UInt32>(sizeof(value)));
}

OSStatus quantap_dac_auhal_set_max_frames_per_slice(AudioUnit unit, UInt32 maxFrames) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_set_max_frames_per_slice(unit, maxFrames, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    UInt32 value = maxFrames;
    return AudioUnitSetProperty(
        unit,
        kAudioUnitProperty_MaximumFramesPerSlice,
        kAudioUnitScope_Global,
        0,
        &value,
        static_cast<UInt32>(sizeof(value)));
}

OSStatus quantap_dac_auhal_register_render_callback(
    AudioUnit unit, AURenderCallback callback, void* refCon) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_register_render_callback(unit, callback, refCon, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    AURenderCallbackStruct cb{callback, refCon};
    return AudioUnitSetProperty(
        unit,
        kAudioUnitProperty_SetRenderCallback,
        kAudioUnitScope_Input,
        0,
        &cb,
        static_cast<UInt32>(sizeof(cb)));
}

OSStatus quantap_dac_auhal_dispose(AudioUnit unit) {
#if QUANTAP_TEST_HOOKS
    OSStatus ts;
    if (quantap_dac_auhal_test_dispose(unit, &ts)) return ts;
#endif
    if (unit == nullptr) return illegalNullUnit();
    return AudioComponentInstanceDispose(unit);
}

int quantap_dac_integer_client_candidates(
    const AudioStreamBasicDescription* physical,
    double rate,
    AudioStreamBasicDescription* out,
    int cap) {
    if (physical == nullptr || out == nullptr || cap <= 0) return 0;
    if (!integerClientLayout(*physical)) return 0;
    AudioStreamBasicDescription base = *physical;
    base.mSampleRate = rate;
    int count = 0;
    if (count < cap) out[count++] = base;
    const bool planar = (base.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const int channels = static_cast<int>(base.mChannelsPerFrame) > 0
                             ? static_cast<int>(base.mChannelsPerFrame)
                             : 1;
    AudioStreamBasicDescription twin = base;
    if (planar) {
        twin.mFormatFlags &= ~kAudioFormatFlagIsNonInterleaved;
        twin.mBytesPerFrame = base.mBytesPerFrame * static_cast<UInt32>(channels);
        twin.mBytesPerPacket = twin.mBytesPerFrame;
    } else {
        twin.mFormatFlags |= kAudioFormatFlagIsNonInterleaved;
        const UInt32 container = static_cast<UInt32>(static_cast<int>(base.mBytesPerFrame) / channels);
        twin.mBytesPerFrame = container;
        twin.mBytesPerPacket = container;
    }
    if (twin.mBytesPerFrame > 0 && count < cap) out[count++] = twin;
    return count;
}

void quantap_dac_auhal_apply_input_client(
    AudioUnit unit,
    double clock,
    int wantInteger,
    const AudioStreamBasicDescription* physical,
    QuantapDACInputClientResult* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    if (unit == nullptr) {
        out->status = illegalNullUnit();
        return;
    }
    AudioStreamBasicDescription client;
    floatInputClient(clock, &client);
    if (wantInteger != 0 && physical != nullptr && physicalMatchesClock(*physical, clock)) {
        out->triedInteger = 1;
        AudioStreamBasicDescription candidates[2];
        const int count = quantap_dac_integer_client_candidates(physical, clock, candidates, 2);
        int found = 0;
        OSStatus status = noErr;
        for (int i = 0; i < count; ++i) {
            status = quantap_dac_auhal_set_stream_format_input(unit, &candidates[i]);
            if (status == noErr) {
                client = candidates[i];
                found = 1;
                break;
            }
        }
        if (found == 0) {
            floatInputClient(clock, &client);
            status = quantap_dac_auhal_set_stream_format_input(unit, &client);
        }
        out->status = status;
        out->client = client;
        return;
    }
    out->status = quantap_dac_auhal_set_stream_format_input(unit, &client);
    out->client = client;
}

} // extern "C"
