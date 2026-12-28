#pragma once

#include <AudioToolbox/AudioToolbox.h>

/// Shared HALOutput FindNext body for DACAUHALBridge mint.
namespace quantap {
namespace auhal {

inline AudioComponentDescription halOutputDescription() {
    return AudioComponentDescription{
        kAudioUnitType_Output,
        kAudioUnitSubType_HALOutput,
        kAudioUnitManufacturer_Apple,
        0,
        0};
}

inline OSStatus findHALOutput(AudioComponent* out) {
    if (out == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    *out = nullptr;
    AudioComponentDescription desc = halOutputDescription();
    *out = AudioComponentFindNext(nullptr, &desc);
    if (*out == nullptr) {
        return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    }
    return noErr;
}

} // namespace auhal
} // namespace quantap
