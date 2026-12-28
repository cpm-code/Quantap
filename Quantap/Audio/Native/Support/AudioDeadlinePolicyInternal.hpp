#pragma once

#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "AudioDeadlinePolicy.h"
#include "MixPlaybackBridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

inline double sanitizedRate(double rate, double fallback) {
    if (!std::isfinite(rate) || rate < kPCMMinRate || rate > kPCMMaxRate) return fallback;
    for (int i = 0; i < kPCMRateCount; ++i) {
        if (std::fabs(kPCMRates[i] - rate) < 2.0) return kPCMRates[i];
    }
    return rate;
}

inline int pcmWidth(int bits) {
    if (bits >= 32) return 32;
    if (bits >= 24) return 24;
    return 16;
}

inline int tapWidth(int bits) {
    return bits >= 24 ? 24 : 16;
}

struct PCMFormatCapsView {
    int isUnknown = 0;
    int pcmRateOpen = 0;
    int noSharedModes = 0;
    const double* rates = nullptr;
    int rateCount = 0;
    const double* modeRates = nullptr;
    const int* modeDepths = nullptr;
    int modeCount = 0;
    const int* bitDepths = nullptr;
    int depthCount = 0;
};

inline int formatContainsRate(double rate, const PCMFormatCapsView& caps) {
    if (caps.noSharedModes) return 0;
    if (caps.pcmRateOpen) return rate >= kPCMMinRate;
    if (caps.isUnknown) return 0;
    if (caps.modeCount > 0 && caps.modeRates != nullptr) {
        for (int i = 0; i < caps.modeCount; ++i) {
            if (quantap_hal_rate_matches(caps.modeRates[i], rate) != 0) return 1;
        }
    } else if ((caps.rateCount != 0 || caps.depthCount != 0) && caps.rates != nullptr) {
        for (int i = 0; i < caps.rateCount; ++i) {
            double snapped = sanitizedRate(caps.rates[i], kPCMMinRate);
            if (quantap_hal_rate_matches(snapped, rate) != 0) return 1;
        }
    }
    if (caps.rates != nullptr) {
        for (int i = 0; i < caps.rateCount; ++i) {
            if (quantap_hal_rate_matches(caps.rates[i], rate) != 0) return 1;
        }
    }
    return 0;
}

inline int formatAccepts24(double rate, const PCMFormatCapsView& caps) {
    if (caps.isUnknown) return 1;
    if (caps.noSharedModes) return 0;
    if (caps.pcmRateOpen) {
        if (caps.depthCount <= 0 || caps.bitDepths == nullptr) return caps.depthCount <= 0;
        for (int i = 0; i < caps.depthCount; ++i) {
            if (caps.bitDepths[i] >= 24) return 1;
        }
        return 0;
    }
    if (caps.modeCount > 0 && caps.modeRates != nullptr && caps.modeDepths != nullptr) {
        for (int i = 0; i < caps.modeCount; ++i) {
            if (quantap_hal_rate_matches(caps.modeRates[i], rate) != 0 && caps.modeDepths[i] >= 24) return 1;
        }
        return 0;
    }
    if (!formatContainsRate(rate, caps)) {
        return 0;
    }
    if (caps.depthCount <= 0 || caps.bitDepths == nullptr) return caps.depthCount <= 0;
    for (int i = 0; i < caps.depthCount; ++i) {
        if (caps.bitDepths[i] >= 24) return 1;
    }
    return 0;
}

inline int fillLegal(
    const PCMFormatCapsView& caps,
    double nativeSanitized,
    const int* allowed,
    int allowedCount,
    int* out,
    int outCap) {
    if (caps.isUnknown || caps.rateCount <= 0 || caps.pcmRateOpen) return 0;
    std::vector<int> sorted;
    if (allowed != nullptr && allowedCount > 0) {
        sorted.assign(allowed, allowed + allowedCount);
    }
    std::stable_sort(sorted.begin(), sorted.end());
    int written = 0;
    for (int multiplier : sorted) {
        double hz = nativeSanitized * static_cast<double>(multiplier);
        if (!formatContainsRate(hz, caps) || !formatAccepts24(hz, caps)) {
            continue;
        }
        if (out != nullptr && written < outCap) out[written] = multiplier;
        if (written < outCap) ++written;
    }
    return written;
}

inline int multiplierResolved(int factorOrZero, const int* legal, int n, int minLive) {
    if (factorOrZero == 1) return 1;
    std::vector<int> grid;
    if (legal != nullptr && n > 0) {
        grid.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            if (legal[i] >= minLive) grid.push_back(legal[i]);
        }
    }
    std::stable_sort(grid.begin(), grid.end());
    if (grid.empty()) return 1;
    int top = grid.back();
    if (factorOrZero == 0) return top;
    for (int value : grid) {
        if (value == factorOrZero) return factorOrZero;
    }
    int below = 0;
    int haveBelow = 0;
    for (int value : grid) {
        if (value < factorOrZero) {
            below = value;
            haveBelow = 1;
        }
    }
    if (haveBelow) return below;
    for (int value : grid) {
        if (value > factorOrZero) return value;
    }
    return top;
}

inline int lesserInt(int a, int b) { return a < b ? a : b; }

inline void collectWidths(const int* advertised, int n, int* out, int* count) {
    *count = 0;
    if (advertised == nullptr || n <= 0) return;
    for (int i = 0; i < n; ++i) {
        int width = pcmWidth(advertised[i]);
        int seen = 0;
        for (int j = 0; j < *count; ++j) {
            if (out[j] == width) seen = 1;
        }
        if (!seen && *count < 4) out[(*count)++] = width;
    }
}

inline int widthHas(const int* widths, int n, int value) {
    for (int i = 0; i < n; ++i) {
        if (widths[i] == value) return 1;
    }
    return 0;
}

inline int widthMax(const int* widths, int n) {
    int best = widths[0];
    for (int i = 1; i < n; ++i) {
        if (widths[i] > best) best = widths[i];
    }
    return best;
}

inline int dacAllowed(const int* advertised, int n, int packedBits, int* out, int cap) {
    int widths[4];
    int widthCount = 0;
    collectWidths(advertised, n, widths, &widthCount);
    if (widthCount == 0) return 0;
    int packed = pcmWidth(packedBits);
    int tmp[4];
    int tmpCount = 0;
    if (packed >= 32) {
        if (widthHas(widths, widthCount, 32))
            tmp[tmpCount++] = 32;
        else
            tmp[tmpCount++] = widthMax(widths, widthCount);
    } else {
        if (packed <= 16 && widthHas(widths, widthCount, 16)) tmp[tmpCount++] = 16;
        if (widthHas(widths, widthCount, 24)) tmp[tmpCount++] = 24;
        if (widthHas(widths, widthCount, 32)) tmp[tmpCount++] = 32;
        if (tmpCount == 0) tmp[tmpCount++] = widthMax(widths, widthCount);
    }
    int written = tmpCount < cap ? tmpCount : cap;
    if (written < 0) written = 0;
    if (out != nullptr) {
        for (int i = 0; i < written; ++i) out[i] = tmp[i];
    }
    return written;
}

inline constexpr char kAlways24HelpBody[] =
    "Pads 16-bit tracks to 24-bit at the output so switching between 16- and 24-bit tracks at the same sample rate doesn't interrupt playback. 16-bit outputs stay 16-bit; sample-rate changes still reclock.";

inline constexpr char kAlways32HelpBody[] =
    "Pads tracks to 32-bit at the output when all active outputs support 32-bit, so same-rate track changes don't interrupt playback. Outputs limited to 24- or 16-bit stay at that depth; sample-rate changes still reclock.";

inline constexpr const char* kAlways24Help = kAlways24HelpBody;
inline constexpr char kAlways24HelpDSP[] =
    "Applies when DSP is off. "
    "Pads 16-bit tracks to 24-bit at the output so switching between 16- and 24-bit tracks at the same sample rate doesn't interrupt playback. 16-bit outputs stay 16-bit; sample-rate changes still reclock.";

inline constexpr const char* kAlways32Help = kAlways32HelpBody;

inline constexpr char kAlways32HelpDSP[] =
    "Applies when DSP is off. "
    "Pads tracks to 32-bit at the output when all active outputs support 32-bit, so same-rate track changes don't interrupt playback. Outputs limited to 24- or 16-bit stay at that depth; sample-rate changes still reclock.";

inline int writePickerChoices(const int* shown, int shownCount, int* out, int cap) {
    int written = cap < shownCount ? cap : shownCount;
    if (written < 0) written = 0;
    if (out != nullptr) {
        for (int i = 0; i < written; ++i) out[i] = shown[i];
    }
    return written;
}
inline int choiceHasValue(const int* choices, int count, int value) {
    for (int i = 0; i < count; ++i) {
        if (choices[i] == value) return 1;
    }
    return 0;
}
inline int dspOutputAllowed(int rendererMax, int* out, int cap) {
    if (rendererMax >= 32) {
        if (out != nullptr && cap >= 1) out[0] = 24;
        if (out != nullptr && cap >= 2) out[1] = 32;
        return cap >= 2 ? 2 : (cap > 0 ? cap : 0);
    }
    if (rendererMax >= 24) {
        if (out != nullptr && cap >= 1) out[0] = 24;
        return cap > 0 ? 1 : 0;
    }
    return 0;
}

inline int dspFollowingWidth(int rendererMax) {
    int choices[2];
    int count = dspOutputAllowed(rendererMax, choices, 2);
    return count == 0 ? 16 : choices[count - 1];
}

inline int dspClampWidth(int pick, int rendererMax) {
    if (pick == 0) return dspFollowingWidth(rendererMax);
    int choices[2];
    int count = dspOutputAllowed(rendererMax, choices, 2);
    if (choiceHasValue(choices, count, pick)) return pick;
    return count == 0 ? 16 : choices[count - 1];
}

inline int dspEnabledWidth(int bits, int rendererMax) {
    int choices[2];
    int count = dspOutputAllowed(rendererMax, choices, 2);
    if (count == 0) return 0;
    if (bits == 0) return 1;
    return choiceHasValue(choices, count, pcmWidth(bits));
}

inline int dacFollowingWidth(int packedBits, const int* advertised, int advertisedCount) {
    int widths[4];
    int widthCount = 0;
    collectWidths(advertised, advertisedCount, widths, &widthCount);
    int input = pcmWidth(packedBits);
    if (widthHas(widths, widthCount, input)) return input;
    if (input <= 16 && widthHas(widths, widthCount, 24)) return 24;
    if (widthHas(widths, widthCount, 32)) return 32;
    return widthCount == 0 ? input : widthMax(widths, widthCount);
}

#include "AudioDeadlinePolicyInternalStreamCap.hpp"
