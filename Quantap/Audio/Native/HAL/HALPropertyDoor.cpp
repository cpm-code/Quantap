#include "HALPropertyDoor.h"
#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "FixedText.hpp"
#include "MixHALDoor.h"
#include "USBPhysicalFormatDoor.h"
#include <CoreAudio/AudioHardware.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" int32_t quantap_hal_has_property(
    uint32_t object, uint32_t selector, uint32_t scope, uint32_t element) {
    return quantap::hal::hasProperty(object, selector, scope, element);
}

extern "C" int32_t quantap_hal_is_property_settable(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    int32_t* out_settable) {
    int settable = 0;
    const int32_t status =
        quantap::hal::isPropertySettable(object, selector, scope, element, &settable);
    if (status == noErr && out_settable != nullptr) {
        *out_settable = settable;
    }
    return status;
}

extern "C" int32_t quantap_hal_get_property_data_size(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    uint32_t* out_byte_size) {
    return quantap::hal::getPropertyDataSize(object, selector, scope, element, out_byte_size);
}

extern "C" int32_t quantap_hal_get_property_data(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    void* out,
    uint32_t* in_out_byte_size) {
    return quantap::hal::getPropertyData(
        object, selector, scope, element, out, in_out_byte_size);
}

extern "C" int32_t quantap_hal_set_property_data(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    const void* data,
    uint32_t byte_size) {
    return quantap::hal::setPropertyData(object, selector, scope, element, data, byte_size);
}

extern "C" int32_t quantap_hal_device_stream_channel_count(
    uint32_t device, uint32_t scope, int32_t* out_count) {
    return quantap::hal::deviceStreamChannelCount(device, scope, out_count);
}

namespace {

constexpr int kRateCap = 96;
constexpr int kStreamCap = 16;
constexpr int kRangeCap = 32;
constexpr int kFormatCap = 96;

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

int mergeRates(const double* rates, int rateCount, int expandUSB, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    double tmp[kRateCap];
    int n = 0;
    if (rates != nullptr) {
        const int use = std::max(rateCount, 0);
        for (int i = 0; i < use; ++i) insertRate(tmp, &n, kRateCap, rates[i]);
    }
    if (expandUSB != 0) {
        double usb[16];
        const int usbCount = quantap_usb_pcm_rates(usb, 16);
        for (int i = 0; i < usbCount; ++i) insertRate(tmp, &n, kRateCap, usb[i]);
    }
    if (n > 1) std::qsort(tmp, static_cast<size_t>(n), sizeof(double), cmpDouble);
    const int wrote = std::min(n, cap);
    if (wrote > 0) std::copy_n(tmp, wrote, out);
    return wrote;
}

int copyRangedFormats(
    uint32_t stream,
    uint32_t selector,
    uint32_t element,
    AudioStreamRangedDescription* out,
    int cap) {
    if (out == nullptr || cap <= 0 || stream == 0) return 0;
    uint32_t size = 0;
    if (quantap_hal_get_property_data_size(
            stream, selector, kAudioObjectPropertyScopeGlobal, element, &size) != noErr) {
        return 0;
    }
    const int count = static_cast<int>(size / sizeof(AudioStreamRangedDescription));
    if (count <= 0) return 0;
    std::vector<AudioStreamRangedDescription> items(static_cast<size_t>(count));
    uint32_t bytes = static_cast<uint32_t>(items.size() * sizeof(AudioStreamRangedDescription));
    if (quantap_hal_get_property_data(
            stream,
            selector,
            kAudioObjectPropertyScopeGlobal,
            element,
            items.data(),
            &bytes) != noErr) {
        return 0;
    }
    const int got = static_cast<int>(bytes / sizeof(AudioStreamRangedDescription));
    int wrote = 0;
    for (int i = 0; i < got && wrote < cap; ++i) {
        out[wrote++] = items[static_cast<size_t>(i)];
    }
    return wrote;
}

int copyStreamFormats(
    uint32_t stream, uint32_t selector, AudioStreamRangedDescription* out, int cap) {
    const uint32_t elements[] = {
        kAudioObjectPropertyElementMain, kAudioObjectPropertyElementWildcard};
    for (uint32_t element : elements) {
        const int n = copyRangedFormats(stream, selector, element, out, cap);
        if (n > 0) return n;
    }
    return 0;
}

int isUSBDevice(uint32_t device) {
    uint32_t transport = 0;
    if (quantap_mix_hal_get_transport_type(device, &transport) != noErr) return 0;
    return transport == kAudioDeviceTransportTypeUSB ? 1 : 0;
}

int collectDeviceRates(uint32_t device, double* out, int cap) {
    if (out == nullptr || cap <= 0 || device == 0 || device == kAudioObjectUnknown) {
        return 0;
    }
    int n = 0;
    AudioValueRange ranges[kRangeCap];
    uint32_t rangeCount = 0;
    if (quantap_mix_hal_copy_available_nominal_rate_ranges(
            device, ranges, static_cast<uint32_t>(kRangeCap), &rangeCount) == noErr) {
        if (rangeCount > static_cast<uint32_t>(kRangeCap)) {
            rangeCount = static_cast<uint32_t>(kRangeCap);
        }
        for (uint32_t i = 0; i < rangeCount; ++i) {
            double grid[16];
            const int gn = quantap_usb_rates_in_range(
                ranges[i].mMinimum, ranges[i].mMaximum, grid, 16);
            const int use = std::min(gn, 16);
            for (int g = 0; g < use; ++g) insertRate(out, &n, cap, grid[g]);
        }
    }

    uint32_t streams[kStreamCap];
    uint32_t streamCount = 0;
    if (quantap_mix_hal_copy_stream_ids(
            device,
            kAudioDevicePropertyScopeOutput,
            streams,
            static_cast<uint32_t>(kStreamCap),
            &streamCount) == noErr) {
        if (streamCount > static_cast<uint32_t>(kStreamCap)) {
            streamCount = static_cast<uint32_t>(kStreamCap);
        }
        const uint32_t selectors[] = {
            kAudioStreamPropertyAvailablePhysicalFormats,
            kAudioStreamPropertyAvailableVirtualFormats};
        for (uint32_t s = 0; s < streamCount; ++s) {
            if (streams[s] == 0) continue;
            for (uint32_t selector : selectors) {
                AudioStreamRangedDescription formats[kFormatCap];
                const int fn = copyStreamFormats(streams[s], selector, formats, kFormatCap);
                for (int i = 0; i < fn; ++i) {
                    if (formats[i].mFormat.mSampleRate >= quantap_pcm_min_rate()) {
                        insertRate(out, &n, cap, formats[i].mFormat.mSampleRate);
                    }
                    double grid[16];
                    const int gn = quantap_usb_rates_in_range(
                        formats[i].mSampleRateRange.mMinimum,
                        formats[i].mSampleRateRange.mMaximum,
                        grid,
                        16);
                    const int use = std::min(gn, 16);
                    for (int g = 0; g < use; ++g) insertRate(out, &n, cap, grid[g]);
                }
            }
        }
    }
    return n;
}

int writeNominalRates(uint32_t device, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    double raw[kRateCap];
    const int gathered = collectDeviceRates(device, raw, kRateCap);
    return mergeRates(raw, gathered, isUSBDevice(device), out, cap);
}

} // namespace

extern "C" int32_t quantap_hal_device_merge_nominal_rates(
    const double* rates, int32_t rate_count, int32_t expand_usb, double* out, int32_t cap) {
    return mergeRates(rates, static_cast<int>(rate_count), expand_usb != 0 ? 1 : 0, out, cap);
}

extern "C" int32_t quantap_hal_device_nominal_rates(
    uint32_t device, double* out, int32_t cap, int32_t* out_count) {
    const int n = writeNominalRates(device, out, cap);
    if (out_count != nullptr) *out_count = n;
    return n;
}

extern "C" int32_t quantap_hal_audio_device_probe(
    uint32_t object_id,
    char* name,
    uint32_t name_cap,
    char* uid,
    uint32_t uid_cap,
    int32_t* out_input_channels,
    int32_t* out_output_channels,
    double* out_rates,
    int32_t rates_cap,
    int32_t* out_rate_count) {
    if (name != nullptr && name_cap > 0) name[0] = '\0';
    if (uid != nullptr && uid_cap > 0) uid[0] = '\0';
    if (out_input_channels != nullptr) *out_input_channels = 0;
    if (out_output_channels != nullptr) *out_output_channels = 0;
    if (out_rate_count != nullptr) *out_rate_count = 0;

    if (object_id == 0 || object_id == kAudioObjectUnknown) return 0;

    int32_t inCh = 0;
    int32_t outCh = 0;
    if (quantap_hal_device_stream_channel_count(
            object_id, kAudioDevicePropertyScopeInput, &inCh) != noErr) {
        inCh = 0;
    }
    if (quantap_hal_device_stream_channel_count(
            object_id, kAudioDevicePropertyScopeOutput, &outCh) != noErr) {
        outCh = 0;
    }
    if (inCh == 0 && outCh == 0) return 0;

    if (out_input_channels != nullptr) *out_input_channels = inCh;
    if (out_output_channels != nullptr) *out_output_channels = outCh;

    char nameBuf[256] = {};
    if (quantap_mix_hal_copy_device_name(object_id, nameBuf, sizeof nameBuf) != noErr || nameBuf[0] == '\0') {
        copyCStr(nameBuf, "Device");
    }
    copyCStrSigned(name, name_cap, nameBuf);

    char uidBuf[256] = {};
    (void)quantap::hal::copyCFString(object_id, kAudioDevicePropertyDeviceUID, uidBuf, sizeof uidBuf);
    copyCStrSigned(uid, uid_cap, uidBuf);

    const int n = writeNominalRates(object_id, out_rates, rates_cap);
    if (out_rate_count != nullptr) *out_rate_count = n;
    return 1;
}

namespace {

struct Mode {
    double sampleRate;
    int32_t bitDepth;
};

void pushRate(std::vector<double>& rates, double rate) {
    if (!(rate >= quantap_pcm_min_rate())) return;
    for (double have : rates) {
        if (have == rate) return;
    }
    rates.push_back(rate);
}

void pushMode(std::vector<Mode>& modes, double rate, int32_t depth) {
    if (depth == 0) return;
    for (const Mode& have : modes) {
        if (have.sampleRate == rate && have.bitDepth == depth) return;
    }
    modes.push_back(Mode{rate, depth});
}

void addFormatRates(std::vector<double>& rates, const QuantapHALFormatSample& format) {
    pushRate(rates, format.sampleRate);
    double grid[16];
    const int n = quantap_usb_rates_in_range(format.rangeMin, format.rangeMax, grid, 16);
    const int use = std::min(n, 16);
    for (int i = 0; i < use; ++i) pushRate(rates, grid[i]);
}

} // namespace

extern "C" int32_t quantap_hal_pcm_depth(
    uint32_t formatID, uint32_t formatFlags, uint32_t bitsPerChannel) {
    if (formatID != 0 && formatID != kAudioFormatLinearPCM) return 0;
    if ((formatFlags & kAudioFormatFlagIsFloat) != 0) return 0;
    if (bitsPerChannel >= 32) return 32;
    if (bitsPerChannel >= 24) return 24;
    if (bitsPerChannel >= 16) return 16;
    return 0;
}

extern "C" int32_t quantap_hal_output_modes_from_formats(
    int32_t expandUSB,
    const QuantapHALFormatSample* formats,
    int32_t formatCount,
    QuantapHALOutputMode* out,
    int32_t cap) {
    std::vector<Mode> modes;
    const int count = formats == nullptr ? 0 : std::max(formatCount, int32_t{0});
    for (int i = 0; i < count; ++i) {
        const int32_t depth = quantap_hal_pcm_depth(
            formats[i].formatID, formats[i].formatFlags, formats[i].bitsPerChannel);
        if (depth == 0) continue;
        std::vector<double> rates;
        addFormatRates(rates, formats[i]);
        for (double rate : rates) pushMode(modes, rate, depth);
    }
    if (expandUSB != 0 && !modes.empty()) {
        int32_t depths[3];
        int depthCount = 0;
        for (const Mode& mode : modes) {
            bool seen = false;
            for (int i = 0; i < depthCount; ++i) {
                if (depths[i] == mode.bitDepth) seen = true;
            }
            if (!seen && depthCount < 3) depths[depthCount++] = mode.bitDepth;
        }
        double usb[16];
        const int32_t usbCount = quantap_usb_pcm_rates(usb, 16);
        for (int32_t u = 0; u < usbCount; ++u) {
            for (int i = 0; i < depthCount; ++i) pushMode(modes, usb[u], depths[i]);
        }
    }
    std::sort(modes.begin(), modes.end(), [](const Mode& a, const Mode& b) {
        if (a.sampleRate < b.sampleRate) return true;
        if (b.sampleRate < a.sampleRate) return false;
        return a.bitDepth < b.bitDepth;
    });
    const int32_t wrote = (out == nullptr || cap <= 0)
                              ? 0
                              : static_cast<int32_t>(std::min(modes.size(), static_cast<size_t>(cap)));
    for (int32_t i = 0; i < wrote; ++i) {
        out[i].sampleRate = modes[static_cast<size_t>(i)].sampleRate;
        out[i].bitDepth = modes[static_cast<size_t>(i)].bitDepth;
    }
    return wrote;
}

namespace {

std::vector<AudioStreamRangedDescription> rangedFormats(
    uint32_t stream, uint32_t selector, uint32_t element) {
    uint32_t size = 0;
    if (quantap_hal_get_property_data_size(
            stream, selector, kAudioObjectPropertyScopeGlobal, element, &size) != noErr ||
        size < sizeof(AudioStreamRangedDescription)) {
        return {};
    }
    const size_t count = size / sizeof(AudioStreamRangedDescription);
    std::vector<AudioStreamRangedDescription> items(count);
    uint32_t bytes = static_cast<uint32_t>(count * sizeof(AudioStreamRangedDescription));
    if (quantap_hal_get_property_data(
            stream, selector, kAudioObjectPropertyScopeGlobal, element, items.data(), &bytes) != noErr) {
        return {};
    }
    const size_t got = bytes / sizeof(AudioStreamRangedDescription);
    if (got < items.size()) items.resize(got);
    return items;
}

std::vector<AudioStreamRangedDescription> selectorFormats(uint32_t stream, uint32_t selector) {
    const uint32_t elements[] = {
        kAudioObjectPropertyElementMain, kAudioObjectPropertyElementWildcard};
    for (uint32_t element : elements) {
        auto formats = rangedFormats(stream, selector, element);
        if (!formats.empty()) return formats;
    }
    return {};
}

} // namespace

extern "C" int32_t quantap_hal_device_output_modes(
    uint32_t device,
    QuantapHALOutputMode* out,
    int32_t cap,
    int32_t* out_count,
    int32_t* out_channels) {
    if (out_count != nullptr) *out_count = 0;
    int32_t channels = 2;
    int32_t rawChannels = 0;
    if (device != 0 && quantap_hal_device_stream_channel_count(device, kAudioDevicePropertyScopeOutput, &rawChannels) == noErr && rawChannels > 2) {
        channels = rawChannels;
    }
    if (out_channels != nullptr) *out_channels = channels;
    if (device == 0) return 0;

    uint32_t streamCount = 0;
    if (quantap_mix_hal_copy_stream_ids(
            device, kAudioDevicePropertyScopeOutput, nullptr, 0, &streamCount) != noErr ||
        streamCount == 0) {
        return 0;
    }
    std::vector<uint32_t> streams(streamCount);
    uint32_t written = streamCount;
    if (quantap_mix_hal_copy_stream_ids(
            device,
            kAudioDevicePropertyScopeOutput,
            streams.data(),
            streamCount,
            &written) != noErr) {
        return 0;
    }
    if (written < streams.size()) streams.resize(written);

    uint32_t transport = 0;
    const int expandUSB = quantap_mix_hal_get_transport_type(device, &transport) == noErr && transport == kAudioDeviceTransportTypeUSB
                              ? 1
                              : 0;
    const uint32_t selectors[] = {
        kAudioStreamPropertyAvailablePhysicalFormats,
        kAudioStreamPropertyAvailableVirtualFormats};
    std::vector<QuantapHALFormatSample> samples;
    for (uint32_t stream : streams) {
        if (stream == 0) continue;
        for (uint32_t selector : selectors) {
            for (const AudioStreamRangedDescription& desc : selectorFormats(stream, selector)) {
                const AudioStreamBasicDescription& format = desc.mFormat;
                samples.push_back(QuantapHALFormatSample{
                    format.mSampleRate,
                    desc.mSampleRateRange.mMinimum,
                    desc.mSampleRateRange.mMaximum,
                    format.mFormatID,
                    format.mFormatFlags,
                    format.mBitsPerChannel});
            }
        }
    }
    const int32_t n = quantap_hal_output_modes_from_formats(
        expandUSB,
        samples.empty() ? nullptr : samples.data(),
        static_cast<int32_t>(samples.size()),
        out,
        cap);
    if (out_count != nullptr) *out_count = n;
    return n;
}
