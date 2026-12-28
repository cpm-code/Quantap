#include "StagePathPresentationBridge.h"

#include "AudioDeadlinePolicy.h"
#include "TapDepthBridge.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "RendererCapabilitiesBridge.h"
#include "SilenceKindBridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>

namespace {

struct TapPayloadRow {
    int32_t code{-1};
    const char* persist{nullptr};
    const char* badge{"INT24"};
    const char* cleanHopWord{"bit-perfect"};
    int32_t saveCaseBitDepth{24};
    int32_t isInt16{0};
    int32_t nativeBitDepth{-1};

    void fill(QuantapTapPayloadPresentation* out) const {
        presentationCopy(out->badge, sizeof(out->badge), badge);
        presentationCopy(out->cleanHopWord, sizeof(out->cleanHopWord), cleanHopWord);
        out->saveCaseBitDepth = saveCaseBitDepth;
        out->isInt16 = isInt16;
    }
};

constexpr auto kPayload = std::to_array<TapPayloadRow>({
    {quantapTapPayloadInt16, "INT16", "INT16", "bit-perfect", 16, 1, 16},
    {quantapTapPayloadInt24, "INT24", "INT24", "bit-perfect", 24, 0, 24},
    {quantapTapPayloadFloat24, nullptr, "INT24", "bit-perfect", 24, 0, 24},
    {quantapTapPayloadModified24, "MOD24", "MOD24", "bit-perfect", -1, 0, 24},
});

constexpr int32_t huntCadenceHop(const QuantapTapHopChromeFacts& f) {
    return (f.huntActive != 0 || f.isStreamingHunt != 0) ? 1 : 0;
}

constexpr int32_t mayPaint(const QuantapTapHopChromeFacts& f) {
    if (f.scrubProving != 0 || f.huntActive != 0 || f.isStreamingHunt != 0) return 0;
    if (f.streaming != 0) return f.tapHasGridLock != 0 ? 1 : 0;
    if (f.tapHasGridLock != 0 || f.gridPhaseIdle != 0) return 1;
    return 0;
}

void paintSourceGate(QuantapTapHopChromePresentation* out, const QuantapTapHopChromeFacts& f, int32_t cadence) {
    if (f.scrubProving != 0)
        out->sourceGate = 1;
    else if (cadence != 0)
        out->sourceGate = 2;
    else if (f.tapHasGridLock == 0 && f.gridOffMusicLive != 0)
        out->sourceGate = 2;
}

struct LabelToneHelp {
    const char* label;
    int32_t tone;
    int32_t helpCode;
};

LabelToneHelp labelToneHelpFor(
    const QuantapTapHopChromeFacts& f,
    int32_t cadence,
    int32_t paint,
    int32_t pausedClean,
    int32_t pausedSilent,
    const char* clean) {
    if (f.noData != 0) {
        const int32_t tone = (f.streaming != 0 && f.musicPlaying != 0) ? 2 : 0;
        return {"no data", tone, 6};
    }
    // Locked bit-perfect holds through silent bursts; SRC still overrides.
    if (f.silent != 0 && f.tapHasGridLock != 0 && f.endpointLimited == 0 &&
        f.slidingOff == 0 && f.gridOffMusicLive == 0 && f.scrubProving == 0) {
        return {clean, 1, 0};
    }
    if (f.silent != 0) return {"silent", 0, 0};
    if (cadence != 0) {
        if (f.slidingOff != 0 || f.gridOffMusicLive != 0) {
            const int32_t help = (f.tapHasGridLock == 0 && f.gridOffMusicLive != 0) ? 1 : 0;
            return {"off-grid", 2, help};
        }
        return {"proving", 0, 2};
    }
    if (pausedClean != 0) return {clean, 1, 0};
    if (pausedSilent != 0) return {"paused", 0, 3};
    if (f.scrubProving != 0) return {"proving", 0, 4};
    if (f.endpointLimited != 0) return {"SRC", 2, 0};
    // Keep locked Source green during brief scrub-allowance off-grid windows (ScrubActivityDot marks it).
    if (f.tapHasGridLock != 0 && f.musicPlaying != 0 && (f.slidingOff != 0 || f.gridOffMusicLive != 0)) {
        return {clean, 1, 0};
    }
    if (f.slidingOff != 0 || f.gridOffMusicLive != 0) {
        const int32_t help = (f.tapHasGridLock == 0 && f.gridOffMusicLive != 0) ? 1 : 0;
        return {"off-grid", 2, help};
    }
    if (f.slidingOn != 0 && paint != 0) return {clean, 1, 0};
    if (f.slidingBuilding != 0) return {"proving", 0, 0};
    return {"no data", 0, 6};
}

} // namespace

extern "C" {

QuantapTapIdentify quantap_tap_identify(
    int32_t modified,
    int32_t isInt16,
    int32_t isInt24) {
    const int32_t grid = (isInt16 != 0 || isInt24 != 0 || modified != 0) ? 2 : 0;
    QuantapTapIdentify out{};
    if (modified != 0) {
        out.ingestCode = quantapHopWidthFloat32;
        out.gridCode = grid;
        return out;
    }
    if (isInt16 != 0) {
        out.ingestCode = quantapHopWidthInt16;
        out.gridCode = grid;
        return out;
    }
    if (isInt24 != 0) {
        out.ingestCode = quantapHopWidthInt24;
        out.gridCode = grid;
        return out;
    }
    out.ingestCode = quantapHopWidthFloat32;
    out.gridCode = 0;
    return out;
}

int32_t quantap_tap_given_help(
    int32_t lock24,
    const char* nativeLabel,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return 0;
    const char* label = nativeLabel != nullptr ? nativeLabel : "";
    const char* text = (lock24 != 0 && std::strcmp(label, "int16") == 0)
                           ? "Always-24: Source stays int16 on int32 pipe. Renderer/DAC egress widens to 24."
                           : "Handoff follows Source native 16/24.";
    presentationCopy(buf, std::size_t(cap), text);
    return int32_t(std::strlen(buf));
}

void quantap_dsp_hop_idle(QuantapDSPHop* out) {
    if (out == nullptr) return;
    *out = QuantapDSPHop{};
    out->onCode = 0;
    out->inputCode = quantapHopWidthUnknown;
    out->processCode = quantapHopWidthUnknown;
    out->outputCode = quantapHopWidthUnknown;
    presentationCopy(out->inputHelpBuf, sizeof(out->inputHelpBuf), "DSP idle — not in the path.");
    presentationCopy(out->processHelpBuf, sizeof(out->processHelpBuf), "Process idle");
    presentationCopy(out->outputHelpBuf, sizeof(out->outputHelpBuf), "DSP idle — not in the path.");
}

void quantap_dsp_hop_live(
    int32_t ingestCode,
    const char* ingestRate,
    const char* ingestHelp,
    const char* playRate,
    int32_t outputBits,
    QuantapDSPHop* out) {
    if (out == nullptr) return;
    *out = QuantapDSPHop{};
    const int32_t outCode = (outputBits >= 32) ? quantapHopWidthInt32 : quantapHopWidthInt24;
    const char* outLabel = (outputBits >= 32) ? "int32" : "int24";
    out->onCode = 1;
    out->inputCode = ingestCode;
    out->processCode = quantapHopWidthFloat64;
    out->outputCode = outCode;
    presentationCopy(out->inputRateBuf, sizeof(out->inputRateBuf), ingestRate);
    presentationCopy(out->outputRateBuf, sizeof(out->outputRateBuf), playRate);
    presentationCopy(out->inputHelpBuf, sizeof(out->inputHelpBuf), ingestHelp);
    presentationCopy(out->processHelpBuf, sizeof(out->processHelpBuf), "64-bit floating-point DSP (PEQ, oversampling filter, and dithering).");
    (void)formatInto(out->outputHelpBuf, "Quantized {} at Source×L.", outLabel);
}

QuantapTapPayloadPresentation quantap_tap_payload_presentation(int32_t bridgeCode) {
    QuantapTapPayloadPresentation p{};
    TapPayloadRow{}.fill(&p);
    if (const TapPayloadRow* row = presentationFindByCode(std::span{kPayload}, bridgeCode)) row->fill(&p);
    return p;
}

int32_t quantap_tap_payload_native_bit_depth(int32_t bridgeCode, int32_t fallback) {
    if (const TapPayloadRow* row = presentationFindByCode(std::span{kPayload}, bridgeCode); row && row->nativeBitDepth >= 0)
        return row->nativeBitDepth;
    return int32_t(quantap_tap_width(int(fallback)));
}

int32_t quantap_tap_payload_from_badge(const char* badge) {
    return presentationParse(badge, std::span{kPayload});
}

void quantap_tap_hop_chrome_presentation(
    const QuantapTapHopChromeFacts* facts,
    const char* cleanWord,
    QuantapTapHopChromePresentation* out) {
    if (out == nullptr) return;
    presentationClear(out);
    if (facts == nullptr) {
        presentationCopy(out->label, sizeof(out->label), "no data");
        out->helpCode = 6;
        return;
    }
    const QuantapTapHopChromeFacts f = *facts;
    const char* clean = (cleanWord != nullptr && cleanWord[0] != '\0') ? cleanWord : "bit-perfect";
    const int32_t cadence = huntCadenceHop(f);
    const int32_t paint = mayPaint(f);
    out->huntCadenceHop = cadence;
    out->mayPaintSliding = paint;
    const int32_t lockedHold =
        (f.tapHasGridLock != 0 && f.noData == 0 && f.endpointLimited == 0 && f.scrubProving == 0)
            ? 1
            : 0;
    out->showsBitPerfect =
        (lockedHold != 0 ||
         (paint != 0 && f.noData == 0 && f.silent == 0 && f.slidingOn != 0 && f.slidingOff == 0))
            ? 1
            : 0;

    paintSourceGate(out, f, cadence);
    const int32_t pausedClean = (f.musicPlaying == 0 && f.slidingOn != 0 && paint != 0) ? 1 : 0;
    const int32_t pausedSilent = (f.musicPlaying == 0 && pausedClean == 0) ? 1 : 0;

    const LabelToneHelp lth = labelToneHelpFor(f, cadence, paint, pausedClean, pausedSilent, clean);
    presentationCopy(out->label, sizeof(out->label), lth.label);
    out->tone = lth.tone;
    out->helpCode = lth.helpCode;
    // Locked silence (silent flag or zeros burst) is not SRC; no-data/dropped still override.
    if (f.noData != 0 || f.musicPlaying == 0 || f.silent != 0) return;
    if (lockedHold != 0) {
        const QuantapSilenceVerdict holdSv = quantap_silence_unpack(f.silence);
        if (holdSv.kind == 0 || holdSv.kind == quantapSilenceKindZeros) return;
    }
    const QuantapSilenceVerdict sv = quantap_silence_unpack(f.silence);
    if (cadence != 0 && sv.kind != quantapSilenceKindNoInput) return;
    char label[sizeof(out->label)];
    const int32_t tone = quantap_silence_presentation(f.silence, quantapSilenceCardSource, label, sizeof(label), nullptr, 0);
    if (tone < 0) return;
    presentationCopy(out->label, sizeof(out->label), sv.kind == quantapSilenceKindNoInput ? "no data" : label);
    out->tone = tone;
    out->helpCode = 5;
}

int32_t quantap_source_ioproc_row_presentation(
    int32_t taken,
    int32_t used,
    int32_t budget,
    double measuredHz,
    double expectedHz,
    int32_t lost,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return 0;
    const int x = std::max(0, int(taken));
    const int y = std::max(0, int(used));
    const int n = std::max(0, int(budget));
    const double minR = quantap_pcm_min_rate();
    if (lost != 0) {
        std::snprintf(buf, std::size_t(cap), "%d/%d/%d \xC2\xB7 cadence lost", x, y, n);
        return int32_t(std::strlen(buf));
    }
    if (std::isfinite(measuredHz) && measuredHz > 0.0 && std::isfinite(expectedHz) && expectedHz >= minR) {
        const double pct = std::clamp((measuredHz - expectedHz) / expectedHz * 100.0, -999.9, 999.9);
        const double tenths = std::round(pct * 10.0) / 10.0;
        if (std::fabs(tenths) < 0.05) {
            std::snprintf(buf, std::size_t(cap), "%d/%d/%d \xC2\xB7 cadence  0.0%% off", x, y, n);
        } else {
            std::snprintf(buf, std::size_t(cap), "%d/%d/%d \xC2\xB7 cadence %+.1f%% off", x, y, n, tenths);
        }
        return int32_t(std::strlen(buf));
    }
    std::snprintf(buf, std::size_t(cap), "%d/%d/%d \xC2\xB7 cadence \xE2\x80\x94", x, y, n);
    return int32_t(std::strlen(buf));
}

} // extern "C"
