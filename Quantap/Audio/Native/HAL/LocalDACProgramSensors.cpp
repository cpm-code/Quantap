#include "LocalDACProgramInternal.hpp"

#include "AudioHALProperty.hpp"
#include "HALPropertyBridge.h"
#include "LocalDACProgramTest.h"
#include "MixHALBridge.h"
#include "MixPlaybackBridge.h"
#include "TapHALBridge.h"

#include <CoreAudio/AudioHardware.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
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
    int physicalSetFails = 0;
    int nominalSetFails = 0;
    int bufferSetFails = 0;
    uint32_t bufferFrames = 0;
    int32_t hogPid = -1;
    int hogGetFails = 0;
    int hogSetFails = 0;
    int streamCount = 1;
    double physicalHz2 = 0;
    int physicalSetFailStream = 0;
    int streamCopyFails = 0;
    int streamFormatMiss = 0;
    int nominalGets = 0;
    int nominalGetFailAfter = -1;
    int channelGetFails = 0;
};

Script gScript{};

namespace {

inline void insertRate(double* list, int* n, int cap, double rate) {
    quantap::hal::insertRate(list, n, cap, rate, quantap_pcm_min_rate());
}

QuantapPhysicalASBD scriptPod(uint32_t stream = 1) {
    QuantapPhysicalASBD pod{};
    pod.sampleRate = stream == 2 ? gScript.physicalHz2 : gScript.physicalHz;
    pod.formatID = static_cast<uint32_t>(quantapAudioFormatLinearPCM);
    pod.formatFlags = static_cast<uint32_t>(kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked);
    pod.bitsPerChannel = static_cast<uint32_t>(gScript.physicalBits);
    pod.channelsPerFrame = 2;
    pod.framesPerPacket = 1;
    const int width = gScript.physicalBits <= 16 ? 2 : gScript.physicalBits <= 24 ? 3
                                                                                  : 4;
    pod.bytesPerFrame = static_cast<uint32_t>(width * 2);
    pod.bytesPerPacket = pod.bytesPerFrame;
    return pod;
}

int copySelector(uint32_t stream, uint32_t selector, QuantapRangedPhysicalFormat* out, int cap) {
    if (out == nullptr || cap <= 0 || stream == 0) return 0;
    const auto items = quantap::hal::copyStreamRangedFormats(stream, selector);
    const int wrote = static_cast<int>(std::min(items.size(), static_cast<size_t>(cap)));
    for (int i = 0; i < wrote; ++i) {
        QuantapRangedPhysicalFormat row{};
        row.format = podFromASBD(items[static_cast<size_t>(i)].mFormat);
        row.rateMin = items[static_cast<size_t>(i)].mSampleRateRange.mMinimum;
        row.rateMax = items[static_cast<size_t>(i)].mSampleRateRange.mMaximum;
        out[i] = row;
    }
    return wrote;
}

} // namespace

void noteOp(char op) {
    if (gScript.opCount + 1 < static_cast<int>(sizeof gScript.ops)) {
        gScript.ops[gScript.opCount++] = op;
        gScript.ops[gScript.opCount] = '\0';
    }
}

int hogGet(uint32_t device, int32_t* pid) {
    if (pid == nullptr) return static_cast<int>(kAudioHardwareIllegalOperationError);
    if (gScript.enabled) {
        if (gScript.hogGetFails != 0) {
            return static_cast<int>(kAudioHardwareIllegalOperationError);
        }
        *pid = gScript.hogPid;
        return noErr;
    }
    return quantap_usb_hog_get(device, pid);
}

int hogSet(uint32_t device, int32_t pid) {
    if (gScript.enabled) {
        if (gScript.hogSetFails != 0) {
            return static_cast<int>(kAudioHardwareIllegalOperationError);
        }
        gScript.hogPid = pid;
        return noErr;
    }
    return quantap_usb_hog_set(device, pid);
}

int hogOutput(uint32_t device) {
    if (device == 0) return 0;
    int32_t pid = -1;
    if (hogGet(device, &pid) != noErr) return -1;
    const int32_t self = static_cast<int32_t>(getpid());
    if (pid == self) return 1;
    if (pid > 0) return 0;
    return hogSet(device, self) == noErr ? 1 : 0;
}

int unhogOutput(uint32_t device) {
    if (device == 0) return 1;
    int32_t pid = -1;
    if (hogGet(device, &pid) != noErr) return 0;
    if (pid != static_cast<int32_t>(getpid())) return 1;
    if (hogSet(device, -1) == noErr) return 1;
    return hogSet(device, -1) == noErr ? 1 : 0;
}

int loopbackDriverFromProbe(
    int channelGetFailed,
    int32_t inCh,
    int32_t outCh,
    int haveName,
    int haveUID,
    const char* name,
    const char* uid) {
    if (channelGetFailed != 0) return 0;
    if (inCh == 0 && outCh == 0) return 0;
    if (haveName == 0 && haveUID == 0) return 0;
    return quantap_hal_name_is_loopback_driver(name, uid);
}

int loopbackDriver(uint32_t device) {
    if (gScript.enabled) {
        if (gScript.channelGetFails != 0) {
            return loopbackDriverFromProbe(1, 0, 0, 1, 1, "USB DAC", "usb-dac");
        }
        return gScript.loopback;
    }
    if (device == 0) return 0;
    int32_t inCh = 0;
    int32_t outCh = 0;
    const int channelGetFailed =
        (quantap_hal_device_stream_channel_count(device, kAudioDevicePropertyScopeInput, &inCh) !=
             noErr ||
         quantap_hal_device_stream_channel_count(device, kAudioDevicePropertyScopeOutput, &outCh) !=
             noErr)
            ? 1
            : 0;
    char name[256];
    char uid[256];
    name[0] = '\0';
    uid[0] = '\0';
    const int haveName = quantap_mix_hal_copy_device_name(device, name, sizeof name) == noErr ? 1 : 0;
    const int haveUID =
        quantap::hal::copyCFString(device, kAudioDevicePropertyDeviceUID, uid, sizeof uid) == noErr
            ? 1
            : 0;
    return loopbackDriverFromProbe(channelGetFailed, inCh, outCh, haveName, haveUID, name, uid);
}

int copyOutputStreams(uint32_t device, uint32_t* out, int cap) {
    if (gScript.enabled) {
        if (gScript.streamCopyFails != 0) return -1;
        const int n = gScript.streamCount > 0 ? gScript.streamCount : 1;
        const int wrote = n < cap ? n : cap;
        for (int i = 0; i < wrote; ++i) {
            if (out != nullptr) out[i] = static_cast<uint32_t>(i + 1);
        }
        return wrote;
    }
    if (device == 0 || cap <= 0) return 0;
    uint32_t count = 0;
    if (quantap_mix_hal_copy_stream_ids(
            device, kAudioDevicePropertyScopeOutput, out, static_cast<uint32_t>(cap), &count) != noErr) {
        return -1;
    }
    if (static_cast<int>(count) > cap) return cap;
    return static_cast<int>(count);
}

int32_t getStreamPhysical(uint32_t stream, QuantapPhysicalASBD* out) {
    if (out == nullptr) return kAudioHardwareIllegalOperationError;
    if (gScript.enabled) {
        if (!gScript.hasPhysical) return kAudioHardwareUnknownPropertyError;
        if (gScript.streamFormatMiss != 0 && stream == static_cast<uint32_t>(gScript.streamFormatMiss)) {
            return kAudioHardwareUnknownPropertyError;
        }
        *out = scriptPod(stream);
        return noErr;
    }
    return quantap_usb_get_stream_physical_format(stream, out);
}

int32_t setStreamPhysical(uint32_t stream, const QuantapPhysicalASBD* format) {
    if (gScript.enabled) {
        noteOp('P');
        if (gScript.physicalSetFails ||
            (gScript.physicalSetFailStream != 0 &&
             stream == static_cast<uint32_t>(gScript.physicalSetFailStream))) {
            return kAudioHardwareUnsupportedOperationError;
        }
        if ((gScript.physicalFollows || gScript.physicalAccepts) && format != nullptr) {
            gScript.hasPhysical = 1;
            if (stream == 2) {
                gScript.physicalHz2 = format->sampleRate;
            } else {
                gScript.physicalHz = format->sampleRate;
            }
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
        if (gScript.nominalSetFails) {
            return kAudioHardwareUnsupportedOperationError;
        }
        gScript.nominal = rate;
        gScript.hasNominal = 1;
        if (gScript.physicalFollows) {
            gScript.hasPhysical = 1;
            gScript.physicalHz = rate;
            gScript.physicalHz2 = rate;
        }
        return noErr;
    }
    return quantap_usb_set_nominal_sample_rate(device, rate);
}

uint32_t clampBufferFramesToRange(uint32_t want, double rangeMin, double rangeMax) {
    if (!std::isfinite(rangeMin) || !std::isfinite(rangeMax) || !(rangeMin > 0.0) || rangeMax < rangeMin) {
        return want;
    }
    constexpr double kMaxU32 = static_cast<double>(std::numeric_limits<uint32_t>::max());
    const double clampedMin = std::min(rangeMin, kMaxU32);
    const double clampedMax = std::min(rangeMax, kMaxU32);
    const double lo = std::ceil(clampedMin);
    const double hi = std::floor(clampedMax);
    if (hi < lo) {
        return std::max<uint32_t>(1u, static_cast<uint32_t>(std::min(std::round(clampedMin), kMaxU32)));
    }
    const double clamped = std::clamp(static_cast<double>(want), lo, hi);
    return std::max<uint32_t>(1u, static_cast<uint32_t>(std::min(std::round(clamped), kMaxU32)));
}

int setOutputBuffer(uint32_t device, double rate) {
    if (device == 0 || !(rate >= quantap_pcm_min_rate())) return 0;
    uint32_t frames = quantap_tap_hal_buffer_frames(rate);
    if (gScript.enabled) {
        if (gScript.bufferSetFails) return 0;
        gScript.bufferFrames = frames;
        return 1;
    }
    Float64 rangeMin = 0;
    Float64 rangeMax = 0;
    if (quantap_tap_get_buffer_frame_size_range(device, &rangeMin, &rangeMax) == noErr) {
        frames = clampBufferFramesToRange(frames, rangeMin, rangeMax);
    }
    uint32_t current = 0;
    if (quantap_tap_get_buffer_frame_size(device, &current) == noErr && current == frames) return 1;
    if (quantap_tap_set_buffer_frame_size(device, frames) == noErr) return 1;
    return quantap_tap_set_buffer_frame_size(device, frames) == noErr ? 1 : 0;
}

int readNominal(uint32_t device, double* out) {
    if (out == nullptr) return 0;
    if (gScript.enabled) {
        if (gScript.nominalGetFailAfter >= 0 && gScript.nominalGets++ == gScript.nominalGetFailAfter) {
            gScript.nominalGetFailAfter = -1;
            return 0;
        }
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
        *out = scriptPod(1);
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
    if (gScript.enabled) {
        if (out == nullptr || cap <= 0 || stream == 0 || !gScript.hasPhysical) return 0;
        if (gScript.streamFormatMiss != 0 && stream == static_cast<uint32_t>(gScript.streamFormatMiss)) return 0;
        out[0] = {};
        out[0].format = scriptPod(stream);
        double lo = out[0].format.sampleRate;
        double hi = out[0].format.sampleRate;
        for (int i = 0; i < gScript.rateCount; ++i) {
            if (gScript.rates[i] < lo) lo = gScript.rates[i];
            if (gScript.rates[i] > hi) hi = gScript.rates[i];
        }
        out[0].rateMin = lo;
        out[0].rateMax = hi;
        return 1;
    }
    if (out == nullptr || cap <= 0 || stream == 0) return 0;
    int wrote = copySelector(stream, kAudioStreamPropertyAvailablePhysicalFormats, out, cap);
    if (wrote <= 0) {
        wrote = copySelector(stream, kAudioStreamPropertyAvailableVirtualFormats, out, cap);
    }
    return wrote;
}

int copyDeviceFormats(uint32_t device, QuantapRangedPhysicalFormat* out, int cap) {
    if (gScript.enabled) {
        return copyStreamFormats(1, out, cap);
    }
    if (out == nullptr || cap <= 0) return 0;
    uint32_t streams[8];
    const int n = copyOutputStreams(device, streams, 8);
    int wrote = 0;
    for (int s = 0; s < n && wrote < cap; ++s) {
        wrote += copyStreamFormats(streams[s], out + wrote, cap - wrote);
    }
    return wrote;
}

int copyNominalRates(uint32_t device, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    if (gScript.enabled) {
        int n = 0;
        for (int i = 0; i < gScript.rateCount; ++i) insertRate(out, &n, cap, gScript.rates[i]);
        if (n > 1) std::sort(out, out + n);
        return n;
    }
    return quantap_hal_device_nominal_rates(device, out, cap, nullptr);
}

} // namespace dacprog
} // namespace quantap

#if QUANTAP_TEST_HOOKS

void quantap_local_dac_program_test_reset(void) {
    quantap::dacprog::gScript = {};
    quantap_local_dac_program_test_reset_skip();
}

void quantap_local_dac_program_test_set_channel_get_fails(int on) {
    quantap::dacprog::gScript.channelGetFails = on ? 1 : 0;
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
    quantap::dacprog::gScript.physicalHz2 = hz;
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

void quantap_local_dac_program_test_set_physical_set_fails(int on) {
    quantap::dacprog::gScript.physicalSetFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_nominal_set_fails(int on) {
    quantap::dacprog::gScript.nominalSetFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_nominal_get_fail_after(int after) {
    quantap::dacprog::gScript.nominalGets = 0;
    quantap::dacprog::gScript.nominalGetFailAfter = after;
}

void quantap_local_dac_program_test_set_buffer_set_fails(int on) {
    quantap::dacprog::gScript.bufferSetFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_hog_get_fails(int on) {
    quantap::dacprog::gScript.hogGetFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_hog_set_fails(int on) {
    quantap::dacprog::gScript.hogSetFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_stream_count(int count) {
    quantap::dacprog::gScript.streamCount = count > 0 ? count : 1;
}

void quantap_local_dac_program_test_set_physical_set_fail_stream(int stream) {
    quantap::dacprog::gScript.physicalSetFailStream = stream;
}

void quantap_local_dac_program_test_set_stream_copy_fails(int on) {
    quantap::dacprog::gScript.streamCopyFails = on ? 1 : 0;
}

void quantap_local_dac_program_test_set_stream_format_miss(int stream) {
    quantap::dacprog::gScript.streamFormatMiss = stream;
}

void quantap_local_dac_program_test_copy_hog_pid(int32_t* pid) {
    if (pid == nullptr) return;
    *pid = quantap::dacprog::gScript.hogPid;
}

void quantap_local_dac_program_test_copy_buffer_frames(uint32_t* frames) {
    if (frames == nullptr) return;
    *frames = quantap::dacprog::gScript.bufferFrames;
}

#endif
