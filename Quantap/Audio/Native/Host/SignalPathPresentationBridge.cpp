#include "SignalPathPresentationBridge.h"
#include "SignalPathPresentationInternal.hpp"

#include "DSPPolicyBridge.h"

#include <cctype>
#include <cstdio>
#include <cstring>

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
    signalPathHygieneDetail(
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
    if (out == nullptr || cap <= 0) return;
    const char* t = signalPathTrim(deviceName);
    if (*t == '\0' || std::strcmp(t, "—") == 0) {
        presentationCopy(out, std::size_t(cap), "—");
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
    if (out == nullptr || cap <= 0) return;
    const char* name = signalPathTrim(matchedPreset);
    const char* base = (*name == '\0') ? "Live" : name;
    const int L = multiplier > 1 ? multiplier : 1;
    if (L <= 1) {
        presentationCopy(out, std::size_t(cap), "Passthrough");
        return;
    }
    if (quantap_dsp_applies_halfband(convolve, phase, L) != 0) {
        (void)formatInto(std::span<char>(out, size_t(cap)), "{} half-band", base);
        return;
    }
    presentationCopy(out, std::size_t(cap), base);
}

void quantap_signal_path_dsp_status_filter_short(const char* filterName, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    char buf[80];
    presentationCopy(buf, sizeof(buf), signalPathTrim(filterName));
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
    presentationCopy(out, std::size_t(cap), buf);
}

int quantap_signal_path_presentations_on(int sessionEnabled, int livePipelineAttached) {
    return (sessionEnabled != 0 && livePipelineAttached != 0) ? 1 : 0;
}

int quantap_signal_path_dsp_presents_live(int dspOn, int hunting, int dacAccepting) {
    return (dspOn != 0 && (hunting == 0 || dacAccepting != 0)) ? 1 : 0;
}

void quantap_signal_path_idle(QuantapSignalPathPresentation* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapSignalPathPresentation{};
    for (int32_t id = 0; id < quantapSignalPathHopCount; ++id) {
        signalPathAddHop(out, id, "—", quantapSignalPathToneNeutral);
    }
}

void quantap_signal_path_presentation(
    const QuantapSignalPathFacts* facts,
    QuantapSignalPathPresentation* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapSignalPathPresentation{};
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
        signalPathAddHop(out, quantapSignalPathHopMusic, facts->musicConflictDetail, quantapSignalPathToneRed);
    } else {
        char hygiene[80];
        signalPathHygieneDetail(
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
        signalPathAddHop(out, quantapSignalPathHopMusic, hygiene, tone);
    }

    signalPathAddHop(out, quantapSignalPathHopMix, signalPathOrDash(facts->mixDetail), provenGreen);
    signalPathAddHop(out, quantapSignalPathHopSource, signalPathOrDash(facts->sourceDetail), provenGreen);

    if (facts->dspOn != 0) {
        const int L = facts->dspMultiplier > 1 ? facts->dspMultiplier : 1;
        char shortName[80];
        quantap_signal_path_dsp_status_filter_short(
            facts->dspFilterName, shortName, int(sizeof(shortName)));
        char detail[80];
        if (L <= 1) {
            presentationCopy(detail, sizeof(detail), "×1 bypass");
        } else if (shortName[0] != '\0') {
            (void)formatInto(detail, "×{:d} {}", L, shortName);
        } else {
            (void)formatInto(detail, "×{:d}", L);
        }
        const char* conv = signalPathTrim(facts->convolutionName);
        if (L > 1 && *conv != '\0') {
            char withConv[80];
            (void)formatInto(withConv, "{} Conv {}", detail, conv);
            presentationCopy(detail, sizeof(detail), withConv);
        }
        signalPathAddHop(out, quantapSignalPathHopDSP, detail, quantapSignalPathToneBlue);
    }

    // A known egress rate stays visible while the grid hunts. Only a missing rate is a dash.
    const char* egress = signalPathOrDash(facts->egressDetail);
    const int egressGreen = (provenGreen == quantapSignalPathToneGreen && signalPathIsDash(egress) == 0 && *signalPathTrim(facts->egressDetail) != '\0')
                                ? 1
                                : 0;
    signalPathAddHop(
        out,
        quantapSignalPathHopEgress,
        egress,
        egressGreen != 0 ? quantapSignalPathToneGreen : quantapSignalPathToneNeutral);

    signalPathAddHop(
        out,
        quantapSignalPathHopSink,
        signalPathOrDash(facts->sinkDetail),
        (provenGreen == quantapSignalPathToneGreen && facts->sinkArmed != 0)
            ? quantapSignalPathToneGreen
            : quantapSignalPathToneNeutral);

    if (facts->volumeIsDAC != 0) {
        signalPathAddHop(out, quantapSignalPathHopVolume, "DAC", provenGreen);
    } else if (facts->hunting != 0 || facts->musicUnsafe != 0) {
        signalPathAddHop(out, quantapSignalPathHopVolume, "Software", quantapSignalPathToneNeutral);
    } else {
        signalPathAddHop(out, quantapSignalPathHopVolume, "Software", quantapSignalPathToneAmber);
    }
}

} // extern "C"
