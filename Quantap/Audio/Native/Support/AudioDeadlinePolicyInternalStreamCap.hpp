#pragma once

#include "AudioDeadlinePolicyInternal.hpp"

template <typename Elem, typename Key, typename Valid, typename ToKey, typename IsExact, typename IsAtMost, typename TieLow, typename TieHigh>
inline Key streamCapPick(
    Key source, const Elem* available, int count,
    Valid valid, ToKey toKey, IsExact isExact, IsAtMost isAtMost, TieLow tieLow, TieHigh tieHigh) {
    if (available == nullptr || count <= 0) return source;
    Key lowest = source;
    bool any = false, haveExact = false, haveNotAbove = false;
    Key exact = source, notAbove = source;
    for (int i = 0; i < count; ++i) {
        if (!valid(available[i])) continue;
        const Key key = toKey(available[i]);
        if (!any || tieLow(key, lowest)) lowest = key;
        any = true;
        if (isExact(key, source) && (!haveExact || tieLow(key, exact))) {
            exact = key;
            haveExact = true;
        }
        if (isAtMost(key, source) && (!haveNotAbove || tieHigh(key, notAbove))) {
            notAbove = key;
            haveNotAbove = true;
        }
    }
    if (!any) return source;
    if (haveExact) return exact;
    if (haveNotAbove) return notAbove;
    return lowest;
}
inline double streamCapRate(double source, const double* available, int count) {
    const double src = sanitizedRate(source, kPCMMinRate);
    return streamCapPick(
        src, available, count,
        [](double rate) { return rate >= kPCMMinRate; },
        [](double rate) { return rate; },
        [](double rate, double want) { return quantap_hal_rate_matches(rate, want) != 0; },
        [](double rate, double want) { return rate <= want + 1.0; },
        [](double a, double b) { return a < b; }, [](double a, double b) { return a > b; });
}

inline int streamCapDepth(int source, const int* available, int count) {
    const int want = pcmWidth(source);
    return streamCapPick(
        want, available, count,
        [](int) { return true; }, [](int depth) { return pcmWidth(depth); },
        [](int depth, int w) { return depth == w; }, [](int depth, int w) { return depth <= w; },
        [](int a, int b) { return a < b; }, [](int a, int b) { return a > b; });
}

inline int resolvedMultiplier(
    int typed, int factorOrZero, int rawMode, const PCMFormatCapsView& caps, int ratesEmpty,
    double nativeSanitized, const int* allowed, int allowedCount, int minLive) {
    if (typed) {
        if (factorOrZero == 1) return 1;
        if (caps.isUnknown || ratesEmpty || caps.pcmRateOpen) {
            if (factorOrZero == 0) return 1;
            if (allowed != nullptr) {
                for (int i = 0; i < allowedCount; ++i)
                    if (allowed[i] == factorOrZero) return factorOrZero;
            }
            return 1;
        }
    } else if (caps.isUnknown || ratesEmpty || caps.pcmRateOpen) {
        if (allowed != nullptr) {
            for (int i = 0; i < allowedCount; ++i)
                if (allowed[i] == rawMode) return rawMode;
        }
        return 1;
    }
    std::vector<int> legal(static_cast<size_t>(allowedCount > 0 ? allowedCount : 0));
    const int legalCount = (legal.empty() || ratesEmpty)
                               ? 0
                               : fillLegal(caps, nativeSanitized, allowed, allowedCount, legal.data(), static_cast<int>(legal.size()));
    if (typed) {
        return multiplierResolved(factorOrZero, legal.empty() ? nullptr : legal.data(), legalCount, minLive);
    }
    int maxL = 1;
    if (legalCount > 0) {
        const int last = legal[static_cast<size_t>(legalCount - 1)];
        maxL = last > 1 ? last : 1;
    }
    return rawMode < maxL ? rawMode : maxL;
}
