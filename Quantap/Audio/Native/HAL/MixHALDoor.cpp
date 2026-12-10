#include "MixHALDoor.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALNominal.hpp"
#include "AudioHALProperty.hpp"

#include <CoreAudio/AudioHardware.h>

#include <algorithm>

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
    return quantap::hal::getUInt32(
        kAudioObjectSystemObject, selector, kAudioObjectPropertyScopeGlobal, out_device);
}

extern "C" int32_t quantap_mix_hal_set_default_device(uint32_t selector, uint32_t device) {
    if (device == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    return quantap::hal::setUInt32(
        kAudioObjectSystemObject, selector, kAudioObjectPropertyScopeGlobal, device);
}

extern "C" int32_t quantap_mix_hal_get_transport_type(uint32_t device, uint32_t* out_transport) {
    return quantap::hal::getUInt32(
        device, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, out_transport);
}

extern "C" int32_t quantap_mix_hal_copy_device_name(uint32_t device, char* out, uint32_t out_cap) {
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
    out->sampleRate = asbd.mSampleRate;
    out->formatID = asbd.mFormatID;
    out->formatFlags = asbd.mFormatFlags;
    out->bytesPerPacket = asbd.mBytesPerPacket;
    out->framesPerPacket = asbd.mFramesPerPacket;
    out->bytesPerFrame = asbd.mBytesPerFrame;
    out->channelsPerFrame = asbd.mChannelsPerFrame;
    out->bitsPerChannel = asbd.mBitsPerChannel;
    out->reserved = asbd.mReserved;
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
    return quantap::hal::copyAudioValueRanges(
        device,
        kAudioDevicePropertyAvailableNominalSampleRates,
        kAudioObjectPropertyScopeGlobal,
        out,
        cap,
        out_count);
}

extern "C" int32_t quantap_mix_hal_copy_device_ids(
    uint32_t* out, uint32_t cap, uint32_t* out_count) {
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

constexpr int kMapSlots = 8;
constexpr int kSetLogCap = 16;

struct MapSlot {
    uint32_t device = 0;
    double rate = 0;
    int used = 0;
};

int gMixHALTestOn = 0;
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
    }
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
