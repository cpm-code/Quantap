#pragma once

#include "SignalPathPresentationBridge.h"
#include "PresentationTable.hpp"

#include <cctype>
#include "FixedText.hpp"
#include <cstring>

inline void signalPathCopy(char* dst, int cap, const char* src) {
    presentationCopy(dst, cap > 0 ? std::size_t(cap) : 0, src);
}

inline const char* signalPathTrim(const char* s) {
    if (s == nullptr) {
        return "";
    }
    while (*s == ' ' || *s == '\t' || *s == '\n') {
        ++s;
    }
    return s;
}

inline int signalPathIsDash(const char* s) {
    return std::strcmp(signalPathTrim(s), "—") == 0 ? 1 : 0;
}

inline void signalPathAddHop(QuantapSignalPathPresentation* out, int32_t id, const char* detail, int32_t tone) {
    if (out->hopCount >= 8) {
        return;
    }
    QuantapSignalPathHopPresentation* hop = &out->hops[out->hopCount++];
    hop->id = id;
    signalPathCopy(hop->detail, int(sizeof(hop->detail)), detail);
    hop->tone = tone;
}

inline const char* signalPathOrDash(const char* s) {
    const char* t = signalPathTrim(s);
    return (*t == '\0') ? "—" : t;
}

inline void signalPathHygieneDetail(
    int hasSnapshot,
    int looksConfirmedLossless,
    int musicHasConflicts,
    int streamQualityIsHiRes,
    int losslessEnabled,
    int soundVolume,
    char* out,
    int cap) {
    if (out == nullptr || cap <= 0) {
        return;
    }
    if (hasSnapshot == 0 || looksConfirmedLossless != 0 || musicHasConflicts == 0) {
        signalPathCopy(out, cap, "");
        return;
    }
    const char* quality = "—";
    if (streamQualityIsHiRes != 0) {
        quality = "Hi-Res";
    } else if (losslessEnabled == 0) {
        quality = "Lossy";
    } else if (losslessEnabled == 1) {
        quality = "Lossless";
    }
    char vol[16];
    if (soundVolume < 0) {
        signalPathCopy(vol, int(sizeof(vol)), "—");
    } else {
        (void)formatInto(vol, "{:d}%", int(soundVolume));
    }
    (void)formatInto(std::span<char>(out, size_t(cap)), "{} · {}", quality, vol);
}
