#include "LocalDACProgramInternal.hpp"

#include "AudioHALProperty.hpp"
#include "HALPropertyDoor.h"
#include "LocalDACProgramTest.h"
#include "MixHALDoor.h"
#include "TapHALDoor.h"

#include <CoreAudio/AudioHardware.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>
#include "FixedText.hpp"

namespace quantap {
namespace dacprog {

struct Script {
    int enabled = 0;
    int hasNominal = 0;
    double nominal = 0;
    int hasPhysical = 0;
    double physicalHz = 0;
    int physicalBits = 24;
    int loopback = 0;
    int rateCount = 0;
    double rates[16] = {};
    char ops[64] = {};
    int opCount = 0;
    int physicalFollows = 0;
    int physicalAccepts = 0;
    uint32_t bufferFrames = 0;
};

Script gScript{};

namespace {

constexpr int kFormatCap = 96;

int containsBlackhole(const char* text) {
    if (text == nullptr) return 0;
    char buf[256];
    copyCStr(buf, sizeof buf, text);
    for (char* p = buf; *p; ++p) {
        if (*p >= 'A' && *p <= 'Z') *p = static_cast<char>(*p - 'A' + 'a');
    }
    return std::strstr(buf, "blackhole") != nullptr;
}

inline void insertRate(double* list, int* n, int cap, double rate) {
    quantap::hal::insertRate(list, n, cap, rate, quantap_pcm_min_rate());
}

int cmpDouble(const void* a, const void* b) {
    const double da = *static_cast<const double*>(a);
    const double db = *static_cast<const double*>(b);
    if (da < db) return -1;
    if (da > db) return 1;
    return 0;
}

QuantapPhysicalASBD scriptPod() {
    QuantapPhysicalASBD pod{};
    pod.sampleRate = gScript.physicalHz;
    pod.formatID = static_cast<uint32_t>(quantapAudioFormatLinearPCM);
    pod.bitsPerChannel = static_cast<uint32_t>(gScript.physicalBits);
    pod.channelsPerFrame = 2;
    pod.framesPerPacket = 1;
    const int width = gScript.physicalBits <= 16 ? 2 : gScript.physicalBits <= 24 ? 3
                                                                                  : 4;
    pod.bytesPerFrame = static_cast<uint32_t>(width * 2);
    pod.bytesPerPacket = pod.bytesPerFrame;
    return pod;
}

int copyRanged(
    uint32_t stream, uint32_t selector, uint32_t element, QuantapRangedPhysicalFormat* out, int cap) {
    if (out == nullptr || cap <= 0 || stream == 0) return 0;
    AudioObjectPropertyAddress addr{selector, kAudioObjectPropertyScopeGlobal, element};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(stream, &addr, 0, nullptr, &size) != noErr) return 0;
    const int count = static_cast<int>(size / sizeof(AudioStreamRangedDescription));
    if (count <= 0) return 0;
    std::vector<AudioStreamRangedDescription> items(static_cast<size_t>(count));
    UInt32 bytes = static_cast<UInt32>(items.size() * sizeof(AudioStreamRangedDescription));
    if (AudioObjectGetPropertyData(stream, &addr, 0, nullptr, &bytes, items.data()) != noErr) return 0;
    const int got = static_cast<int>(bytes / sizeof(AudioStreamRangedDescription));
    int wrote = 0;
    for (int i = 0; i < got && wrote < cap; ++i) {
        QuantapRangedPhysicalFormat row{};
        row.format = podFromASBD(items[static_cast<size_t>(i)].mFormat);
        row.rateMin = items[static_cast<size_t>(i)].mSampleRateRange.mMinimum;
        row.rateMax = items[static_cast<size_t>(i)].mSampleRateRange.mMaximum;
        out[wrote++] = row;
    }
    return wrote;
}

int copySelector(uint32_t stream, uint32_t selector, QuantapRangedPhysicalFormat* out, int cap) {
    const uint32_t elements[] = {kAudioObjectPropertyElementMain, kAudioObjectPropertyElementWildcard};
    for (uint32_t element : elements) {
        const int n = copyRanged(stream, selector, element, out, cap);
        if (n > 0) return n;
    }
    return 0;
}

} // namespace

void noteOp(char op) {
    if (gScript.opCount + 1 < static_cast<int>(sizeof gScript.ops)) {
        gScript.ops[gScript.opCount++] = op;
        gScript.ops[gScript.opCount] = '\0';
    }
}

int hogOutput(uint32_t device) {
    if (device == 0) return 0;
    int32_t pid = -1;
    if (quantap_usb_hog_get(device, &pid) != noErr) return 0;
    const int32_t self = static_cast<int32_t>(getpid());
    if (pid == self) return 1;
    if (pid > 0) return 0;
    return quantap_usb_hog_set(device, self) == noErr ? 1 : 0;
}

void unhogOutput(uint32_t device) {
    if (device == 0) return;
    int32_t pid = -1;
    if (quantap_usb_hog_get(device, &pid) != noErr) return;
    if (pid != static_cast<int32_t>(getpid())) return;
    (void)quantap_usb_hog_set(device, -1);
}

int loopbackDriver(uint32_t device) {
    if (gScript.enabled) return gScript.loopback;
    if (device == 0) return 0;
    int32_t inCh = 0;
    int32_t outCh = 0;
    quantap_hal_device_stream_channel_count(device, kAudioDevicePropertyScopeInput, &inCh);
    quantap_hal_device_stream_channel_count(device, kAudioDevicePropertyScopeOutput, &outCh);
    if (inCh == 0 && outCh == 0) return 0;
    char name[256];
    char uid[256];
    name[0] = '\0';
    uid[0] = '\0';
    quantap_mix_hal_copy_device_name(device, name, sizeof name);
    quantap::hal::copyCFString(device, kAudioDevicePropertyDeviceUID, uid, sizeof uid);
    return containsBlackhole(name) || containsBlackhole(uid);
}

int copyOutputStreams(uint32_t device, uint32_t* out, int cap) {
    if (gScript.enabled) {
        if (out != nullptr && cap > 0) out[0] = 1;
        return cap > 0 ? 1 : 0;
    }
    if (device == 0 || cap <= 0) return 0;
    uint32_t count = 0;
    if (quantap_mix_hal_copy_stream_ids(
            device, kAudioDevicePropertyScopeOutput, out, static_cast<uint32_t>(cap), &count) != noErr) {
        return 0;
    }
    if (static_cast<int>(count) > cap) return cap;
    return static_cast<int>(count);
}

int32_t getStreamPhysical(uint32_t stream, QuantapPhysicalASBD* out) {
    if (out == nullptr) return kAudioHardwareIllegalOperationError;
    if (gScript.enabled) {
        if (!gScript.hasPhysical) return kAudioHardwareUnknownPropertyError;
        *out = scriptPod();
        return noErr;
    }
    return quantap_usb_get_stream_physical_format(stream, out);
}

int32_t setStreamPhysical(uint32_t stream, const QuantapPhysicalASBD* format) {
    if (gScript.enabled) {
        (void)stream;
        noteOp('P');
        if ((gScript.physicalFollows || gScript.physicalAccepts) && format != nullptr) {
            gScript.hasPhysical = 1;
            gScript.physicalHz = format->sampleRate;
            if (gScript.physicalAccepts) gScript.physicalBits = static_cast<int>(format->bitsPerChannel);
        }
        return noErr;
    }
    return quantap_usb_set_stream_physical_format(stream, format);
}

int32_t setNominalRate(uint32_t device, double rate) {
    if (gScript.enabled) {
        (void)device;
        noteOp('N');
        gScript.nominal = rate;
        gScript.hasNominal = 1;
        if (gScript.physicalFollows) {
            gScript.hasPhysical = 1;
            gScript.physicalHz = rate;
        }
        return noErr;
    }
    return quantap_usb_set_nominal_sample_rate(device, rate);
}

void setOutputBuffer(uint32_t device, double rate) {
    if (device == 0 || !(rate >= quantap_pcm_min_rate())) return;
    const uint32_t frames = quantap_tap_hal_buffer_frames(rate);
    if (gScript.enabled) {
        gScript.bufferFrames = frames;
        return;
    }
    uint32_t current = 0;
    if (quantap_tap_get_buffer_frame_size(device, &current) == noErr && current == frames) return;
    (void)quantap_tap_set_buffer_frame_size(device, frames);
}

int readNominal(uint32_t device, double* out) {
    if (out == nullptr) return 0;
    if (gScript.enabled) {
        if (!gScript.hasNominal || !(gScript.nominal >= quantap_pcm_min_rate())) return 0;
        *out = gScript.nominal;
        return 1;
    }
    double rate = 0;
    if (quantap_mix_hal_get_nominal_sample_rate(device, &rate) != noErr) return 0;
    if (!(rate >= quantap_pcm_min_rate())) return 0;
    *out = rate;
    return 1;
}

int readFirstPhysical(uint32_t device, QuantapPhysicalASBD* out) {
    if (out == nullptr) return 0;
    std::memset(out, 0, sizeof(*out));
    if (gScript.enabled) {
        if (!gScript.hasPhysical) return 0;
        *out = scriptPod();
        return 1;
    }
    uint32_t streams[8];
    const int n = copyOutputStreams(device, streams, 8);
    for (int i = 0; i < n; ++i) {
        if (getStreamPhysical(streams[i], out) == noErr) return 1;
    }
    return 0;
}

int copyStreamFormats(uint32_t stream, QuantapRangedPhysicalFormat* out, int cap) {
    if (gScript.enabled || out == nullptr || cap <= 0 || stream == 0) return 0;
    int wrote = 0;
    const uint32_t selectors[] = {
        kAudioStreamPropertyAvailablePhysicalFormats, kAudioStreamPropertyAvailableVirtualFormats};
    for (uint32_t selector : selectors) {
        if (wrote >= cap) break;
        wrote += copySelector(stream, selector, out + wrote, cap - wrote);
    }
    return wrote;
}

int copyDeviceFormats(uint32_t device, QuantapRangedPhysicalFormat* out, int cap) {
    if (gScript.enabled || out == nullptr || cap <= 0) return 0;
    uint32_t streams[8];
    const int n = copyOutputStreams(device, streams, 8);
    int wrote = 0;
    const uint32_t selectors[] = {
        kAudioStreamPropertyAvailablePhysicalFormats, kAudioStreamPropertyAvailableVirtualFormats};
    for (int s = 0; s < n && wrote < cap; ++s) {
        for (uint32_t selector : selectors) {
            if (wrote >= cap) break;
            wrote += copySelector(streams[s], selector, out + wrote, cap - wrote);
        }
    }
    return wrote;
}

int copyNominalRates(uint32_t device, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    int n = 0;
    if (gScript.enabled) {
        for (int i = 0; i < gScript.rateCount; ++i) insertRate(out, &n, cap, gScript.rates[i]);
        if (n > 1) std::qsort(out, static_cast<size_t>(n), sizeof(double), cmpDouble);
        return n;
    }
    AudioValueRange ranges[32];
    uint32_t rangeCount = 0;
    quantap_mix_hal_copy_available_nominal_rate_ranges(device, ranges, 32, &rangeCount);
    if (rangeCount > 32) rangeCount = 32;
    for (uint32_t i = 0; i < rangeCount; ++i) {
        double grid[16];
        const int gn = quantap_usb_rates_in_range(ranges[i].mMinimum, ranges[i].mMaximum, grid, 16);
        const int use = gn < 16 ? gn : 16;
        for (int g = 0; g < use; ++g) insertRate(out, &n, cap, grid[g]);
    }
    QuantapRangedPhysicalFormat formats[kFormatCap];
    const int fn = copyDeviceFormats(device, formats, kFormatCap);
    for (int i = 0; i < fn; ++i) {
        if (formats[i].format.sampleRate >= quantap_pcm_min_rate()) {
            insertRate(out, &n, cap, formats[i].format.sampleRate);
        }
        double grid[16];
        const int gn = quantap_usb_rates_in_range(formats[i].rateMin, formats[i].rateMax, grid, 16);
        const int use = gn < 16 ? gn : 16;
        for (int g = 0; g < use; ++g) insertRate(out, &n, cap, grid[g]);
    }
    uint32_t transport = 0;
    if (quantap_mix_hal_get_transport_type(device, &transport) == noErr &&
        transport == kAudioDeviceTransportTypeUSB) {
        double usb[16];
        const int usbCount = quantap_usb_pcm_rates(usb, 16);
        for (int i = 0; i < usbCount; ++i) insertRate(out, &n, cap, usb[i]);
    }
    if (n > 1) std::qsort(out, static_cast<size_t>(n), sizeof(double), cmpDouble);
    return n;
}

} // namespace dacprog
} // namespace quantap

#if QUANTAP_TEST_HOOKS

void quantap_local_dac_program_test_reset(void) {
    quantap::dacprog::gScript = {};
    quantap_local_dac_program_test_reset_skip();
}

void quantap_local_dac_program_test_enable(int on) {
    quantap::dacprog::gScript.enabled = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_nominal(int has, double hz) {
    quantap::dacprog::gScript.hasNominal = has ? 1 : 0;
    quantap::dacprog::gScript.nominal = hz;
}

void quantap_local_dac_program_test_set_physical(int has, double hz, int bits) {
    quantap::dacprog::gScript.hasPhysical = has ? 1 : 0;
    quantap::dacprog::gScript.physicalHz = hz;
    quantap::dacprog::gScript.physicalBits = bits;
}

void quantap_local_dac_program_test_set_rates(const double* rates, int count) {
    quantap::dacprog::gScript.rateCount = 0;
    if (rates == nullptr || count <= 0) return;
    if (count > 16) count = 16;
    for (int i = 0; i < count; ++i) {
        quantap::dacprog::gScript.rates[i] = rates[i];
    }
    quantap::dacprog::gScript.rateCount = count;
}

void quantap_local_dac_program_test_set_loopback(int on) {
    quantap::dacprog::gScript.loopback = on ? 1 : 0;
}

void quantap_local_dac_program_test_copy_ops(char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    copyCStr(out, static_cast<size_t>(cap), quantap::dacprog::gScript.ops);
}

void quantap_local_dac_program_test_set_physical_follows_nominal(int on) {
    quantap::dacprog::gScript.physicalFollows = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_physical_accepts_set(int on) {
    quantap::dacprog::gScript.physicalAccepts = on ? 1 : 0;
}

void quantap_local_dac_program_test_copy_buffer_frames(uint32_t* frames) {
    if (frames == nullptr) return;
    *frames = quantap::dacprog::gScript.bufferFrames;
}

#endif
