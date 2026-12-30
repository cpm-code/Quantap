#include "DSPParameterPresentationBridge.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <span>

namespace {

constexpr auto kPhase = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPPhaseLinear, .persist = "linear", .picker = "Linear-phase", .explainerPicker = "Delayed (linear-phase)", .shortLabel = "linear-phase", .explainerShort = "delayed", .explainerCaption = "Audio arrives after the filter fills. Ring before and after hits.", .menuSection = quantapDSPPhaseMenuPhase},
    {.code = quantapDSPPhasePassbandLinear, .persist = "passbandLinear", .picker = "Passband linear", .explainerPicker = "Linear in-band (passband-linear)", .shortLabel = "passband-linear", .explainerShort = "mostly on time", .explainerCaption = "Shorter wait than full linear-phase. Less ring before hits.", .menuSection = quantapDSPPhaseMenuPhase},
    {.code = quantapDSPPhaseIntermediate, .persist = "intermediate", .picker = "Intermediate-phase", .explainerPicker = "In between (intermediate-phase)", .shortLabel = "intermediate-phase", .explainerShort = "in between", .explainerCaption = "Wait sits between on-time and full linear-phase. Some ring before hits.", .menuSection = quantapDSPPhaseMenuPhase},
    {.code = quantapDSPPhaseMinimum, .persist = "minimum", .picker = "Min-phase", .explainerPicker = "On time (min-phase)", .shortLabel = "min-phase", .explainerShort = "on time", .explainerCaption = "Stays in time with the source. Ring after hits, not before.", .menuSection = quantapDSPPhaseMenuPhase},
    {.code = quantapDSPPhaseMaximum, .persist = "maximum", .picker = "Max-phase", .explainerPicker = "Later than linear (max-phase)", .shortLabel = "max-phase", .explainerShort = "later than linear", .explainerCaption = "Later than linear-phase. Almost all ring is before the hit.", .menuSection = quantapDSPPhaseMenuPhase},
    {.code = quantapDSPPhaseApodizing, .persist = "apodizing", .picker = "Apodizing", .explainerPicker = "Delayed, softer top (apodizing)", .shortLabel = "apodizing", .explainerShort = "delayed, softer top", .explainerCaption = "Same wait as linear-phase. Softer top, quieter source ring.", .menuSection = quantapDSPPhaseMenuRinging},
    {.code = quantapDSPPhaseMainLobe, .persist = "mainLobe", .picker = "Main-lobe", .explainerPicker = "On time, no ring (main-lobe)", .shortLabel = "main-lobe", .explainerShort = "on time", .explainerCaption = "Stays in time with the source. No oscillating ring.", .menuSection = quantapDSPPhaseMenuRinging},
    {.code = quantapDSPPhaseGaussian, .persist = "gaussian", .picker = "Gaussian (never-ring)", .explainerPicker = "On time, no ring (Gaussian)", .shortLabel = "gaussian", .explainerShort = "on time", .explainerCaption = "Stays in time with the source. No oscillating ring; softer brick wall.", .menuSection = quantapDSPPhaseMenuRinging},
    {.code = quantapDSPPhaseHybridBands, .persist = "hybridBands", .picker = "Hybrid: bands", .explainerPicker = "Bass delayed, treble on time (Hybrid: bands)", .shortLabel = "hybrid-bands", .explainerShort = "bass delayed", .explainerCaption = "Bass is linear-phase; treble stays on time. Two filters, lined up.", .menuSection = quantapDSPPhaseMenuHybrid},
    {.code = quantapDSPPhaseHybridTransient, .persist = "hybridTransient", .picker = "Hybrid: transients", .explainerPicker = "Tones delayed, hits on time (Hybrid: transients)", .shortLabel = "hybrid-transients", .explainerShort = "hits on time", .explainerCaption = "Sustained notes ring both sides; hits stay on time (ring-after). Two filters, lined up.", .menuSection = quantapDSPPhaseMenuHybrid},
});

constexpr auto kPhaseMenu = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPPhaseMenuPhase, .persist = "Phase", .explainerShort = "Timing (phase)"},
    {.code = quantapDSPPhaseMenuRinging, .persist = "Less ringing", .explainerShort = "Less ring"},
    {.code = quantapDSPPhaseMenuHybrid, .persist = "Hybrid", .explainerShort = "Two paths (hybrid)"},
});

constexpr auto kPassband = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPPassbandBrickWall, .persist = "brickWall", .picker = "Brick-wall", .explainerPicker = "Full top (brick-wall)", .shortLabel = "brick-wall", .whatItIs = "Cutoff at original Nyquist.", .nyquistFraction = 1.00, .designCode = 0},
    {.code = quantapDSPPassbandSteep, .persist = "steep", .picker = "99%", .explainerPicker = "A hair under (99%)", .shortLabel = "99%", .whatItIs = "99% of original Nyquist.", .nyquistFraction = 0.99, .designCode = 1},
    {.code = quantapDSPPassbandSox, .persist = "sox", .picker = "95%", .explainerPicker = "A little under (95%)", .shortLabel = "95%", .whatItIs = "95% of original Nyquist.", .nyquistFraction = 0.95, .designCode = 2},
    {.code = quantapDSPPassbandRelaxed, .persist = "relaxed", .picker = "90%", .explainerPicker = "Softer top (90%)", .shortLabel = "90%", .whatItIs = "90% of original Nyquist.", .nyquistFraction = 0.90, .designCode = 3},
});

constexpr auto kToneKind = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPTonePeak, .persist = "peak", .picker = "Peak", .usesGain = 1, .usesTopology = 1, .usesSlope = 0},
    {.code = quantapDSPToneLowShelf, .persist = "lowShelf", .picker = "Low shelf", .usesGain = 1, .usesTopology = 1, .usesSlope = 0},
    {.code = quantapDSPToneHighShelf, .persist = "highShelf", .picker = "High shelf", .usesGain = 1, .usesTopology = 1, .usesSlope = 0},
    {.code = quantapDSPToneLowCut, .persist = "lowCut", .picker = "Low cut", .usesGain = 0, .usesTopology = 1, .usesSlope = 1},
    {.code = quantapDSPToneHighCut, .persist = "highCut", .picker = "High cut", .usesGain = 0, .usesTopology = 1, .usesSlope = 1},
    {.code = quantapDSPToneNotch, .persist = "notch", .picker = "Notch", .usesGain = 0, .usesTopology = 0, .usesSlope = 0},
    {.code = quantapDSPToneBandPass, .persist = "bandPass", .picker = "Band pass", .usesGain = 0, .usesTopology = 0, .usesSlope = 0},
    {.code = quantapDSPToneBandStop, .persist = "bandStop", .picker = "Band stop", .usesGain = 0, .usesTopology = 0, .usesSlope = 0},
});

constexpr auto kDither = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPDitherHPTPDFShaped, .persist = "hpTpdfShaped", .picker = "HP-TPDF + NS", .shortLabel = "HP-TPDF+NS", .whatItIs = "High-pass TPDF + 1st-order shaping. Noise goes up; in-band is quieter at 4×/8×."},
    {.code = quantapDSPDitherHPTPDF, .persist = "hpTpdf", .picker = "HP-TPDF", .shortLabel = "HP-TPDF", .whatItIs = "High-pass TPDF, no error feedback."},
    {.code = quantapDSPDitherTPDF, .persist = "tpdf", .picker = "TPDF", .shortLabel = "TPDF", .whatItIs = "Triangular PDF (±1 LSB)."},
    {.code = quantapDSPDitherRPDF, .persist = "rpdf", .picker = "RPDF", .shortLabel = "RPDF", .whatItIs = "Rectangular PDF (±0.5 LSB). Harmonics can remain."},
    {.code = quantapDSPDitherTruncate, .persist = "truncate", .picker = "Truncate", .shortLabel = "truncate", .whatItIs = "Nearest 24/32-bit integer, no dither. Not bit-perfect Source Out."},
    {.code = quantapDSPDitherPsychoacoustic, .persist = "psychoacoustic", .picker = "Psychoacoustic (16-bit)", .shortLabel = "Psycho-NS", .whatItIs = "3rd-order F-weighted shaping for 16-bit/44.1-48k. Auto-falls back to HP-TPDF+NS at 24/32-bit or above 48 kHz."},
});

constexpr auto kPrototype = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPPrototypeHann, .persist = "hann", .picker = "Hann sinc", .explainerPicker = "Smooth (Hann sinc)", .shortLabel = "Hann", .whatItIs = "Default interpolating sinc window.", .designCode = 0},
    {.code = quantapDSPPrototypeKaiser, .persist = "kaiser", .picker = "Kaiser / Slepian", .explainerPicker = "Deeper silence (Kaiser / Slepian)", .shortLabel = "Kaiser", .whatItIs = "Same cutoff as Hann; deeper stopband.", .designCode = 1},
    {.code = quantapDSPPrototypeRemez, .persist = "remez", .picker = "Remez / WLS", .explainerPicker = "Steepest (Remez / WLS)", .shortLabel = "Remez", .whatItIs = "Steepest stopband.", .designCode = 2},
});

constexpr auto kPhaseMath = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPPhaseMathSoxLerp, .persist = "soxLerp", .picker = "SoX phase lerp", .explainerPicker = "Halfway blend (SoX phase lerp)", .shortLabel = "lerp", .whatItIs = "Blends min-phase and linear delay."},
    {.code = quantapDSPPhaseMathCepstral, .persist = "cepstral", .picker = "Cepstral lifter", .explainerPicker = "Ring-shaped (cepstral lifter)", .shortLabel = "lifter", .whatItIs = "Shapes ring via a cepstral lifter."},
});

constexpr auto kHybridSplit = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPHybridSplitComplementary, .persist = "complementary", .picker = "5 kHz / envelope", .explainerPicker = "5 kHz split (envelope)", .shortLabel = "xo", .whatItIs = "5 kHz split; transients from the envelope."},
    {.code = quantapDSPHybridSplitHPSS, .persist = "hpss", .picker = "HPSS", .explainerPicker = "Tones vs hits (HPSS)", .shortLabel = "HPSS", .whatItIs = "Tones vs hits (STFT median split)."},
});

constexpr auto kConvolve = std::to_array<DSPParameterPresentationRow>({
    {.code = quantapDSPConvolvePolyphase, .persist = "polyphase", .picker = "Polyphase FFT", .explainerPicker = "One filter (polyphase FFT)", .shortLabel = "FIR", .whatItIs = "One interpolator (overlap-add)."},
    {.code = quantapDSPConvolveSpectralMix, .persist = "spectralMix", .picker = "Spectral mix", .explainerPicker = "Shared FFT, two filters (spectral mix)", .shortLabel = "mix", .whatItIs = "Two filters, one FFT — hybrid transients."},
    {.code = quantapDSPConvolveHalfband, .persist = "halfband", .picker = "Halfband cascade", .explainerPicker = "Octave steps (halfband cascade)", .shortLabel = "halfband", .whatItIs = "Octave 2× stages. Kernel phase does not apply."},
    {.code = quantapDSPConvolveBandwidthMix, .persist = "bandwidthMix", .picker = "Transient bandwidth", .explainerPicker = "Tones vs hits (transient bandwidth)", .shortLabel = "bandwidth", .whatItIs = "Brick-wall on tones, 90% on hits."},
});

constexpr auto kAllowedModes = std::to_array<int32_t>({0, 1, 2, 4, 8, 16});

bool isMode(int32_t mode) {
    return std::ranges::find(kAllowedModes, mode) != kAllowedModes.end();
}

void appendRow(QuantapDSPMultiplierPickerRow* out, int cap, int* n, int32_t mode, int32_t lands) {
    if (out == nullptr || *n >= cap) return;
    out[(*n)++] = QuantapDSPMultiplierPickerRow{mode, lands};
}

} // namespace

extern "C" {

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_phase, QuantapDSPParameterPresentation, kPhase)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_phase_menu_section, QuantapDSPParameterPresentation, kPhaseMenu)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_passband, QuantapDSPParameterPresentation, kPassband)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_tone_kind, QuantapDSPParameterPresentation, kToneKind)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_dither, QuantapDSPParameterPresentation, kDither)

int32_t quantap_dsp_multiplier_mode_clamp(int32_t code) {
    return isMode(code) ? code : quantapDSPMultiplierModeAuto;
}

void quantap_dsp_multiplier_mode_picker_label(int32_t mode, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (mode <= 0) {
        presentationCopy(out, std::size_t(cap), "Auto");
        return;
    }
    if (mode == 1) {
        presentationCopy(out, std::size_t(cap), "1\u00d7 (Passthrough)");
        return;
    }
    (void)formatInto(std::span<char>(out, std::size_t(cap)), "{:d}\u00d7", int(mode));
}

int32_t quantap_dsp_multiplier_picker_rows(
    int32_t currentMode,
    const int32_t* allowed,
    int allowedCount,
    int32_t resolved,
    QuantapDSPMultiplierPickerRow* out,
    int cap) {
    if (out == nullptr || cap <= 0) return 0;
    int32_t modes[16];
    int count = 0;
    if (allowed != nullptr) {
        for (int i = 0; i < allowedCount && count < 16; ++i) {
            const int32_t mode = allowed[i];
            if (mode == 0) continue;
            bool seen = false;
            for (int j = 0; j < count; ++j) {
                if (modes[j] == mode) {
                    seen = true;
                    break;
                }
            }
            if (!seen) modes[count++] = mode;
        }
    }
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            if (modes[j] < modes[i]) {
                const int32_t t = modes[i];
                modes[i] = modes[j];
                modes[j] = t;
            }
        }
    }
    bool hasCurrent = false;
    if (currentMode != 0) {
        for (int i = 0; i < count; ++i) {
            if (modes[i] == currentMode) {
                hasCurrent = true;
                break;
            }
        }
    }
    int n = 0;
    for (int i = 0; i < count && n < cap; ++i) {
        appendRow(out, cap, &n, modes[i], -1);
    }
    if (currentMode != 0 && !hasCurrent && n < cap) {
        const int32_t lands = resolved > 1 ? resolved : 1;
        appendRow(out, cap, &n, currentMode, lands);
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                if (out[j].modeCode < out[i].modeCode) {
                    const auto t = out[i];
                    out[i] = out[j];
                    out[j] = t;
                }
            }
        }
    }
    return int32_t(n);
}

void quantap_dsp_multiplier_picker_row_label(
    int32_t mode, int32_t landsOn, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    char self[32];
    quantap_dsp_multiplier_mode_picker_label(mode, self, int(sizeof(self)));
    if (landsOn < 0) {
        presentationCopy(out, std::size_t(cap), self);
        return;
    }
    (void)formatInto(std::span<char>(out, std::size_t(cap)), "{} \u2192 {:d}\u00d7", self, int(landsOn));
}

int32_t quantap_dsp_remote_renderer_menu_parse(
    const char* tag, QuantapDSPRemoteRendererMenu* out) {
    if (out == nullptr) return 0;
    *out = QuantapDSPRemoteRendererMenu{};
    if (tag == nullptr) return 0;
    if (std::strcmp(tag, "off") == 0) {
        out->isOff = 1;
        return 1;
    }
    char* end = nullptr;
    const long n = std::strtol(tag, &end, 10);
    if (end == tag || end == nullptr || *end != '\0' || n > quantap::pcm::kInt32Max) return 0;
    out->modeCode = isMode(int32_t(n)) ? int32_t(n) : 0;
    return 1;
}

void quantap_dsp_remote_renderer_menu_tag(
    int32_t isOff, int32_t mode, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (isOff != 0) {
        presentationCopy(out, std::size_t(cap), "off");
        return;
    }
    (void)formatInto(std::span<char>(out, std::size_t(cap)), "{}", int(mode));
}

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_prototype, QuantapDSPParameterPresentation, kPrototype)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_phase_math, QuantapDSPParameterPresentation, kPhaseMath)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_hybrid_split, QuantapDSPParameterPresentation, kHybridSplit)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_dsp_convolve, QuantapDSPParameterPresentation, kConvolve)

} // extern "C"
