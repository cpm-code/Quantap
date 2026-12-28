#include "MixHALBridge.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALNominal.hpp"
#include "AudioHALProperty.hpp"
#include "HALPropertyBridge.h"

#include <CoreAudio/AudioHardware.h>

#include <algorithm>
#include <cstdio>

#if QUANTAP_TEST_HOOKS
#include "AudioDeadlineShared.h"
#include "PolicyTables.h"

int gMixHALTestOn = 0;
uint32_t gTestDefault = 0;
int gTestDefaultSetFails = 0;
int gTestDefaultGetFails = 0;
int gTestCopyDeviceIDsFails = 0;
double gTestRangeLo = 0;
double gTestRangeHi = 0;
int gTestTransportGetFails = 0;
int gTestNameCopyFails = 0;
int gTestChannelGetFails = 0;

constexpr int kMapSlots = 8;
constexpr int kSetLogCap = 16;

struct MapSlot {
    uint32_t device = 0;
    double rate = 0;
    int used = 0;
    int channelGetFails = 0;
    int32_t inChannels = -1;
    int32_t outChannels = -1;
    char name[128] = {};
};

MapSlot gMap[kMapSlots]{};
int gSetLogCount = 0;
uint32_t gSetLogDev[kSetLogCap]{};
double gSetLogRate[kSetLogCap]{};

MapSlot* findSlot(uint32_t device) {
    for (auto& slot : gMap) {
        if (slot.used != 0 && slot.device == device) {
            return &slot;
        }
    }
    return nullptr;
}

MapSlot* claimSlot(uint32_t device) {
    MapSlot* existing = findSlot(device);
    if (existing != nullptr) {
        return existing;
    }
    for (auto& slot : gMap) {
        if (slot.used == 0) {
            slot.used = 1;
            slot.device = device;
            return &slot;
        }
    }
    return nullptr;
}

void appendSetLog(uint32_t device, double rate) {
    if (gSetLogCount < kSetLogCap) {
        gSetLogDev[gSetLogCount] = device;
        gSetLogRate[gSetLogCount] = rate;
    }
    gSetLogCount += 1;
}
#endif

extern "C" int32_t quantap_mix_dump_set_nominal_sample_rate(uint32_t device, double rate) {
    return quantap::hal::setNominalSampleRate(device, rate);
}

extern "C" int32_t quantap_mix_hal_get_nominal_sample_rate(uint32_t device, double* out_rate) {
    return quantap::hal::getNominalSampleRate(device, out_rate);
}

extern "C" double quantap_mix_hal_hop_buffer_rate(double have, double want) {
    const double minR = quantap_pcm_min_rate();
    const double to = quantap_sanitized_rate(want, minR);
    if (to < minR) {
        return to;
    }
    const double from = quantap_sanitized_rate(have, minR);
    if (from < minR) {
        return to;
    }
    return std::max(from, to);
}

extern "C" int32_t quantap_mix_hal_get_default_device(uint32_t selector, uint32_t* out_device) {
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        if (out_device == nullptr) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        if (gTestDefaultGetFails != 0) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        *out_device = gTestDefault;
        return noErr;
    }
#endif
    return quantap::hal::getUInt32(
        kAudioObjectSystemObject, selector, kAudioObjectPropertyScopeGlobal, out_device);
}

extern "C" int32_t quantap_mix_hal_set_default_device(uint32_t selector, uint32_t device) {
    if (device == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        if (gTestDefaultSetFails != 0) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        gTestDefault = device;
        return noErr;
    }
#endif
    return quantap::hal::setUInt32(
        kAudioObjectSystemObject, selector, kAudioObjectPropertyScopeGlobal, device);
}

extern "C" int32_t quantap_mix_hal_get_transport_type(uint32_t device, uint32_t* out_transport) {
    if (out_transport == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        if (gTestTransportGetFails != 0) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        if (findSlot(device) != nullptr) {
            *out_transport = kAudioDeviceTransportTypeVirtual;
            return noErr;
        }
    }
#endif
    return quantap::hal::getUInt32(
        device, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, out_transport);
}

extern "C" int32_t quantap_mix_hal_copy_device_name(uint32_t device, char* out, uint32_t out_cap) {
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0 && gTestNameCopyFails != 0) {
        if (out != nullptr && out_cap > 0) {
            out[0] = '\0';
        }
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
#endif
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        const MapSlot* slot = findSlot(device);
        if (slot != nullptr) {
            if (out == nullptr || out_cap == 0) {
                return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
            }
            std::snprintf(out, out_cap, "%s", slot->name[0] != '\0' ? slot->name : "Test Device");
            return noErr;
        }
    }
#endif
    return quantap::hal::copyCFString(device, kAudioObjectPropertyName, out, out_cap);
}

extern "C" int32_t quantap_mix_hal_get_stream_format(
    uint32_t device, uint32_t scope, QuantapPhysicalASBD* out) {
    if (out == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    AudioStreamBasicDescription asbd{};
    const int32_t status = quantap::hal::getASBD(
        device, kAudioDevicePropertyStreamFormat, scope, &asbd);
    if (status != noErr) return status;
    *out = quantap::hal::podFromASBD(asbd);
    return status;
}

extern "C" int32_t quantap_mix_hal_copy_stream_ids(
    uint32_t device,
    uint32_t scope,
    uint32_t* out,
    uint32_t cap,
    uint32_t* out_count) {
    return quantap::hal::copyObjectIDs(device, kAudioDevicePropertyStreams, scope, out, cap, out_count);
}

extern "C" int32_t quantap_mix_hal_copy_available_nominal_rate_ranges(
    uint32_t device,
    AudioValueRange* out,
    uint32_t cap,
    uint32_t* out_count) {
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        if (out_count == nullptr || (cap > 0 && out == nullptr)) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        if (findSlot(device) == nullptr) {
            return static_cast<int32_t>(kAudioHardwareBadObjectError);
        }
        if (gTestRangeLo > 0 && gTestRangeHi > 0 && cap > 0) {
            out[0].mMinimum = gTestRangeLo;
            out[0].mMaximum = gTestRangeHi;
            *out_count = 1;
            return noErr;
        }
        const uint32_t n = cap < static_cast<uint32_t>(kPCMRateCount) ? cap
                                                                      : static_cast<uint32_t>(kPCMRateCount);
        for (uint32_t i = 0; i < n; ++i) {
            out[i].mMinimum = kPCMRates[i];
            out[i].mMaximum = kPCMRates[i];
        }
        *out_count = n;
        return noErr;
    }
#endif
    return quantap::hal::copyAudioValueRanges(
        device,
        kAudioDevicePropertyAvailableNominalSampleRates,
        kAudioObjectPropertyScopeGlobal,
        out,
        cap,
        out_count);
}

extern "C" int32_t quantap_mix_hal_device_channel_count(
    uint32_t device, uint32_t scope, int32_t* out_count) {
    if (out_count == nullptr) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    *out_count = 0;
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0 && gTestChannelGetFails != 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (gMixHALTestOn != 0) {
        if (MapSlot* slot = findSlot(device); slot != nullptr) {
            if (slot->channelGetFails != 0) {
                return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
            }
            if (slot->inChannels >= 0 && slot->outChannels >= 0) {
                *out_count = scope == kAudioObjectPropertyScopeInput ? slot->inChannels
                                                                     : slot->outChannels;
                return noErr;
            }
            const int32_t live = quantap_hal_device_stream_channel_count(device, scope, out_count);
            if (live != noErr) {
                *out_count = 0;
            }
            return noErr;
        }
    }
#endif
    return quantap_hal_device_stream_channel_count(device, scope, out_count);
}

extern "C" int32_t quantap_mix_hal_copy_device_ids(
    uint32_t* out, uint32_t cap, uint32_t* out_count) {
#if QUANTAP_TEST_HOOKS
    if (gMixHALTestOn != 0) {
        if (out_count == nullptr || (cap > 0 && out == nullptr)) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        if (gTestCopyDeviceIDsFails != 0) {
            return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        }
        uint32_t n = 0;
        for (const auto& slot : gMap) {
            if (slot.used != 0 && n < cap) {
                out[n++] = slot.device;
            }
        }
        *out_count = n;
        return noErr;
    }
#endif
    return quantap::hal::copyObjectIDs(
        kAudioObjectSystemObject,
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        out,
        cap,
        out_count);
}

#if QUANTAP_TEST_HOOKS

#include "AudioHALNominalTest.h"

namespace {

} // namespace

extern "C" int quantap_mix_hal_test_try_set(uint32_t device, double rate, int32_t* status) {
    if (status == nullptr) {
        return 0;
    }
    if (gMixHALTestOn == 0) {
        return 0;
    }
    MapSlot* slot = claimSlot(device);
    if (slot == nullptr) {
        *status = static_cast<int32_t>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    slot->rate = rate;
    appendSetLog(device, rate);
    *status = noErr;
    return 1;
}

extern "C" int quantap_mix_hal_test_try_get(uint32_t device, double* out_rate, int32_t* status) {
    if (status == nullptr) {
        return 0;
    }
    if (gMixHALTestOn == 0) {
        return 0;
    }
    const MapSlot* slot = findSlot(device);
    if (slot == nullptr) {
        *status = static_cast<int32_t>(kAudioHardwareBadObjectError);
        return 1;
    }
    if (out_rate != nullptr) {
        *out_rate = slot->rate;
    }
    *status = noErr;
    return 1;
}

extern "C" void quantap_mix_hal_test_enable(int on) {
    gMixHALTestOn = on != 0 ? 1 : 0;
    if (gMixHALTestOn == 0) {
        for (auto& slot : gMap) {
            slot = {};
        }
        gSetLogCount = 0;
        gTestDefault = 0;
        gTestDefaultSetFails = 0;
        gTestDefaultGetFails = 0;
        gTestCopyDeviceIDsFails = 0;
        gTestRangeLo = 0;
        gTestRangeHi = 0;
        gTestTransportGetFails = 0;
        gTestNameCopyFails = 0;
        gTestChannelGetFails = 0;
    }
}

extern "C" int quantap_mix_hal_test_is_on(void) {
    return gMixHALTestOn;
}

extern "C" void quantap_mix_hal_test_set_default(uint32_t device) {
    gTestDefault = device;
}

extern "C" void quantap_mix_hal_test_set_default_fails(int on) {
    gTestDefaultSetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_default_get_fails(int on) {
    gTestDefaultGetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_copy_device_ids_fails(int on) {
    gTestCopyDeviceIDsFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_rate_range(double lo, double hi) {
    gTestRangeLo = lo;
    gTestRangeHi = hi;
}

extern "C" void quantap_mix_hal_test_set_transport_get_fails(int on) {
    gTestTransportGetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_name_copy_fails(int on) {
    gTestNameCopyFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_channel_get_fails(int on) {
    gTestChannelGetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_channel_get_fails_for(uint32_t device, int on) {
    if (gMixHALTestOn == 0) {
        quantap_mix_hal_test_enable(1);
    }
    MapSlot* slot = claimSlot(device);
    if (slot == nullptr) {
        return;
    }
    slot->channelGetFails = on != 0 ? 1 : 0;
}

extern "C" void quantap_mix_hal_test_set_channels(uint32_t device, int32_t inChannels, int32_t outChannels) {
    if (gMixHALTestOn == 0) {
        quantap_mix_hal_test_enable(1);
    }
    MapSlot* slot = claimSlot(device);
    if (slot == nullptr) {
        return;
    }
    slot->inChannels = inChannels;
    slot->outChannels = outChannels;
}

extern "C" int32_t quantap_mix_hal_test_set(uint32_t device, double rate) {
    int32_t status = 0;
    if (gMixHALTestOn == 0) {
        quantap_mix_hal_test_enable(1);
    }
    if (quantap_mix_hal_test_try_set(device, rate, &status) == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return status;
}

extern "C" void quantap_mix_hal_test_set_name(uint32_t device, const char* name) {
    if (gMixHALTestOn == 0) {
        quantap_mix_hal_test_enable(1);
    }
    MapSlot* slot = claimSlot(device);
    if (slot == nullptr) {
        return;
    }
    slot->name[0] = '\0';
    if (name != nullptr) {
        std::snprintf(slot->name, sizeof(slot->name), "%s", name);
    }
}

extern "C" int quantap_mix_hal_test_copy_sets(uint32_t* devs, double* rates, int cap) {
    const int n = gSetLogCount < kSetLogCap ? gSetLogCount : kSetLogCap;
    const int use = n < cap ? n : cap;
    for (int i = 0; i < use; ++i) {
        if (devs != nullptr) {
            devs[i] = gSetLogDev[i];
        }
        if (rates != nullptr) {
            rates[i] = gSetLogRate[i];
        }
    }
    return n;
}

#endif /* QUANTAP_TEST_HOOKS */
