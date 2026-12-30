#include "HALPortVolumeTargets.hpp"

#include "DACAUHALBridgeVolume.h"
#include "HALPropertyBridge.h"
#include "PolicyTables.h"

#include <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace quantap {
namespace control {

namespace {

constexpr uint32_t kGlobalScope = kAudioObjectPropertyScopeGlobal;
constexpr uint32_t kOutputScope = kAudioDevicePropertyScopeOutput;
constexpr uint32_t kMainElement = kAudioObjectPropertyElementMain;
constexpr uint32_t kMaxControlListCount = 4096;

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
        static_cast<uint32_t>(out->volumeCount + 1), quantapDACVolumeTargetCap);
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
    const int32_t fit = quantap_hal_port_target_list_status(
        static_cast<uint32_t>(out->muteCount + 1), quantapDACVolumeTargetCap);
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

struct OutputControlEntry {
    uint32_t object = 0;
    uint32_t element = 0;
};

int32_t readControlList(uint32_t device, std::vector<uint32_t>& controls) {
    uint32_t totalCount = 0;
    int32_t st = getObjectIDs(device, kAudioObjectPropertyControlList, nullptr, 0, &totalCount);
    if (st != 0 || totalCount == 0) {
        controls.clear();
        return st;
    }
    const uint32_t cap = std::min(totalCount, kMaxControlListCount);
    controls.resize(cap);
    uint32_t size = cap * static_cast<uint32_t>(sizeof(uint32_t));
    st = quantap_hal_get_property_data(
        device, kAudioObjectPropertyControlList, kGlobalScope, kMainElement, controls.data(), &size);
    if (st != 0) {
        controls.clear();
        return st;
    }
    controls.resize(std::min(cap, size / static_cast<uint32_t>(sizeof(uint32_t))));
    return 0;
}

void sortOutputControlsByElement(std::vector<OutputControlEntry>& entries) {
    // Stable sort keeps master (0) and main stereo pair (1, 2) inside the target cap on high-channel interfaces.
    std::stable_sort(entries.begin(), entries.end(), [](const OutputControlEntry& a, const OutputControlEntry& b) {
        return a.element < b.element;
    });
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
    std::vector<uint32_t> controls;
    const int32_t st = readControlList(device, controls);
    if (st != 0) {
        return st;
    }
    std::vector<OutputControlEntry> volumeControls;
    std::vector<OutputControlEntry> muteControls;
    std::vector<OutputControlEntry> panControls;
    for (uint32_t control : controls) {
        uint32_t classID = 0;
        if (getClassID(control, &classID) != 0) {
            continue;
        }
        if (classID != kAudioVolumeControlClassID &&
            classID != kAudioMuteControlClassID &&
            classID != kAudioStereoPanControlClassID) {
            continue;
        }
        uint32_t scope = kGlobalScope;
        getScopeElement(control, kAudioControlPropertyScope, &scope);
        if (scope == kAudioDevicePropertyScopeInput) {
            continue;
        }
        if (classID == kAudioVolumeControlClassID) {
            volumeControls.push_back(OutputControlEntry{control, controlElement(control)});
        } else if (classID == kAudioMuteControlClassID) {
            muteControls.push_back(OutputControlEntry{control, controlElement(control)});
        } else {
            panControls.push_back(OutputControlEntry{control, controlElement(control)});
        }
    }
    if (!panControls.empty()) {
        sortOutputControlsByElement(panControls);
        next.panObject = panControls.front().object;
    }
    auto forEachSettableElement = [&](AudioObjectPropertySelector selector, auto&& fn) {
        const uint32_t elements[] = {kMainElement, 1, 2};
        for (uint32_t element : elements) {
            if (isSettable(device, selector, kOutputScope, element) != 0) {
                if (fn(element) != 0) {
                    break;
                }
            }
        }
    };

    sortOutputControlsByElement(volumeControls);
    for (const auto& entry : volumeControls) {
        if (appendVolumeTarget(&next, entry.object, kGlobalScope, entry.element) != 0) {
            break;
        }
    }
    if (next.volumeCount == 0) {
        forEachSettableElement(kAudioDevicePropertyVolumeScalar, [&](uint32_t element) {
            const int32_t res = appendVolumeTarget(&next, device, kOutputScope, element);
            if (res == 0) {
                QuantapVolumeTarget& t = next.volume[next.volumeCount - 1];
                t.scalarSel = kAudioDevicePropertyVolumeScalar;
                t.dbSel = kAudioDevicePropertyVolumeDecibels;
            }
            return res;
        });
    }
    sortOutputControlsByElement(muteControls);
    for (const auto& entry : muteControls) {
        if (appendMuteTarget(&next, entry.object, kGlobalScope, entry.element) != 0) {
            break;
        }
    }
    if (next.muteCount == 0) {
        forEachSettableElement(kAudioDevicePropertyMute, [&](uint32_t element) {
            return appendMuteTarget(&next, device, kOutputScope, element);
        });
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
