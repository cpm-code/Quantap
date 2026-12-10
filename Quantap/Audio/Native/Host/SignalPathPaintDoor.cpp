#include "SignalPathPaintDoor.h"

#include "FixedText.hpp"

#include "DSPPolicyDoor.h"
#include "PaintTable.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace {

const char* trim(const char* s) {
    if (s == nullptr) {
        return "";
    }
    while (*s == ' ' || *s == '\t' || *s == '\n') {
        ++s;
    }
    return s;
}

int isDash(const char* s) {
    return std::strcmp(trim(s), "—") == 0 ? 1 : 0;
}

void addHop(QuantapSignalPathPaint* out, int32_t id, const char* detail, int32_t tone) {
    if (out->hopCount >= 8) {
        return;
    }
    QuantapSignalPathHopPaint* hop = &out->hops[out->hopCount++];
    hop->id = id;
    paintCopy(hop->detail, sizeof(hop->detail), detail);
    hop->tone = tone;
}

const char* orDash(const char* s) {
    const char* t = trim(s);
    return (*t == '\0') ? "—" : t;
}

void hygieneDetail(
    int hasSnapshot,
    int looksConfirmedLossless,
    int musicHasConflicts,
    int streamQualityIsHiRes,
    int losslessEnabled,
    int soundVolume,
    char* out,
    int cap) {
    if (hasSnapshot == 0 || looksConfirmedLossless != 0 || musicHasConflicts == 0) {
        paintCopy(out, std::size_t(cap), "");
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
        paintCopy(vol, sizeof(vol), "—");
    } else {
        (void)formatInto(vol, "{:d}%", int(soundVolume));
    }
    (void)formatInto(std::span<char>(out, size_t(cap)), "{} · {}", quality, vol);
}

} // namespace

extern "C" {

void quantap_signal_path_music_hygiene_detail(
    int hasSnapshot,
    int looksConfirmedLossless,
    int musicHasConflicts,
    int streamQualityIsHiRes,
    int losslessEnabled,
    int soundVolume,
    char* out,
    int cap) {
    hygieneDetail(
        hasSnapshot,
        looksConfirmedLossless,
        musicHasConflicts,
        streamQualityIsHiRes,
        losslessEnabled,
        soundVolume,
        out,
        cap);
}

void quantap_signal_path_sink_detail(const char* deviceName, char* out, int cap) {
    const char* t = trim(deviceName);
    if (*t == '\0' || std::strcmp(t, "—") == 0) {
        paintCopy(out, std::size_t(cap), "—");
        return;
    }
    const char* last = t;
    for (const char* p = t; *p; ++p) {
        if (*p == ' ' || *p == '\t') {
            const char* n = p + 1;
            while (*n == ' ' || *n == '\t') {
                ++n;
            }
            if (*n != '\0') {
                last = n;
            }
        }
    }
    (void)formatInto(std::span<char>(out, size_t(cap)), "DAC · {}", last);
}

void quantap_signal_path_dsp_filter_name(
    const char* matchedPreset,
    int convolve,
    int phase,
    int multiplier,
    char* out,
    int cap) {
    const char* name = trim(matchedPreset);
    const char* base = (*name == '\0') ? "Live" : name;
    const int L = multiplier > 1 ? multiplier : 1;
    if (quantap_dsp_applies_halfband(convolve, phase, L) != 0) {
        (void)formatInto(std::span<char>(out, size_t(cap)), "{} half-band", base);
        return;
    }
    paintCopy(out, std::size_t(cap), base);
}

void quantap_signal_path_dsp_status_filter_short(const char* filterName, char* out, int cap) {
    char buf[80];
    paintCopy(buf, sizeof(buf), trim(filterName));
    size_t n = std::strlen(buf);
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
        buf[--n] = '\0';
    }
    const char* suffix = " half-band";
    const size_t sl = std::strlen(suffix);
    if (n >= sl) {
        int same = 1;
        for (size_t i = 0; i < sl; ++i) {
            const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(buf[n - sl + i])));
            const char b = suffix[i];
            if (a != b) {
                same = 0;
                break;
            }
        }
        if (same != 0) {
            n -= sl;
            buf[n] = '\0';
            while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
                buf[--n] = '\0';
            }
        }
    }
    paintCopy(out, std::size_t(cap), buf);
}

int quantap_signal_path_paints_on(int sessionEnabled, int livePipelineAttached) {
    return (sessionEnabled != 0 && livePipelineAttached != 0) ? 1 : 0;
}

int quantap_signal_path_dsp_paints_live(int dspOn, int hunting, int dacAccepting) {
    return (dspOn != 0 && (hunting == 0 || dacAccepting != 0)) ? 1 : 0;
}

void quantap_signal_path_idle(QuantapSignalPathPaint* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapSignalPathPaint{};
    for (int32_t id = 0; id < quantapSignalPathHopCount; ++id) {
        addHop(out, id, "—", quantapSignalPathToneNeutral);
    }
}

void quantap_signal_path_paint(
    const QuantapSignalPathFacts* facts,
    QuantapSignalPathPaint* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapSignalPathPaint{};
    if (facts == nullptr) {
        quantap_signal_path_idle(out);
        return;
    }
    out->generation = facts->generation;
    const int mayGreen = (facts->hunting == 0 && facts->musicUnsafe == 0) ? 1 : 0;
    const int provenGreen = (mayGreen != 0 && facts->sourceProven != 0)
                                ? quantapSignalPathToneGreen
                                : quantapSignalPathToneNeutral;

    if (facts->musicUnsafe != 0 && facts->musicConflictDetail[0] != '\0') {
        addHop(out, quantapSignalPathHopMusic, facts->musicConflictDetail, quantapSignalPathToneRed);
    } else {
        char hygiene[80];
        hygieneDetail(
            facts->hasMusicSnapshot,
            facts->looksConfirmedLossless,
            facts->musicHasConflicts,
            facts->streamQualityIsHiRes,
            facts->losslessEnabled,
            facts->soundVolume,
            hygiene,
            int(sizeof(hygiene)));
        // Music tracks hygiene only — a hunt does not make a clean feed look unproved.
        const int32_t tone = (facts->musicUnsafe != 0)
                                 ? quantapSignalPathToneNeutral
                                 : quantapSignalPathToneGreen;
        addHop(out, quantapSignalPathHopMusic, hygiene, tone);
    }

    addHop(out, quantapSignalPathHopMix, orDash(facts->mixDetail), provenGreen);
    addHop(out, quantapSignalPathHopSource, orDash(facts->sourceDetail), provenGreen);

    if (facts->dspOn != 0) {
        const int L = facts->dspMultiplier > 1 ? facts->dspMultiplier : 1;
        char shortName[80];
        quantap_signal_path_dsp_status_filter_short(
            facts->dspFilterName, shortName, int(sizeof(shortName)));
        char detail[80];
        if (L <= 1) {
            paintCopy(detail, sizeof(detail), "×1 bypass");
        } else if (shortName[0] != '\0') {
            (void)formatInto(detail, "×{:d} {}", L, shortName);
        } else {
            (void)formatInto(detail, "×{:d}", L);
        }
        const char* conv = trim(facts->convolutionName);
        if (L > 1 && *conv != '\0') {
            char withConv[80];
            (void)formatInto(withConv, "{} Conv {}", detail, conv);
            paintCopy(detail, sizeof(detail), withConv);
        }
        addHop(out, quantapSignalPathHopDSP, detail, quantapSignalPathToneBlue);
    }

    // A known egress rate stays visible while the grid hunts. Only a missing rate is a dash.
    const char* egress = orDash(facts->egressDetail);
    const int egressGreen = (provenGreen == quantapSignalPathToneGreen && isDash(egress) == 0 && *trim(facts->egressDetail) != '\0')
                                ? 1
                                : 0;
    addHop(
        out,
        quantapSignalPathHopEgress,
        egress,
        egressGreen != 0 ? quantapSignalPathToneGreen : quantapSignalPathToneNeutral);

    addHop(
        out,
        quantapSignalPathHopSink,
        orDash(facts->sinkDetail),
        (provenGreen == quantapSignalPathToneGreen && facts->sinkArmed != 0)
            ? quantapSignalPathToneGreen
            : quantapSignalPathToneNeutral);

    if (facts->volumeIsDAC != 0) {
        addHop(out, quantapSignalPathHopVolume, "DAC", provenGreen);
    } else if (facts->hunting != 0 || facts->musicUnsafe != 0) {
        addHop(out, quantapSignalPathHopVolume, "Software", quantapSignalPathToneNeutral);
    } else {
        addHop(out, quantapSignalPathHopVolume, "Software", quantapSignalPathToneAmber);
    }
}

} // extern "C"
