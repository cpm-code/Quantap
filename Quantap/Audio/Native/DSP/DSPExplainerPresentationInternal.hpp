#pragma once

#include "DSPParameterPresentationBridge.h"
#include "DSPPolicyBridge.h"
#include "DSPKernelBridge.h"
#include "PresentationTable.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include "FixedText.hpp"
#include <span>

struct DSPExplainerCodeText {
    int32_t code{};
    const char* text{};
};

struct DSPExplainerPhaseLabelRow {
    int32_t code{};
    const char* hearing{};
    const char* phase{};
};

inline const char* dspExplainerLabel(std::span<const DSPExplainerCodeText> rows, int code, const char* fallback) {
    const DSPExplainerCodeText* row = presentationFindByCode(rows, int32_t(code));
    return row != nullptr && row->text != nullptr ? row->text : fallback;
}

inline constexpr auto kHearingTaps = std::to_array<DSPExplainerCodeText>({
    {.code = 16384, .text = "16k"},
    {.code = 32768, .text = "32k"},
    {.code = 65536, .text = "64k"},
    {.code = 131072, .text = "128k"},
    {.code = 262144, .text = "256k"},
    {.code = 1048576, .text = "1M"},
});

inline constexpr auto kHearingLimit = std::to_array<DSPExplainerCodeText>({
    {.code = quantapDSPLimitCeilingTight, .text = "−0.05 dBFS"},
    {.code = quantapDSPLimitCeilingDACMargin, .text = "−0.3 dBFS"},
});

inline constexpr auto kHearingPhase = std::to_array<DSPExplainerPhaseLabelRow>({
    {.code = quantapDSPPhaseLinear, .hearing = "delayed", .phase = "linear-phase"},
    {.code = quantapDSPPhasePassbandLinear, .hearing = "mostly on time", .phase = "passband-linear"},
    {.code = quantapDSPPhaseIntermediate, .hearing = "in between", .phase = "intermediate-phase"},
    {.code = quantapDSPPhaseMinimum, .hearing = "on time", .phase = "min-phase"},
    {.code = quantapDSPPhaseMaximum, .hearing = "later than linear", .phase = "max-phase"},
    {.code = quantapDSPPhaseApodizing, .hearing = "delayed, softer top", .phase = "apodizing"},
    {.code = quantapDSPPhaseMainLobe, .hearing = "on time", .phase = "main-lobe"},
    {.code = quantapDSPPhaseGaussian, .hearing = "on time", .phase = "gaussian"},
    {.code = quantapDSPPhaseHybridBands, .hearing = "bass delayed", .phase = "hybrid-bands"},
    {.code = quantapDSPPhaseHybridTransient, .hearing = "hits on time", .phase = "hybrid-transients"},
});

inline constexpr auto kHearingProto = std::to_array<DSPExplainerCodeText>({
    {.code = quantapDSPPrototypeKaiser, .text = "Kaiser"},
    {.code = quantapDSPPrototypeRemez, .text = "Remez"},
});

inline constexpr auto kHearingPass = std::to_array<DSPExplainerCodeText>({
    {.code = quantapDSPPassbandSteep, .text = "99%"},
    {.code = quantapDSPPassbandSox, .text = "95%"},
    {.code = quantapDSPPassbandRelaxed, .text = "90%"},
});

inline void dspExplainerFormatSeconds(char* dst, size_t cap, double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0005) {
        presentationCopy(dst, cap, "0 ms");
        return;
    }
    if (seconds < 1) {
        (void)formatInto(std::span<char>(dst, cap), "{:.0f} ms", seconds * 1000.0);
        return;
    }
    if (seconds < 10) {
        (void)formatInto(std::span<char>(dst, cap), "{:.2f} s", seconds);
        return;
    }
    (void)formatInto(std::span<char>(dst, cap), "{:.1f} s", seconds);
}

inline void dspExplainerTapsLabel(char* dst, size_t cap, int taps) {
    if (const DSPExplainerCodeText* row = presentationFindByCode(std::span{kHearingTaps}, int32_t(taps))) {
        presentationCopy(dst, cap, row->text);
        return;
    }
    (void)formatInto(std::span<char>(dst, cap), "{:d}k", (taps > 0 ? taps : 0) / 1000);
}

inline void dspExplainerTrimCaption(char* dst, size_t cap, double trimDb) {
    if (!std::isfinite(trimDb) || std::fabs(trimDb) < 0.05) {
        presentationCopy(dst, cap, "0 dB");
        return;
    }
    (void)formatInto(std::span<char>(dst, cap), "{:+.1f} dB", trimDb);
}

inline const char* dspExplainerLimitPicker(double db) {
    return dspExplainerLabel(kHearingLimit, quantap_dsp_limit_ceiling_clamp(db), "−0.1 dBFS");
}

inline const char* dspExplainerPhaseField(int phase, const char* DSPExplainerPhaseLabelRow::* field, const char* fallback) {
    if (const DSPExplainerPhaseLabelRow* row = presentationFindByCode(std::span{kHearingPhase}, int32_t(phase))) {
        const char* text = row->*field;
        if (text != nullptr) return text;
    }
    return fallback;
}

inline const char* dspExplainerShort(int phase) {
    return dspExplainerPhaseField(phase, &DSPExplainerPhaseLabelRow::hearing, "on time");
}

inline const char* dspExplainerPhaseShort(int phase) {
    return dspExplainerPhaseField(phase, &DSPExplainerPhaseLabelRow::phase, "min-phase");
}

inline const char* dspExplainerProtoShort(int prototype) {
    return dspExplainerLabel(kHearingProto, prototype, "Hann");
}

inline const char* dspExplainerPassShort(int passband) {
    return dspExplainerLabel(kHearingPass, passband, "brick-wall");
}

inline const char* dspExplainerPassPicker(int passband) {
    return dspExplainerLabel(kHearingPass, passband, "Brick-wall");
}

inline void dspExplainerAddChip(QuantapDSPExplainerStoryPresentation* out, const char* text) {
    if (out->chipCount >= 8) {
        return;
    }
    presentationCopy(out->chipsBuf[out->chipCount], sizeof(out->chipsBuf[0]), text);
    out->chipCount += 1;
}
