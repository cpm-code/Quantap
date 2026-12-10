#pragma once

#include "DSPKnobPaintDoor.h"
#include "DSPPolicyDoor.h"
#include "DSPKernelDoor.h"
#include "PaintTable.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include "FixedText.hpp"
#include <span>

struct DSPHearingCodeText {
    int32_t code{};
    const char* text{};
};

struct DSPHearingPhaseLabelRow {
    int32_t code{};
    const char* hearing{};
    const char* phase{};
};

inline const char* dspHearingLabel(std::span<const DSPHearingCodeText> rows, int code, const char* fallback) {
    const DSPHearingCodeText* row = paintFindByCode(rows, int32_t(code));
    return row != nullptr && row->text != nullptr ? row->text : fallback;
}

inline constexpr auto kHearingTaps = std::to_array<DSPHearingCodeText>({
    {.code = 16384, .text = "16k"},
    {.code = 32768, .text = "32k"},
    {.code = 65536, .text = "64k"},
    {.code = 131072, .text = "128k"},
    {.code = 262144, .text = "256k"},
    {.code = 1048576, .text = "1M"},
});

inline constexpr auto kHearingLimit = std::to_array<DSPHearingCodeText>({
    {.code = quantapDSPLimitCeilingTight, .text = "−0.05 dBFS"},
    {.code = quantapDSPLimitCeilingDACMargin, .text = "−0.3 dBFS"},
});

inline constexpr auto kHearingPhase = std::to_array<DSPHearingPhaseLabelRow>({
    {.code = quantapDSPPhaseLinear, .hearing = "later", .phase = "linear-phase"},
    {.code = quantapDSPPhasePassbandLinear, .hearing = "mostly with Music", .phase = "passband-linear"},
    {.code = quantapDSPPhaseIntermediate, .hearing = "in between", .phase = "intermediate-phase"},
    {.code = quantapDSPPhaseMinimum, .hearing = "with Music", .phase = "min-phase"},
    {.code = quantapDSPPhaseMaximum, .hearing = "later than linear", .phase = "max-phase"},
    {.code = quantapDSPPhaseApodizing, .hearing = "later, softer top", .phase = "apodizing"},
    {.code = quantapDSPPhaseMainLobe, .hearing = "with Music", .phase = "main-lobe"},
    {.code = quantapDSPPhaseGaussian, .hearing = "with Music", .phase = "gaussian"},
    {.code = quantapDSPPhaseHybridBands, .hearing = "bass later", .phase = "hybrid-bands"},
    {.code = quantapDSPPhaseHybridTransient, .hearing = "hits with Music", .phase = "hybrid-transients"},
});

inline constexpr auto kHearingProto = std::to_array<DSPHearingCodeText>({
    {.code = quantapDSPPrototypeKaiser, .text = "Kaiser"},
    {.code = quantapDSPPrototypeRemez, .text = "Remez"},
});

inline constexpr auto kHearingPass = std::to_array<DSPHearingCodeText>({
    {.code = quantapDSPPassbandSteep, .text = "99%"},
    {.code = quantapDSPPassbandSox, .text = "95%"},
    {.code = quantapDSPPassbandRelaxed, .text = "90%"},
});

inline void dspHearingFormatSeconds(char* dst, size_t cap, double seconds) {
    if (seconds < 0.0005) {
        paintCopy(dst, cap, "0 ms");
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

inline void dspHearingTapsLabel(char* dst, size_t cap, int taps) {
    if (const DSPHearingCodeText* row = paintFindByCode(std::span{kHearingTaps}, int32_t(taps))) {
        paintCopy(dst, cap, row->text);
        return;
    }
    (void)formatInto(std::span<char>(dst, cap), "{:d}k", (taps > 0 ? taps : 0) / 1000);
}

inline void dspHearingTrimCaption(char* dst, size_t cap, double trimDb) {
    if (std::fabs(trimDb) < 0.05) {
        paintCopy(dst, cap, "0 dB");
        return;
    }
    (void)formatInto(std::span<char>(dst, cap), "{:+.1f} dB", trimDb);
}

inline const char* dspHearingLimitPicker(double db) {
    return dspHearingLabel(kHearingLimit, quantap_dsp_limit_ceiling_clamp(db), "−0.1 dBFS");
}

inline const char* dspHearingPhaseField(int phase, const char* DSPHearingPhaseLabelRow::* field, const char* fallback) {
    if (const DSPHearingPhaseLabelRow* row = paintFindByCode(std::span{kHearingPhase}, int32_t(phase))) {
        const char* text = row->*field;
        if (text != nullptr) return text;
    }
    return fallback;
}

inline const char* dspHearingShort(int phase) {
    return dspHearingPhaseField(phase, &DSPHearingPhaseLabelRow::hearing, "with Music");
}

inline const char* dspHearingPhaseShort(int phase) {
    return dspHearingPhaseField(phase, &DSPHearingPhaseLabelRow::phase, "min-phase");
}

inline const char* dspHearingProtoShort(int prototype) {
    return dspHearingLabel(kHearingProto, prototype, "Hann");
}

inline const char* dspHearingPassShort(int passband) {
    return dspHearingLabel(kHearingPass, passband, "brick-wall");
}

inline const char* dspHearingPassPicker(int passband) {
    return dspHearingLabel(kHearingPass, passband, "Brick-wall");
}

inline void dspHearingAddChip(QuantapDSPHearingStoryPaint* out, const char* text) {
    if (out->chipCount >= 8) {
        return;
    }
    paintCopy(out->chipsBuf[out->chipCount], sizeof(out->chipsBuf[0]), text);
    out->chipCount += 1;
}
