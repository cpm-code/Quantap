#include "SpectrumParameterPresentationBridge.h"
#include "PresentationTable.hpp"
#include "SpectrumFFT.h"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <span>
#include "QuantapPCMWord.hpp"

constexpr auto kEnable = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumEnableOff, .persist = "off", .picker = "Off", .help = "Analyser off (zero FFT overhead; level meters stay active)."},
    {.code = quantapSpectrumEnableOn, .persist = "on", .picker = "On", .help = "Live spectrum FFT updated at up to 120 Hz.", .flagA = 1},
});

constexpr auto kPushWork = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumPushWorkMetersAndFFT, .persist = "metersAndFFT", .flagA = 1, .flagB = 1},
    {.code = quantapSpectrumPushWorkFFTOnly, .persist = "fftOnly", .flagB = 1},
    {.code = quantapSpectrumPushWorkMetersOnly, .persist = "metersOnly", .flagA = 1},
});

constexpr auto kFFTJob = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumFFTJobTap, .persist = "tap", .help = " FIR-peak Hold while DSP is live.", .flagA = 1}, // prefix chrome short help
    {.code = quantapSpectrumFFTJobDSP, .persist = "dsp", .help = "Interpolator output at Source\xc3\x97L, before the quantizer."},
    {.code = quantapSpectrumFFTJobShaped, .persist = "shaped", .help = "Packed quantizer output at Source\xc3\x97L, after HP-TPDF+NS."},
    {.code = quantapSpectrumFFTJobCompare, .persist = "compare", .help = "Second interpolator while A/B compare is live."},
    {.code = quantapSpectrumFFTJobHold, .persist = "hold", .help = "Hold ZOH at Source\xc3\x97L."},
    {.code = quantapSpectrumFFTJobTone, .persist = "tone", .help = "PEQ: Source after the PEQ curve, on Source's timing. Empty while PEQ or DSP is off."},
    {.code = quantapSpectrumFFTJobSolo, .persist = "solo", .help = "Hold ZOH minus DSP Unshaped (Hold after PEQ while PEQ shapes)."},
});

constexpr auto kFFTFanout = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumFFTFanoutSerial, .persist = "serial", .help = "One core. Used when only one overlay hop is ready."},
    {.code = quantapSpectrumFFTFanoutConcurrent, .persist = "concurrent", .help = "Independent overlay FFTs on utility cores.", .flagA = 1},
});

constexpr auto kPlotFloor = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumPlotFloorAuto, .persist = "auto", .picker = "Auto", .help = "dBFS plot floor follows Source Out grid: floor = bit mark (−96.33 @ 16-bit, −144.49 @ 24-bit). Idle (no grid yet) stays −110 until Source Out is known."},
    {.code = quantapSpectrumPlotFloorDBFS110, .persist = "dbfs110", .picker = "−110", .help = "Fixed −110 to 0 dBFS range. The 16-bit floor (−96.3 dB) appears in-range; the 24-bit floor (−144.5 dB) is pinned to the bottom edge."},
});

constexpr auto kMetering = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumMeteringDBFS, .persist = "dbfs", .picker = "dBFS", .help = "Unbiased sample peak / RMS. Plot floor is the Floor picker (Auto / −110); metering bias stays dBFS.", .numeric = -110},
    {.code = quantapSpectrumMeteringDBFS30, .persist = "dbfs30", .picker = "dBFS.30", .help = "Unbiased. Scale −30…0.", .numeric = -30},
    {.code = quantapSpectrumMeteringDBFS15, .persist = "dbfs15", .picker = "dBFS.15", .help = "Unbiased. Scale −15…0.", .numeric = -15},
    {.code = quantapSpectrumMeteringK20, .persist = "k20", .picker = "K-20", .help = "Bob Katz K-20. RMS τ 600 ms, unweighted. Meter 0 = −20 dBFS.", .numeric = -40, .intNumeric = 20, .flagA = 1},
    {.code = quantapSpectrumMeteringK14, .persist = "k14", .picker = "K-14", .help = "K-14. RMS τ 600 ms. Meter 0 = −14 dBFS.", .numeric = -28, .intNumeric = 14, .flagA = 1},
    {.code = quantapSpectrumMeteringK12, .persist = "k12", .picker = "K-12", .help = "K-12. RMS τ 600 ms. Meter 0 = −12 dBFS.", .numeric = -24, .intNumeric = 12, .flagA = 1},
    {.code = quantapSpectrumMeteringLUFSML, .persist = "lufsML", .picker = "LUFS ML", .help = "EBU R128 momentary (400 ms, K-weighted). Integr is gated loudness.", .numeric = -36, .intNumeric = 9, .flagB = 1},
    {.code = quantapSpectrumMeteringLUFSSL, .persist = "lufsSL", .picker = "LUFS SL", .help = "EBU R128 short-term (3 s, K-weighted). Integr is gated loudness.", .numeric = -36, .intNumeric = 9, .flagB = 1},
});

extern "C" {

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_enable, QuantapSpectrumParameterPresentation, kEnable)

void quantap_spectrum_push_work_presentation(int32_t code, QuantapSpectrumParameterPresentation* out) {
    presentationFromTable(out, std::span{kPushWork}, code);
}

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_fft_job, QuantapSpectrumParameterPresentation, kFFTJob)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_fft_fanout, QuantapSpectrumParameterPresentation, kFFTFanout)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_plot_floor, QuantapSpectrumParameterPresentation, kPlotFloor)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_metering, QuantapSpectrumParameterPresentation, kMetering)

int quantap_spectrum_metering_grid_levels(
    double floor, double ceiling, double step, double* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    if (!std::isfinite(floor) || !std::isfinite(ceiling) || !std::isfinite(step) || step < 1.0 ||
        !(ceiling > floor)) {
        return 0;
    }
    const double span = ceiling - floor;
    if (!std::isfinite(span) || span / step > 64.0) return 0;
    const int budget = int(std::ceil(span / step)) + 1;
    if (budget > 64) return 0;
    int n = 0;
    int iters = 0;
    double db = ceiling;
    while (db > floor && iters < 64) {
        if (db - floor >= step * 0.5) {
            if (n >= cap) return n;
            out[n++] = db;
        }
        db -= step;
        ++iters;
    }
    if (n >= cap) return n;
    out[n++] = floor;
    return n;
}

} // extern "C"

constexpr auto kChannel = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumChannelSum, .persist = "sum", .picker = "L+R", .help = "Average of L and R. Default mix view.", .intNumeric = quantapSpectrumFFTChannelSum, .flagA = quantapSpectrumChannelRight},
    {.code = quantapSpectrumChannelLeft, .persist = "left", .picker = "L", .help = "Left only.", .intNumeric = quantapSpectrumFFTChannelLeft, .flagA = quantapSpectrumChannelRight},
    {.code = quantapSpectrumChannelRight, .persist = "right", .picker = "R", .help = "Right only.", .intNumeric = quantapSpectrumFFTChannelRight, .flagA = quantapSpectrumChannelLeft},
    {.code = quantapSpectrumChannelBoth, .persist = "both", .picker = "L&R", .help = "Left, with Right drawn underneath.", .intNumeric = quantapSpectrumFFTChannelLeft, .flagA = quantapSpectrumChannelRight, .flagB = 1},
    {.code = quantapSpectrumChannelDifference, .persist = "difference", .picker = "L−R", .help = "(L−R)/2. Stereo difference.", .intNumeric = quantapSpectrumFFTChannelDifference, .flagA = quantapSpectrumChannelRight},
});

constexpr auto kSecondary = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumSecondaryNone, .persist = "none", .picker = "Off", .help = "Live trace only."},
    {.code = quantapSpectrumSecondaryRealtimeMax, .persist = "realtimeMax", .picker = "Peak", .help = "Real-time maximum. Holds 1.7 s, then falls."},
    {.code = quantapSpectrumSecondaryAllTimeMax, .persist = "allTimeMax", .picker = "Max", .help = "All-time maximum since Reset."},
});

constexpr auto kWindow = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumWindowHann, .persist = "hann", .picker = "Hann", .help = "Low leakage. Coherent gain 0.5. ENBW 1.5 bins. Default.", .intNumeric = quantapSpectrumFFTWindowHann},
    {.code = quantapSpectrumWindowBlackman, .persist = "blackman", .picker = "Blackman", .help = "Lowest leakage, widest main lobe. Coherent gain 0.42. ENBW \xe2\x89\x88 1.73 bins.", .intNumeric = quantapSpectrumFFTWindowBlackman},
    {.code = quantapSpectrumWindowRectangular, .persist = "rectangular", .picker = "Rectangular", .help = "No taper. Highest leakage. Coherent gain 1. ENBW 1 bin.", .intNumeric = quantapSpectrumFFTWindowRectangular},
});

extern "C" {

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_channel, QuantapSpectrumParameterPresentation, kChannel)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_secondary, QuantapSpectrumParameterPresentation, kSecondary)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_window, QuantapSpectrumParameterPresentation, kWindow)

int32_t quantap_spectrum_window_fft_kernel(int32_t code) {
    QuantapSpectrumParameterPresentation paint{};
    quantap_spectrum_window_presentation(code, &paint);
    if (paint.persistBuf[0] == '\0') {
        return quantapSpectrumFFTWindowHann;
    }
    return paint.intNumeric;
}

int32_t quantap_spectrum_channel_fft_kernel(int32_t code) {
    QuantapSpectrumParameterPresentation paint{};
    quantap_spectrum_channel_presentation(code, &paint);
    if (paint.persistBuf[0] == '\0') {
        return quantapSpectrumFFTChannelSum;
    }
    return paint.intNumeric;
}

} // extern "C"

namespace {

constexpr auto kSlope = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumSlopeNone, .persist = "none", .picker = "0 dB/oct", .help = "Unweighted. White noise looks flat. Bass looks louder.", .numeric = 0},
    {.code = quantapSpectrumSlopePink, .persist = "pink", .picker = "3 dB/oct", .help = "Pink. 3 dB/octave, pivot 1 kHz.", .numeric = 3},
});

constexpr auto kAveraging = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumAveragingNone, .persist = "none", .picker = "Off", .help = "Each hop replaces the trace. Fastest transients. Default.", .numeric = 1},
    {.code = quantapSpectrumAveragingFast, .persist = "fast", .picker = "Fast", .help = "Light average. α 0.40.", .numeric = 0.40},
    {.code = quantapSpectrumAveragingSlow, .persist = "slow", .picker = "Slow", .help = "Heavy average. α 0.05. Stable tilt, slow to move.", .numeric = 0.05},
    {.code = quantapSpectrumAveragingInfinite, .persist = "infinite", .picker = "Inf", .help = "Running mean since Reset. Never forgets.", .numeric = 0, .flagA = 1},
});

constexpr auto kSmoothing = std::to_array<SpectrumParameterPresentationRow>({
    {.code = quantapSpectrumSmoothingNone, .persist = "none", .picker = "Off", .help = "Raw FFT bins. Sharpest notches. Default.", .numeric = 0},
    {.code = quantapSpectrumSmoothingTwelfth, .persist = "twelfth", .picker = "1/12 oct", .help = "1/12 octave. Fine EQ work.", .numeric = 1.0 / 12},
    {.code = quantapSpectrumSmoothingSixth, .persist = "sixth", .picker = "1/6 oct", .help = "1/6 octave.", .numeric = 1.0 / 6},
    {.code = quantapSpectrumSmoothingThird, .persist = "third", .picker = "1/3 oct", .help = "1/3 octave. RTA-style.", .numeric = 1.0 / 3},
    {.code = quantapSpectrumSmoothingOctave, .persist = "octave", .picker = "1 oct", .help = "Full octave. Broadest tilt.", .numeric = 1},
});

constexpr auto kSourceOut = std::to_array<PresentationScatterRow>({
    {.code = 16, .label = "16-bit", .help = "16-bit integer source analyzed in 64-bit floating-point after capture packing."},
    {.code = 24, .label = "24-bit", .help = "24-bit integer source analyzed in 64-bit floating-point after capture packing."},
});

constexpr auto kDSPAlign = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumDSPAlignTapNow, .persist = "tapNow", .help = "Source at the IOProc. DSP overlay lags the FIR (and limiter)."},
    {.code = quantapSpectrumDSPAlignFIRPeak, .persist = "firPeak", .help = "Delay-aligned Source from the Hold feed. Same instant as interpolator output."},
});

constexpr auto kLegendItems = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumLegendItemTap, .persist = "tap", .r = 0.04, .g = 0.52, .b = 1},
    {.code = quantapSpectrumLegendItemDSP, .persist = "dsp", .r = 0.19, .g = 0.69, .b = 0.78},
    {.code = quantapSpectrumLegendItemShaped, .persist = "shaped", .r = 0.30, .g = 0.85, .b = 0.45},
    {.code = quantapSpectrumLegendItemBypassHold, .persist = "bypassHold", .r = 0.69, .g = 0.32, .b = 0.87},
    {.code = quantapSpectrumLegendItemTone, .persist = "tone", .r = 0.35, .g = 0.34, .b = 0.84},
    {.code = quantapSpectrumLegendItemSoloDelta, .persist = "soloDelta", .r = 1, .g = 0.18, .b = 0.33},
    {.code = quantapSpectrumLegendItemPeak, .persist = "peak", .label = "Peak", .help = "Orange peak on the primary hop. Click to cycle: Off \u2192 Peak (1.7 s hold) \u2192 Max (all-time, cleared by Reset).", .r = 1, .g = 0.58, .b = 0},
    {.code = quantapSpectrumLegendItemUnderlay, .persist = "underlay", .label = "Under", .help = "Right under Left in the L&R channel view. Set it with the channel chip.", .r = 0.19, .g = 0.69, .b = 0.78},
    {.code = quantapSpectrumLegendItemKernel, .persist = "kernel", .label = "Kernel", .r = 1, .g = 0.78, .b = 0.20},
    {.code = quantapSpectrumLegendItemNyquist, .persist = "nyquist", .label = "Nyquist", .r = 1, .g = 0.86, .b = 0.25},
});

constexpr auto kDeltaMarks = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumDeltaMarkAbove, .persist = "above", .label = "Above", .help = "Positive \u0394, teal. Extra energy versus the reference.", .r = 0.19, .g = 0.69, .b = 0.78},
    {.code = quantapSpectrumDeltaMarkBelow, .persist = "below", .label = "Below", .help = "Negative \u0394, orange. Less energy than the reference.", .r = 1, .g = 0.58, .b = 0},
    {.code = quantapSpectrumDeltaMarkNyquist, .persist = "nyquist", .label = "Nyquist", .help = "Source Nyquist on this plot, and the dashed DSP Nyquist while DSP is live.", .r = 1, .g = 0.86, .b = 0.25},
});

constexpr auto kKernelBand = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumKernelBandPassband, .persist = "passband", .label = "Pass", .help = "Live kernel passband. Ends at Source Nyquist \u00d7 passband fraction."},
    {.code = quantapSpectrumKernelBandTransition, .persist = "transition", .label = "X", .help = "Passband edge to Source Nyquist. Empty when the kernel is brick-wall."},
    {.code = quantapSpectrumKernelBandImages, .persist = "images", .label = "Images", .help = "Source Nyquist to DSP Nyquist. Allow-imaging lights this; otherwise the FIR should kill it."},
    {.code = quantapSpectrumKernelBandUltrasonic, .persist = "ultrasonic", .label = "NS", .help = "Upper DSP half at L\u22654, where HP-TPDF+NS piles. Empty at 2\u00d7 (no NS)."},
});

constexpr auto kClockMismatch = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumClockMismatchMatch, .persist = "match", .label = "Music=Source", .help = "Grid hunt / Music rate matches Source FFT sample rate."},
    {.code = quantapSpectrumClockMismatchLogAboveTap, .persist = "logAboveTap", .label = "Music>Source", .help = "Music rate is higher than Source IO. Grid hunt may still be holding."},
    {.code = quantapSpectrumClockMismatchTapAboveLog, .persist = "tapAboveLog", .label = "Source>Music", .help = "Source FFT is a higher rate than the Music / hunt clock."},
    {.code = quantapSpectrumClockMismatchUnknown, .persist = "unknown", .label = "\u2014", .help = "Need a Music/hunt rate \u2265 44.1 kHz and a Source FFT \u2265 44.1 kHz."},
});

constexpr auto kCombKind = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumCombKindNone, .persist = "none", .label = "Program", .help = "No regular comb. Music or silence."},
    {.code = quantapSpectrumCombKindComb, .persist = "comb", .label = "PRBS", .help = "Evenly spaced FFT peaks. Play Quantap walking-bit / PRBS looks like this."},
});

constexpr auto kLastStageView = std::to_array<PresentationScatterRow>({
    {.code = quantapSpectrumLastStageViewOff, .persist = "off", .label = "\u2014", .help = "DSP off. No last-stage."},
    {.code = quantapSpectrumLastStageViewHPTPDF, .persist = "hpTpdf", .label = "HP-TPDF", .help = "L=2. High-pass TPDF only. Nyquist too low for noise shaping.", .aux = 1},
    {.code = quantapSpectrumLastStageViewHPTPDFShaped, .persist = "hpTpdfShaped", .label = "HP-TPDF+NS", .help = "L\u22654. High-pass TPDF plus 1st-order NS. Pile lives in the ultrasonic band.", .aux = 2},
});

constexpr int32_t kLegendMaxCode = 9;
constexpr int32_t kDeltaMarkMaxCode = 2;

} // namespace

extern "C" {

QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_slope, QuantapSpectrumParameterPresentation, kSlope)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_averaging, QuantapSpectrumParameterPresentation, kAveraging)
QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(quantap_spectrum_smoothing, QuantapSpectrumParameterPresentation, kSmoothing)

int32_t quantap_spectrum_source_out_clamped_bits(int32_t bits) {
    return bits <= 16 ? 16 : 24;
}

void quantap_spectrum_source_out_presentation(
    int32_t bits, char* picker, int pickerCap, char* help, int helpCap) {
    const int32_t code = bits <= 16 ? 16 : 24;
    char discard[1];
    presentationScatter(code, std::span{kSourceOut},
                        discard, 0,
                        picker, pickerCap > 0 ? std::size_t(pickerCap) : 0,
                        help, helpCap > 0 ? std::size_t(helpCap) : 0,
                        nullptr, nullptr, nullptr);
}

double quantap_spectrum_source_out_scale(int32_t bits) {
    return bits <= 16 ? quantap::pcm::kInt16FullScale : quantap::pcm::kInt24FullScale;
}

void quantap_spectrum_dsp_align_presentation(
    int32_t code, char* persist, int persistCap, char* help, int helpCap) {
    presentationScatter(code, std::span{kDSPAlign},
                        persist, persistCap > 0 ? std::size_t(persistCap) : 0,
                        nullptr, 0,
                        help, helpCap > 0 ? std::size_t(helpCap) : 0,
                        nullptr, nullptr, nullptr,
                        presentationFindByCode(std::span{kDSPAlign}, quantapSpectrumDSPAlignFIRPeak));
}

int32_t quantap_spectrum_dsp_align_parse(const char* raw) {
    return presentationParse(raw, std::span{kDSPAlign});
}

int32_t quantap_spectrum_dsp_align_uses_hold_feed(int32_t code) {
    return code == quantapSpectrumDSPAlignFIRPeak ? 1 : 0;
}

int32_t quantap_spectrum_dsp_align_tap_lane(int32_t dspLive, uint64_t holdPublished) {
    return (dspLive != 0 && holdPublished > 0) ? quantapSpectrumDSPAlignFIRPeak : quantapSpectrumDSPAlignTapNow;
}

int32_t quantap_spectrum_dsp_align_dsp_hop_frames(int32_t tapHop, int32_t multiplier) {
    const int32_t hop = tapHop > 1 ? tapHop : 1;
    const int32_t L = multiplier > 1 ? multiplier : 1;
    const int64_t prod = static_cast<int64_t>(hop) * static_cast<int64_t>(L);
    return static_cast<int32_t>(std::min<int64_t>(prod, quantap::pcm::kInt32Max));
}

int32_t quantap_spectrum_dsp_align_hold_hop_frames(int32_t tapHop) {
    return tapHop > 1 ? tapHop : 1;
}

double quantap_spectrum_hold_dsp_sample_rate(double tapRate, int32_t multiplier, int32_t tapRateLive) {
    if (tapRateLive == 0) return 0;
    const int32_t copies = multiplier > 0 ? multiplier : 1;
    return tapRate * double(copies);
}

int32_t quantap_spectrum_hold_tap_frames_for_fft(int32_t fftSize, int32_t multiplier) {
    const int32_t n = fftSize > 0 ? fftSize : 0;
    if (n == 0) return 0;
    const int32_t copies = multiplier > 0 ? multiplier : 1;
    const int32_t frames = n / copies;
    return frames > 1 ? frames : 1;
}

void quantap_spectrum_legend_item_presentation(
    int32_t code, char* persist, int persistCap,
    char* label, int labelCap, char* help, int helpCap,
    double* r, double* g, double* b) {
    presentationScatter(code, std::span{kLegendItems},
                        persist, persistCap > 0 ? std::size_t(persistCap) : 0,
                        label, labelCap > 0 ? std::size_t(labelCap) : 0,
                        help, helpCap > 0 ? std::size_t(helpCap) : 0,
                        r, g, b);
}

void quantap_spectrum_legend_stored(uint32_t hiddenBits, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    presentationHiddenPack(hiddenBits, std::span{kLegendItems}, out, std::size_t(cap));
}

uint32_t quantap_spectrum_legend_parse_stored(const char* stored) {
    return presentationHiddenParse(stored, 10, std::span{kLegendItems});
}

int32_t quantap_spectrum_legend_shows(uint32_t hiddenBits, int32_t code) {
    return presentationHiddenShows(hiddenBits, code, kLegendMaxCode);
}

uint32_t quantap_spectrum_legend_toggled(uint32_t hiddenBits, int32_t code) {
    return presentationHiddenToggled(hiddenBits, code, kLegendMaxCode);
}

void quantap_spectrum_delta_mark_presentation(
    int32_t code, char* persist, int persistCap,
    char* label, int labelCap, char* help, int helpCap,
    double* r, double* g, double* b) {
    presentationScatter(code, std::span{kDeltaMarks},
                        persist, persistCap > 0 ? std::size_t(persistCap) : 0,
                        label, labelCap > 0 ? std::size_t(labelCap) : 0,
                        help, helpCap > 0 ? std::size_t(helpCap) : 0,
                        r, g, b);
}

void quantap_spectrum_delta_legend_stored(uint32_t hiddenBits, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    presentationHiddenPack(hiddenBits, std::span{kDeltaMarks}, out, std::size_t(cap));
}

uint32_t quantap_spectrum_delta_legend_parse_stored(const char* stored) {
    return presentationHiddenParse(stored, 3, std::span{kDeltaMarks});
}

int32_t quantap_spectrum_delta_legend_shows(uint32_t hiddenBits, int32_t code) {
    return presentationHiddenShows(hiddenBits, code, kDeltaMarkMaxCode);
}

uint32_t quantap_spectrum_delta_legend_toggled(uint32_t hiddenBits, int32_t code) {
    return presentationHiddenToggled(hiddenBits, code, kDeltaMarkMaxCode);
}

QUANTAP_SCATTER_PRESENTATION_PARSE_BRIDGE(quantap_spectrum_kernel_band, kKernelBand, quantapSpectrumKernelBandPassband)

int32_t quantap_spectrum_kernel_band_bounds(
    int32_t code, double tapNyquist, double dspNyquist, double passbandFraction,
    int32_t multiplier, int32_t noiseShapeAt, double floorHz,
    double* lo, double* hi) {
    if (!std::isfinite(passbandFraction) || !std::isfinite(floorHz)) return 0;
    const double floor = floorHz;
    const double tapN = (std::isfinite(tapNyquist) && tapNyquist > floor) ? tapNyquist : 0;
    const double dspN = (std::isfinite(dspNyquist) && dspNyquist > tapN) ? dspNyquist : tapN;
    if (tapN <= 0) return 0;
    double frac = passbandFraction;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    const double passHz = floor > tapN * frac ? floor : tapN * frac;
    double a = 0, b = 0;
    switch (code) {
    case quantapSpectrumKernelBandPassband:
        a = floor;
        b = passHz;
        break;
    case quantapSpectrumKernelBandTransition:
        if (frac >= 0.999) return 0;
        if (tapN <= passHz) return 0;
        a = passHz;
        b = tapN;
        break;
    case quantapSpectrumKernelBandImages:
        if (dspN <= tapN * 1.01) return 0;
        a = tapN;
        b = dspN;
        break;
    case quantapSpectrumKernelBandUltrasonic:
        if (multiplier < noiseShapeAt) return 0;
        a = tapN > dspN * 0.5 ? tapN : dspN * 0.5;
        if (dspN <= a) return 0;
        b = dspN;
        break;
    default:
        return 0;
    }
    if (lo) *lo = a;
    if (hi) *hi = b;
    return 1;
}

QUANTAP_SCATTER_PRESENTATION_PARSE_BRIDGE(quantap_spectrum_clock_mismatch, kClockMismatch, quantapSpectrumClockMismatchUnknown)

int32_t quantap_spectrum_clock_mismatch_resolve(
    int32_t logOK, int32_t tapOK, int32_t ratesMatch, int32_t logAboveTap) {
    if (logOK == 0 || tapOK == 0) return quantapSpectrumClockMismatchUnknown;
    if (ratesMatch != 0) return quantapSpectrumClockMismatchMatch;
    return logAboveTap != 0 ? quantapSpectrumClockMismatchLogAboveTap : quantapSpectrumClockMismatchTapAboveLog;
}

int32_t quantap_spectrum_clock_mismatch_is_mismatch(int32_t code) {
    return (code == quantapSpectrumClockMismatchLogAboveTap || code == quantapSpectrumClockMismatchTapAboveLog) ? 1 : 0;
}

QUANTAP_SCATTER_PRESENTATION_BRIDGE(quantap_spectrum_comb_kind, kCombKind, quantapSpectrumCombKindNone)

QUANTAP_SCATTER_PRESENTATION_PARSE_BRIDGE(quantap_spectrum_last_stage_view, kLastStageView, quantapSpectrumLastStageViewOff)

int32_t quantap_spectrum_last_stage_view_resolve(int32_t mayShow, int32_t shaped) {
    if (mayShow == 0) return quantapSpectrumLastStageViewOff;
    return shaped != 0 ? quantapSpectrumLastStageViewHPTPDFShaped : quantapSpectrumLastStageViewHPTPDF;
}

int32_t quantap_spectrum_last_stage_view_shows_noise_shaping(int32_t code) {
    return code == quantapSpectrumLastStageViewHPTPDFShaped ? 1 : 0;
}

double quantap_spectrum_image_split_delta_db(double hold, double dsp, double clipDb) {
    if (!std::isfinite(hold) || !std::isfinite(dsp)) return 0;
    double d = dsp - hold;
    if (!std::isfinite(d)) d = 0;
    if (d > clipDb) d = clipDb;
    if (d < -clipDb) d = -clipDb;
    return d;
}

} // extern "C"
