#include "USBPhysicalFormatBridge.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "RendererCapabilitiesBridge.h"
#include <cmath>
#include <cstring>
#include "AudioHALNominal.hpp"
#include "LocalDACProgramInternal.hpp"
#include <CoreAudio/AudioHardware.h>

namespace {

int widthOf(int bits) { return quantap_pcm_width(bits); }

int isFloatFlags(uint32_t flags) {
    return (((flags & quantapAudioFormatFlagIsFloat) != 0) ? 1 : 0);
}

int isPCMFormat(uint32_t formatID) {
    return ((formatID == 0 || formatID == static_cast<uint32_t>(quantapAudioFormatLinearPCM)) ? 1 : 0);
}

} // namespace

extern "C" {

int quantap_usb_integer_pcm_width(int bits) { return widthOf(bits); }

int quantap_usb_physical_format_score(int bits, int isFloat, int wantBits) {
    const int want = widthOf(wantBits);
    if (isFloat != 0) return 8;
    const int have = widthOf(bits);
    if (have == want) return 40;
    if (want == 24 && have == 32) return 30;
    if (want == 32 && have == 24) return 20;
    if (want == 16 && have >= 24) return 15;
    if (bits >= 16) return 2;
    return 0;
}

int quantap_usb_integer_pcm_bit_depth(const QuantapPhysicalASBD* format) {
    if (format == nullptr) return 0;
    if (!isPCMFormat(format->formatID)) return 0;
    if (isFloatFlags(format->formatFlags) != 0) return 0;
    const int bits = static_cast<int>(format->bitsPerChannel);
    if (bits >= 16) return widthOf(bits);
    return 0;
}

int quantap_usb_covers_rate(const QuantapRangedPhysicalFormat* desc, double rate) {
    if (desc == nullptr) return 0;
    const double fmtRate = desc->format.sampleRate;
    if (pcmRateLive(fmtRate) && quantap_hal_rate_matches(fmtRate, rate) != 0) return 1;
    if (desc->rateMax < 1.0) return 0;
    return ((rate + 0.5 >= desc->rateMin && rate - 0.5 <= desc->rateMax) ? 1 : 0);
}

int quantap_usb_rank_format(
    const QuantapRangedPhysicalFormat* desc, double rate, int wantWidth) {
    if (desc == nullptr) return 0;
    const uint32_t flags = desc->format.formatFlags;
    const int isFloat = isFloatFlags(flags);
    const int score = quantap_usb_physical_format_score(
        static_cast<int>(desc->format.bitsPerChannel),
        isFloat,
        wantWidth);
    const int exact =
        (pcmRateLive(desc->format.sampleRate) && quantap_hal_rate_matches(desc->format.sampleRate, rate) != 0)
            ? 1
            : 0;
    int rank = score * 10 + exact;
    if ((flags & kAudioFormatFlagIsBigEndian) != 0) rank -= 1000;
    if (!isFloat && (flags & kAudioFormatFlagIsSignedInteger) == 0) rank -= 500;
    const uint32_t ch = desc->format.channelsPerFrame;
    if (ch == 1) {
        rank -= 500;
    } else if (ch > 2) {
        rank -= 2;
    }
    return rank;
}

int quantap_usb_choose_physical_format(
    const QuantapRangedPhysicalFormat* available,
    int count,
    double rate,
    int wantBits,
    QuantapPhysicalASBD* out) {
    if (out == nullptr || available == nullptr || count <= 0) return 0;

    int pcmCount = 0;
    for (int i = 0; i < count; ++i) {
        if (isPCMFormat(available[i].format.formatID)) ++pcmCount;
    }
    if (pcmCount == 0) return 0;
    const int want = widthOf(wantBits);

    int bestIndex = -1;
    int bestRank = -1;
    for (int i = 0; i < count; ++i) {
        if (!isPCMFormat(available[i].format.formatID)) continue;
        if (quantap_usb_covers_rate(&available[i], rate) == 0) continue;
        const int rank = quantap_usb_rank_format(&available[i], rate, want);
        if (bestIndex < 0 || rank > bestRank) {
            bestIndex = i;
            bestRank = rank;
        }
    }
    if (bestIndex < 0) return 0;

    *out = available[bestIndex].format;
    if (!pcmRateLive(out->sampleRate) || quantap_hal_rate_matches(out->sampleRate, rate) == 0) {
        out->sampleRate = rate;
    }
    return 1;
}

double quantap_usb_resolved_nominal_rate(
    double want, const double* available, int count) {
    const double target = quantap_sanitized_rate(want, want);
    if (available == nullptr || count <= 0) return target;

    int firstLive = -1;
    for (int i = 0; i < count; ++i) {
        if (!pcmRateLive(available[i])) continue;
        if (firstLive < 0) firstLive = i;
        if (quantap_hal_rate_matches(available[i], target) != 0) return available[i];
    }
    if (firstLive < 0) return target;

    int best = firstLive;
    for (int i = firstLive + 1; i < count; ++i) {
        if (!pcmRateLive(available[i])) continue;
        if (std::fabs(available[i] - target) < std::fabs(available[best] - target)) {
            best = i;
        }
    }
    return available[best];
}

int quantap_usb_nominal_clock_matches(int hasCurrent, double current, double target) {
    if (hasCurrent == 0) return 0;
    if (!pcmRateLive(current) || !pcmRateLive(target)) return 0;
    return ((quantap_hal_rate_matches(current, target) != 0) ? 1 : 0);
}

int quantap_usb_may_set_nominal_after_device_rate_wait(
    int hasCurrentNominal,
    double currentNominal,
    double target,
    int hasPhysicalRate,
    double physicalRate) {
    if (hasPhysicalRate != 0 && pcmRateLive(physicalRate) && pcmRateLive(target) && quantap_hal_rate_matches(physicalRate, target) != 0) {
        return 0;
    }
    if (quantap_usb_nominal_clock_matches(
            hasCurrentNominal, currentNominal, target) != 0) {
        return 0;
    }
    return 1;
}

int quantap_usb_defers_nominal_set_after_physical_write(int wrotePhysical) {
    return ((wrotePhysical != 0) ? 1 : 0);
}

int quantap_usb_may_set_nominal(int hasCurrent, double current, double target) {
    return ((quantap_usb_nominal_clock_matches(hasCurrent, current, target) == 0) ? 1 : 0);
}

int quantap_usb_may_set_nominal_in_same_call_as_physical_write(
    int wrotePhysical, int hasCurrent, double current, double target) {
    if (quantap_usb_defers_nominal_set_after_physical_write(wrotePhysical) != 0) return 0;
    return quantap_usb_may_set_nominal(hasCurrent, current, target);
}

int quantap_usb_physical_clock_matches(
    const QuantapPhysicalASBD* current, const QuantapPhysicalASBD* want) {
    if (current == nullptr || want == nullptr) return 0;
    if (quantap_hal_rate_matches(current->sampleRate, want->sampleRate) == 0) return 0;
    if (current->formatID != 0 && want->formatID != 0 && current->formatID != want->formatID) {
        return 0;
    }
    const int currentFloat = isFloatFlags(current->formatFlags);
    const int wantFloat = isFloatFlags(want->formatFlags);
    if (currentFloat != wantFloat) return 0;
    if (currentFloat != 0) {
        if (current->channelsPerFrame != 0 && want->channelsPerFrame != 0 &&
            current->channelsPerFrame != want->channelsPerFrame) {
            return 0;
        }
        if (current->bytesPerFrame != 0 && want->bytesPerFrame != 0 &&
            current->bytesPerFrame != want->bytesPerFrame) {
            return 0;
        }
        return 1;
    }
    const int currentBits = quantap_usb_integer_pcm_bit_depth(current);
    const int wantBits = quantap_usb_integer_pcm_bit_depth(want);
    if (currentBits != 0 && wantBits != 0) {
        return ((currentBits == wantBits) ? 1 : 0);
    }
    return ((current->bitsPerChannel == want->bitsPerChannel) ? 1 : 0);
}

int quantap_usb_physical_read_back_matches(
    const QuantapPhysicalASBD* want, const QuantapPhysicalASBD* got) {
    constexpr uint32_t kLayout = quantapAudioFormatFlagIsAlignedHigh | quantapAudioFormatFlagIsNonInterleaved;
    return ((quantap_usb_physical_clock_matches(got, want) != 0 && got->bytesPerFrame == want->bytesPerFrame && got->channelsPerFrame == want->channelsPerFrame &&
             (got->formatFlags & kLayout) == (want->formatFlags & kLayout))
                ? 1
                : 0);
}

void quantap_usb_physical_facts(const QuantapPhysicalASBD* format, QuantapPhysicalFacts* out) {
    if (out == nullptr) return;
    *out = {};
    if (format == nullptr || !pcmRateLive(format->sampleRate)) return;
    const int isFloat = isFloatFlags(format->formatFlags);
    const int planar = (((format->formatFlags & quantapAudioFormatFlagIsNonInterleaved) != 0) ? 1 : 0);
    const int channels = format->channelsPerFrame > 1 ? static_cast<int>(format->channelsPerFrame) : 1;
    const int frameBytes = static_cast<int>(format->bytesPerFrame);
    out->hop = quantap_hop_width_physical(isFloat, planar, channels, frameBytes, static_cast<int>(format->bitsPerChannel), 1);
    out->bits = static_cast<int32_t>(format->bitsPerChannel);
    out->containerBytes = planar != 0 ? frameBytes : frameBytes / channels;
    out->alignedHigh = (((format->formatFlags & quantapAudioFormatFlagIsAlignedHigh) != 0) ? 1 : 0);
    out->isFloat = isFloat;
}

int quantap_usb_device_width(
    int pipe, const int* advertised, int advertisedCount) {
    const int want = widthOf(pipe);
    if (advertised == nullptr || advertisedCount <= 0) return want;

    int has16 = 0;
    int has24 = 0;
    int has32 = 0;
    int maxW = 0;
    for (int i = 0; i < advertisedCount; ++i) {
        const int w = widthOf(advertised[i]);
        if (w > maxW) maxW = w;
        if (w == 16)
            has16 = 1;
        else if (w == 24)
            has24 = 1;
        else if (w == 32)
            has32 = 1;
    }
    if (want == 16 && has16) return 16;
    if (want == 24 && has24) return 24;
    if (want == 32 && has32) return 32;
    if (want == 16 && has24) return 24;
    if (want == 32 && has24) return 24;
    if (has32) return 32;
    return maxW > 0 ? maxW : want;
}

int quantap_usb_physical_bit_depth(
    int pipe,
    int maxDepth,
    int matchPipe,
    const int* advertised,
    int advertisedCount,
    int hasWantDevice,
    int wantDevice) {
    const int cap = widthOf(maxDepth);
    if (hasWantDevice != 0 && advertised != nullptr && advertisedCount > 0) {
        return quantap_dac_clamp(wantDevice, advertised, advertisedCount, pipe);
    }
    if (advertised == nullptr || advertisedCount <= 0) {
        if (matchPipe == 0) return cap;
        const int want = widthOf(pipe);
        if (want >= 32) return cap >= 32 ? 32 : cap;
        if (want == 24) return cap >= 24 ? 24 : cap;
        // 16-bit pipe: unknown 32-max is treated as a 32-only wire.
        if (cap >= 32) return 32;
        return cap;
    }
    if (matchPipe == 0) {
        int maxW = widthOf(advertised[0]);
        for (int i = 1; i < advertisedCount; ++i) {
            const int w = widthOf(advertised[i]);
            if (w > maxW) maxW = w;
        }
        return maxW;
    }
    return quantap_usb_device_width(pipe, advertised, advertisedCount);
}

int quantap_usb_physical_integer_bit_depths(
    const QuantapRangedPhysicalFormat* available,
    int count,
    double rate,
    int* outDepths,
    int outCap) {
    if (outDepths == nullptr || outCap <= 0) return 0;
    if (available == nullptr || count <= 0) return 0;

    int atFlags[3] = {0, 0, 0};
    int anyFlags[3] = {0, 0, 0};
    int atCount = 0;
    int anyCount = 0;
    auto mark = [](int* flags, int* n, int bits) {
        const int w = widthOf(bits);
        int idx = -1;
        if (w == 16)
            idx = 0;
        else if (w == 24)
            idx = 1;
        else if (w == 32)
            idx = 2;
        else
            return;
        if (flags[idx] == 0) {
            flags[idx] = 1;
            ++(*n);
        }
    };

    for (int i = 0; i < count; ++i) {
        const int bits = quantap_usb_integer_pcm_bit_depth(&available[i].format);
        if (bits == 0) continue;
        mark(anyFlags, &anyCount, bits);
        if (quantap_usb_covers_rate(&available[i], rate) != 0) {
            mark(atFlags, &atCount, bits);
        }
    }

    const int* flags = atCount > 0 ? atFlags : anyFlags;
    static const int kWidths[3] = {16, 24, 32};
    int written = 0;
    for (int i = 0; i < 3 && written < outCap; ++i) {
        if (flags[i] != 0) outDepths[written++] = kWidths[i];
    }
    return written;
}

void quantap_usb_rate_only_physical_format(
    const QuantapPhysicalASBD* current, double rate, QuantapPhysicalASBD* out) {
    if (out == nullptr) return;
    if (current == nullptr) {
        std::memset(out, 0, sizeof(*out));
        out->sampleRate = quantap_sanitized_rate(rate, rate);
        return;
    }
    *out = *current;
    out->sampleRate = quantap_sanitized_rate(rate, rate);
}

int quantap_output_clock_skip_matches_cheap(
    int hasEntry,
    uint32_t entryDevice,
    double entryRate,
    int entryBitDepth,
    int entryMatchPipe,
    int entryHasWantDeviceBits,
    int entryWantDeviceBits,
    double entryTarget,
    int entryDepth,
    uint32_t wantDevice,
    double wantRate,
    int wantBitDepth,
    int wantMatchPipe,
    int wantHasWantDeviceBits,
    int wantWantDeviceBits,
    int hasCurrentNominal,
    double currentNominal,
    int hasPhysicalBits,
    int physicalBits) {
    if (hasEntry == 0) return 0;
    if (entryDevice != wantDevice) return 0;
    if (entryRate != wantRate) return 0;
    if (entryBitDepth != wantBitDepth) return 0;
    if ((entryMatchPipe != 0) != (wantMatchPipe != 0)) return 0;
    if ((entryHasWantDeviceBits != 0) != (wantHasWantDeviceBits != 0)) return 0;
    if (entryHasWantDeviceBits != 0 && entryWantDeviceBits != wantWantDeviceBits) {
        return 0;
    }
    if (quantap_usb_nominal_clock_matches(
            hasCurrentNominal, currentNominal, entryTarget) == 0) {
        return 0;
    }
    if (hasPhysicalBits == 0) return 0;
    return quantap_usb_integer_pcm_width(physicalBits) == quantap_usb_integer_pcm_width(entryDepth)
               ? 1
               : 0;
}

int quantap_output_clock_skip_keep_after_device_change(
    int hasEntry, uint32_t entryDevice, uint32_t device) {
    if (hasEntry == 0) return 0;
    return entryDevice == device ? 0 : 1;
}

int32_t quantap_usb_pcm_rates(double* out, int32_t cap) {
    if (out == nullptr || cap <= 0) return 0;
    const int32_t wrote = cap < kPCMRateCount ? cap : static_cast<int32_t>(kPCMRateCount);
    for (int32_t i = 0; i < wrote; ++i) out[i] = kPCMRates[i];
    return wrote;
}

int quantap_usb_rates_in_range(double lo, double hi, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    if (quantap_hal_rate_matches(hi, lo) != 0) {
        if (!(lo >= quantap_pcm_min_rate())) return 0;
        out[0] = lo;
        return 1;
    }
    double grid[16];
    const int32_t count = quantap_usb_pcm_rates(grid, 16);
    int n = 0;
    for (int32_t i = 0; i < count && n < cap; ++i) {
        const double r = grid[i];
        if (r + 0.5 >= lo && r - 0.5 <= hi) {
            out[n++] = r;
        }
    }
    return n;
}

} // extern "C"

namespace {

int32_t getStreamFormat(
    uint32_t stream, AudioObjectPropertySelector selector, QuantapPhysicalASBD* out) {
    if (out == nullptr) return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    AudioStreamBasicDescription asbd{};
    const int32_t status = quantap::hal::getMainProperty(stream, selector, &asbd);
    if (status == noErr) *out = quantap::dacprog::podFromASBD(asbd);
    return status;
}

} // namespace

extern "C" int32_t quantap_usb_set_nominal_sample_rate(uint32_t device, double rate) {
    return quantap::hal::setNominalSampleRate(device, rate);
}

extern "C" int32_t quantap_usb_get_stream_physical_format(uint32_t stream, QuantapPhysicalASBD* out) {
    return getStreamFormat(stream, kAudioStreamPropertyPhysicalFormat, out);
}

extern "C" int32_t quantap_usb_get_stream_virtual_format(uint32_t stream, QuantapPhysicalASBD* out) {
    return getStreamFormat(stream, kAudioStreamPropertyVirtualFormat, out);
}

extern "C" int32_t quantap_usb_set_stream_physical_format(
    uint32_t stream, const QuantapPhysicalASBD* format) {
    if (format == nullptr) return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    return quantap::hal::setMainProperty(
        stream, kAudioStreamPropertyPhysicalFormat, quantap::dacprog::asbdFromPod(*format));
}

extern "C" int32_t quantap_usb_hog_get(uint32_t device, int32_t* out_pid) {
    if (out_pid == nullptr) return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    pid_t value = -1;
    const int32_t status = quantap::hal::getMainProperty(device, kAudioDevicePropertyHogMode, &value);
    if (status == noErr) *out_pid = static_cast<int32_t>(value);
    return status;
}

extern "C" int32_t quantap_usb_hog_set(uint32_t device, int32_t pid) {
    return quantap::hal::setMainProperty(
        device, kAudioDevicePropertyHogMode, static_cast<pid_t>(pid));
}
