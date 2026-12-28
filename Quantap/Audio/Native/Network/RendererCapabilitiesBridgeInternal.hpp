#pragma once

#include "RendererCapabilitiesBridge.h"

#include "AudioDeadlinePolicy.h"
#include "MixPlaybackBridge.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace quantap {
namespace renderer_bridge {

inline int on(bool v) { return v ? 1 : 0; }

inline int widthOf(int bits) { return quantap_pcm_width(bits); }

inline double minRate() { return quantap_pcm_min_rate(); }

inline int rateMatch(double a, double b) { return quantap_hal_rate_matches(a, b); }

inline int modeMatch(
    double aRate, int aDepth, int aCh, int aFloat, double bRate, int bDepth, int bCh, int bFloat) {
    return on(
        widthOf(aDepth) == widthOf(bDepth) && aCh == bCh && aFloat == bFloat && rateMatch(aRate, bRate));
}

struct Mode {
    double rate = 0;
    int depth = 0;
    int channels = 2;
};

inline int fillModes(
    int pcmRateOpen,
    int channels,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    double srcRate,
    int srcDepth,
    int keeping,
    std::vector<Mode>& out) {
    out.clear();
    if (!keeping && pcmRateOpen) return 0;
    const int ch = channels > 0 ? std::max(channels, 2) : 2;
    if (modeRates != nullptr && modeDepths != nullptr && modeCount > 0) {
        out.reserve(static_cast<size_t>(modeCount));
        for (int i = 0; i < modeCount; ++i) {
            out.push_back(Mode{modeRates[i], widthOf(modeDepths[i]), ch});
        }
        return static_cast<int>(out.size());
    }
    if ((rates == nullptr || rateCount <= 0) && (bitDepths == nullptr || depthCount <= 0)) {
        return 0;
    }
    std::vector<double> rs;
    if (rates == nullptr || rateCount <= 0) {
        if (!keeping) return 0;
        rs = {srcRate};
    } else {
        rs.assign(rates, rates + rateCount);
    }
    std::vector<int> ds;
    if (bitDepths == nullptr || depthCount <= 0) {
        ds = keeping ? std::vector<int>{widthOf(srcDepth)} : std::vector<int>{16, 24};
    } else {
        ds.reserve(static_cast<size_t>(depthCount));
        for (int i = 0; i < depthCount; ++i) ds.push_back(widthOf(bitDepths[i]));
    }
    out.reserve(rs.size() * ds.size());
    for (double r : rs) {
        for (int d : ds) out.push_back(Mode{r, d, ch});
    }
    return static_cast<int>(out.size());
}

inline int fillAdvertised(
    int pcmRateOpen,
    int channels,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    std::vector<Mode>& out) {
    return fillModes(
        pcmRateOpen, channels, rates, rateCount, bitDepths, depthCount, modeRates, modeDepths,
        modeCount, 0, 0, 0, out);
}

inline int fillKeeping(
    int channels,
    double srcRate,
    int srcDepth,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    std::vector<Mode>& out) {
    return fillModes(
        0, channels, rates, rateCount, bitDepths, depthCount, modeRates, modeDepths, modeCount,
        srcRate, srcDepth, 1, out);
}

inline Mode* highest(std::vector<Mode>& grid) {
    if (grid.empty()) return nullptr;
    Mode* best = &grid[0];
    for (size_t i = 1; i < grid.size(); ++i) {
        if (quantap_hal_rate_matches(grid[i].rate, best->rate) == 0) {
            if (grid[i].rate > best->rate) best = &grid[i];
        } else if (grid[i].depth > best->depth) {
            best = &grid[i];
        }
    }
    return best;
}

inline void writeModes(const std::vector<Mode>& modes, QuantapStreamMode* out, int cap, int* count) {
    int n = static_cast<int>(modes.size());
    if (n > cap) n = cap;
    if (out != nullptr) {
        for (int i = 0; i < n; ++i) {
            out[i].sampleRate = modes[static_cast<size_t>(i)].rate;
            out[i].bitDepth = modes[static_cast<size_t>(i)].depth;
            out[i].channels = modes[static_cast<size_t>(i)].channels;
        }
    }
    if (count) *count = n;
}

inline void writeSortedGrid(
    std::vector<double>& rates,
    std::vector<int>& depths,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount) {
    std::sort(rates.begin(), rates.end());
    std::sort(depths.begin(), depths.end());
    int rn = static_cast<int>(rates.size());
    if (rn > outRateCap) rn = outRateCap;
    if (outRates && rn > 0) std::copy_n(rates.begin(), rn, outRates);
    *outRateCount = rn;
    int dn = static_cast<int>(depths.size());
    if (dn > outDepthCap) dn = outDepthCap;
    if (outDepths && dn > 0) std::copy_n(depths.begin(), dn, outDepths);
    *outDepthCount = dn;
}

inline void copyCapsFromModes(
    const std::vector<Mode>& shared,
    int channels,
    int* outChannels,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount,
    QuantapStreamMode* outModes,
    int outModeCap,
    int* outModeCount) {
    *outChannels = channels;
    std::vector<double> rates;
    std::vector<int> depths;
    for (const Mode& m : shared) {
        bool haveR = false;
        for (double r : rates) {
            if (rateMatch(r, m.rate)) {
                haveR = true;
                break;
            }
        }
        if (!haveR) rates.push_back(m.rate);
        if (std::find(depths.begin(), depths.end(), m.depth) == depths.end()) {
            depths.push_back(m.depth);
        }
    }
    writeSortedGrid(rates, depths, outRates, outRateCap, outRateCount, outDepths, outDepthCap, outDepthCount);
    writeModes(shared, outModes, outModeCap, outModeCount);
}

inline int copyOtherGrid(
    int channels,
    int pcmOpen,
    const double* rates,
    int rateCount,
    const int* depths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    int* outChannels,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount,
    QuantapStreamMode* outModes,
    int outModeCap,
    int* outModeCount) {
    *outChannels = channels > 0 ? std::max(channels, 2) : 2;
    int rn = rateCount;
    if (rn > outRateCap) rn = outRateCap;
    if (outRates && rates && rn > 0) std::copy_n(rates, rn, outRates);
    *outRateCount = rn;
    int dn = depthCount;
    if (dn > outDepthCap) dn = outDepthCap;
    if (outDepths && depths) {
        for (int i = 0; i < dn; ++i) outDepths[i] = widthOf(depths[i]);
    }
    *outDepthCount = dn;
    std::vector<Mode> grid;
    fillAdvertised(
        pcmOpen, channels, rates, rateCount, depths, depthCount, modeRates, modeDepths, modeCount,
        grid);
    writeModes(grid, outModes, outModeCap, outModeCount);
    return 1;
}

inline double paramDouble(const std::string& entry, const char* name) {
    const std::string key = std::string(name) + "=";
    const size_t at = entry.find(key);
    if (at == std::string::npos) return -1.0;
    size_t i = at + key.size();
    std::string digits;
    while (i < entry.size()) {
        char c = entry[i];
        if ((c >= '0' && c <= '9') || c == '.')
            digits.push_back(c);
        else
            break;
        ++i;
    }
    if (digits.empty()) return -1.0;
    return std::strtod(digits.c_str(), nullptr);
}

inline double numericRate(const std::string& entry) {
    double r = paramDouble(entry, "rate");
    if (r >= 0) return r;
    r = paramDouble(entry, "samplerate");
    if (r >= 0) return r;
    return paramDouble(entry, "samplingfrequency");
}

inline bool contains(const std::string& hay, const char* needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace renderer_bridge
} // namespace quantap
