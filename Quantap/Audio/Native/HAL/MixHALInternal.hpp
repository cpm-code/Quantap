#pragma once

#include "MixHALFlow.h"

#include <stdint.h>
#include <string.h>

#include <CoreAudio/AudioHardware.h>

#include "AudioDeadlinePolicy.h"
#include "DACControl.h"
#include "HALPropertyDoor.h"
#include "MixClockWriteExecutionDoor.h"
#include "MixHALDoor.h"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "RendererCapabilitiesDoor.h"
#include "USBPhysicalFormatDoor.h"

namespace mixhal {

constexpr uint32_t kMaxDevices = 64;
constexpr uint32_t kMaxRates = 32;
constexpr uint32_t kMaxStreams = 8;

inline void clearName(char* out, uint32_t cap) {
    if (out != nullptr && cap > 0) {
        out[0] = '\0';
    }
}

inline int copyName(uint32_t device, char* out, uint32_t cap) {
    clearName(out, cap);
    if (out == nullptr || cap == 0 || device == 0) {
        return 0;
    }
    return quantap_mix_hal_copy_device_name(device, out, cap) == noErr ? 1 : 0;
}

inline int channels(uint32_t device, uint32_t scope) {
    int32_t count = 0;
    if (quantap_mix_hal_device_channel_count(device, scope, &count) != noErr) {
        return -1;
    }
    return count < 0 ? 0 : static_cast<int>(count);
}

inline int rateMatches(double have, double want) {
    return quantap_hal_rate_matches(have, want);
}

inline void collectRates(uint32_t device, double* out, int* count) {
    *count = 0;
    AudioValueRange ranges[kMaxRates];
    uint32_t n = 0;
    if (quantap_mix_hal_copy_available_nominal_rate_ranges(
            device, ranges, kMaxRates, &n) != noErr) {
        return;
    }
    for (uint32_t i = 0; i < n && *count < static_cast<int>(kMaxRates); ++i) {
        double grid[16];
        const int gn = quantap_usb_rates_in_range(
            ranges[i].mMinimum, ranges[i].mMaximum, grid, 16);
        const int use = gn < 16 ? gn : 16;
        for (int g = 0; g < use && *count < static_cast<int>(kMaxRates); ++g) {
            int seen = 0;
            for (int k = 0; k < *count; ++k) {
                if (quantap_hal_rate_matches(out[k], grid[g]) != 0) {
                    seen = 1;
                    break;
                }
            }
            if (seen == 0) {
                out[(*count)++] = grid[g];
            }
        }
    }
}

inline int canRun(uint32_t device, double want) {
    double rates[kMaxRates];
    int count = 0;
    collectRates(device, rates, &count);
    if (count <= 0) {
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        if (rateMatches(rates[i], want) != 0) {
            return 1;
        }
    }
    return 0;
}

double refreshLoopbackClock(QuantapControl* loop, uint32_t loopback);
int fillClockRouteDevices(QuantapMixClockRoute& route);
void publishRoute(QuantapControl* loop, const QuantapMixHALEngineIds* ids);
int32_t applyPhysical(uint32_t device, double rate, const QuantapMixHALEngineIds* ids);
int32_t setNominal(
    QuantapControl* loop,
    uint32_t device,
    double rate,
    int32_t authority,
    const QuantapMixHALEngineIds* ids);

} // namespace mixhal
