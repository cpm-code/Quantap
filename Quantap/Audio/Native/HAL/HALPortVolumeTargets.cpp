#include "HALPortVolumeTargets.hpp"

#include "DACAUHALDoorVolume.h"
#include "HALPropertyDoor.h"
#include "PolicyTables.h"

#include <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <cstring>

namespace quantap {
namespace control {

namespace {

constexpr uint32_t kGlobalScope = kAudioObjectPropertyScopeGlobal;
constexpr uint32_t kOutputScope = kAudioDevicePropertyScopeOutput;
constexpr uint32_t kMainElement = kAudioObjectPropertyElementMain;

int32_t getObjectIDs(uint32_t object, uint32_t selector, uint32_t* out, uint32_t cap, uint32_t* outCount) {
    uint32_t byteSize = 0;
    int32_t st = quantap_hal_get_property_data_size(object, selector, kGlobalScope, kMainElement, &byteSize);
    if (st != 0 || byteSize == 0) {
        if (outCount != nullptr) {
            *outCount = 0;
        }
        return st;
    }
    const uint32_t count = byteSize / static_cast<uint32_t>(sizeof(uint32_t));
    if (out == nullptr || cap == 0) {
        if (outCount != nullptr) {
            *outCount = count;
        }
        return 0;
    }
    st = quantap_hal_port_id_list_copy_status(count, cap);
    if (st != 0) {
        if (outCount != nullptr) {
            *outCount = 0;
        }
        return st;
    }
    uint32_t size = count * static_cast<uint32_t>(sizeof(uint32_t));
    st = quantap_hal_get_property_data(object, selector, kGlobalScope, kMainElement, out, &size);
    if (outCount != nullptr) {
        *outCount = st == 0 ? std::min(cap, size / static_cast<uint32_t>(sizeof(uint32_t))) : 0;
    }
    return st;
}

int32_t getClassID(uint32_t object, uint32_t* outClass) {
    uint32_t size = static_cast<uint32_t>(sizeof(uint32_t));
    return quantap_hal_get_property_data(
        object, kAudioObjectPropertyClass, kGlobalScope, kMainElement, outClass, &size);
}

int32_t getScopeElement(uint32_t object, uint32_t selector, uint32_t* out) {
    uint32_t size = static_cast<uint32_t>(sizeof(uint32_t));
    return quantap_hal_get_property_data(object, selector, kGlobalScope, kMainElement, out, &size);
}

int32_t isSettable(uint32_t object, uint32_t selector, uint32_t scope, uint32_t element) {
    int32_t settable = 0;
    const int32_t st =
        quantap_hal_is_property_settable(object, selector, scope, element, &settable);
    return st == 0 && settable != 0 ? 1 : 0;
}

int32_t appendVolumeTarget(QuantapVolumeTargets* out, uint32_t object, uint32_t scope, uint32_t element) {
    const int32_t fit = quantap_hal_port_target_list_status(
        out->volumeCount + 1, quantapDACVolumeTargetCap);
    if (fit != 0) {
        return fit;
    }
    auto& t = out->volume[out->volumeCount++];
    t.object = object;
    t.scope = scope;
    t.element = element;
    t.scalarSel = kAudioLevelControlPropertyScalarValue;
    t.dbSel = kAudioLevelControlPropertyDecibelValue;
    return 0;
}

int32_t appendMuteTarget(QuantapVolumeTargets* out, uint32_t object, uint32_t scope, uint32_t element) {
    const int32_t fit =
        quantap_hal_port_target_list_status(out->muteCount + 1, quantapDACVolumeTargetCap);
    if (fit != 0) {
        return fit;
    }
    auto& t = out->mute[out->muteCount++];
    t.object = object;
    t.selector = kAudioBooleanControlPropertyValue;
    t.scope = scope;
    t.element = element;
    return 0;
}

uint32_t controlElement(uint32_t object) {
    uint32_t element = kMainElement;
    const int32_t status = getScopeElement(object, kAudioControlPropertyElement, &element);
    return quantap_hal_port_control_element(status, element);
}

} // namespace

int32_t quantap_hal_port_id_list_copy_status(uint32_t count, uint32_t cap) {
    if (cap != 0 && count > cap) {
        return static_cast<int32_t>(kAudioHardwareBadPropertySizeError);
    }
    return 0;
}

int32_t quantap_hal_port_target_list_status(uint32_t count, uint32_t cap) {
    if (count > cap) {
        return static_cast<int32_t>(kAudioHardwareBadPropertySizeError);
    }
    return 0;
}

uint32_t quantap_hal_port_control_element(int32_t readStatus, uint32_t readElement) {
    if (readStatus != 0) {
        return kAudioObjectPropertyElementMain;
    }
    return readElement;
}

int32_t halPortVolumeTargets(uint32_t device, QuantapVolumeTargets* out) {
    if (out == nullptr || device == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    QuantapVolumeTargets next{};
    uint32_t controls[64]{};
    uint32_t count = 0;
    int32_t st = getObjectIDs(device, kAudioObjectPropertyControlList, controls, 64, &count);
    if (st != 0) {
        return st;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t classID = 0;
        if (getClassID(controls[i], &classID) != 0) {
            continue;
        }
        if (classID == kAudioVolumeControlClassID) {
            uint32_t scope = kGlobalScope;
            getScopeElement(controls[i], kAudioControlPropertyScope, &scope);
            if (scope == kAudioDevicePropertyScopeInput) {
                continue;
            }
            const int32_t fit =
                appendVolumeTarget(&next, controls[i], kGlobalScope, controlElement(controls[i]));
            if (fit != 0) {
                return fit;
            }
        }
    }
    if (next.volumeCount == 0) {
        const uint32_t elements[] = {kMainElement, 1, 2};
        for (uint32_t element : elements) {
            if (isSettable(device, kAudioDevicePropertyVolumeScalar, kOutputScope, element) != 0) {
                const int32_t fit = appendVolumeTarget(&next, device, kOutputScope, element);
                if (fit != 0) {
                    return fit;
                }
                QuantapVolumeTarget& t = next.volume[next.volumeCount - 1];
                t.scalarSel = kAudioDevicePropertyVolumeScalar;
                t.dbSel = kAudioDevicePropertyVolumeDecibels;
            }
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t classID = 0;
        if (getClassID(controls[i], &classID) != 0) {
            continue;
        }
        if (classID == kAudioMuteControlClassID) {
            uint32_t scope = kGlobalScope;
            getScopeElement(controls[i], kAudioControlPropertyScope, &scope);
            if (scope == kAudioDevicePropertyScopeInput) {
                continue;
            }
            const int32_t fit =
                appendMuteTarget(&next, controls[i], kGlobalScope, controlElement(controls[i]));
            if (fit != 0) {
                return fit;
            }
        }
    }
    if (next.muteCount == 0) {
        const uint32_t elements[] = {kMainElement, 1, 2};
        for (uint32_t element : elements) {
            if (isSettable(device, kAudioDevicePropertyMute, kOutputScope, element) != 0) {
                const int32_t fit = appendMuteTarget(&next, device, kOutputScope, element);
                if (fit != 0) {
                    return fit;
                }
            }
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t classID = 0;
        if (getClassID(controls[i], &classID) != 0 || classID != kAudioStereoPanControlClassID) {
            continue;
        }
        uint32_t scope = kGlobalScope;
        getScopeElement(controls[i], kAudioControlPropertyScope, &scope);
        if (scope == kAudioDevicePropertyScopeInput) {
            continue;
        }
        next.panObject = controls[i];
        break;
    }
    if (next.panObject == 0 &&
        isSettable(device, kAudioDevicePropertyStereoPan, kOutputScope, kMainElement) != 0) {
        next.hasDevicePan = 1;
    }
    *out = next;
    return 0;
}

} // namespace control
} // namespace quantap
