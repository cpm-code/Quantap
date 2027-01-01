#include "DSPExplainerPresentationInternal.hpp"
#include "LivePipelineBridge.h"
#include "DSPBlock.h"

#include <array>
#include <span>
#include <string>

struct DSPExplainerCutoffRow {
    int32_t code{};
    const char* fmt{};
};

struct DSPExplainerKernelRow {
    int32_t code{};
    const char* kernel{};
    const char* kernelCepstral{};
};

struct DSPExplainerDelayRow {
    int32_t code{};
    const char* fmt{};
    const char* fmtShort{};
};

constexpr auto kCutoff = std::to_array<DSPExplainerCutoffRow>({
    {.code = quantapDSPPassbandSteep, .fmt = "{}Cutoff is 99% of original Nyquist — a little less ring; the last 1% of the source band rolls off."},
    {.code = quantapDSPPassbandSox, .fmt = "{}Cutoff is 95% of original Nyquist. Shorter Gibbs; the last 5% of the source band is attenuated."},
    {.code = quantapDSPPassbandRelaxed, .fmt = "{}Cutoff is 90% of original Nyquist on this kernel’s phase."},
});

constexpr auto kKernel = std::to_array<DSPExplainerKernelRow>({
    {.code = quantapDSPPhaseLinear, .kernel = "Linear-phase interpolating sinc: Gibbs sits equally before and after the centered peak."},
    {.code = quantapDSPPhasePassbandLinear, .kernel = "Passband-linear: linear phase in the audio band, min-phase in the stopband, so delay is far below N/2."},
    {.code = quantapDSPPhaseIntermediate, .kernel = "Intermediate-phase: same |H| as the sinc; phase is a half-blend of min-phase and linear-phase, so the peak sits between them.", .kernelCepstral = "Intermediate-phase: same |H| as the sinc; a cepstral lifter (not a mix of two interpolators) sits the peak between min-phase and N/2."},
    {.code = quantapDSPPhaseMinimum, .kernel = "Min-phase interpolating sinc: the impulse peak is at the start so playback tracks the source; Gibbs sits after the attack."},
    {.code = quantapDSPPhaseMaximum, .kernel = "Max-phase (time-reversed min-phase): all Gibbs sits before the peak, and delay is worse than linear-phase."},
    {.code = quantapDSPPhaseApodizing, .kernel = "Apodizing: centered linear-phase Kaiser filter flat through 20 kHz with deep stopband at original Nyquist (22.05 kHz on 44.1 kHz masters). Passband and imaging pickers do not apply."},
    {.code = quantapDSPPhaseMainLobe, .kernel = "Main-lobe: a positive lobe packed at the start (about one input sample of delay) and no Gibbs ring. Passband and imaging pickers do not apply."},
    {.code = quantapDSPPhaseGaussian, .kernel = "Causal Gaussian peaking at t=0: low delay, no oscillatory ring, softer images than a sinc. Passband and imaging pickers do not apply."},
});

constexpr auto kDelay = std::to_array<DSPExplainerDelayRow>({
    {.code = quantapDSPPhaseLinear, .fmt = "Centered delay is N/2 output samples ({} here). Source plays now; you hear it later.{}"},
    {.code = quantapDSPPhaseApodizing, .fmt = "Centered delay is N/2 output samples ({} here). Source plays now; you hear it later.{}"},
    {.code = quantapDSPPhaseHybridBands, .fmt = "Delay matches linear-phase (N/2, {} here). The min-phase path is delay-aligned so the two paths do not comb.{}"},
    {.code = quantapDSPPhaseHybridTransient, .fmt = "Delay matches linear-phase (N/2, {} here). The min-phase path is delay-aligned so the two paths do not comb.{}"},
    {.code = quantapDSPPhaseMinimum, .fmt = "Low delay ({}).{}", .fmtShort = "Delay tracks the source ({})."},
    {.code = quantapDSPPhaseMainLobe, .fmt = "Low delay ({}).{}", .fmtShort = "Delay tracks the source ({})."},
    {.code = quantapDSPPhaseGaussian, .fmt = "Low delay ({}).{}", .fmtShort = "Delay tracks the source ({})."},
    {.code = quantapDSPPhaseMaximum, .fmt = "Delay is worse than linear-phase ({} here): the peak sits at the end of the kernel.{}"},
    {.code = quantapDSPPhaseIntermediate, .fmt = "Delay is between min-phase and linear ({} here), not live with the source.{}"},
    {.code = quantapDSPPhasePassbandLinear, .fmt = "Delay is between min-phase and linear ({} here), not live with the source.{}"},
});

constexpr auto kPrototypeFrequency = std::to_array<DSPExplainerCodeText>({
    {.code = quantapDSPPrototypeHann, .text = "Hann window: stopband floor follows Hann sidelobes at every tap length."},
    {.code = quantapDSPPrototypeKaiser, .text = "Kaiser / Slepian (β=10–18): same cutoff as Hann, deeper stopband scaling up to −172 dB on 1M taps."},
    {.code = quantapDSPPrototypeRemez, .text = "Remez / WLS prototype: Parks–McClellan when N≤1023; Nyquist-weighted least-squares for longer kernels."},
});

namespace {

void addPara(QuantapDSPComboCopyPresentation* out, const char* text) {
    if (text == nullptr || text[0] == '\0' || out->paragraphCount >= 8) {
        return;
    }
    presentationCopy(out->paragraphs[out->paragraphCount], sizeof(out->paragraphs[0]), text);
    out->paragraphCount += 1;
}

double nyquistFrac(int passband) {
    switch (passband) {
    case quantapDSPPassbandSteep:
        return 0.99;
    case quantapDSPPassbandSox:
        return 0.95;
    case quantapDSPPassbandRelaxed:
        return 0.90;
    default:
        return 1.0;
    }
}

void cutoffSentence(char* dst, size_t cap, int passband, int imaging, int L, const char* prefix) {
    const double frac = quantap_design_interpolator_cutoff(L, passband, imaging) * double(L);
    const int pct = int(std::round(frac * 100.0));
    if (imaging == 0) {
        if (const DSPExplainerCutoffRow* row = presentationFindByCode(std::span{kCutoff}, int32_t(passband))) {
            (void)formatIntoRuntime(std::span<char>(dst, cap), row->fmt, prefix);
            return;
        }
        (void)formatInto(std::span<char>(dst, cap), "{}Cutoff is brick-wall at original Nyquist ({:d}% of that Nyquist) so images are rejected.", prefix, pct);
        return;
    }
    if (passband == 0) {
        (void)formatInto(std::span<char>(dst, cap), "{}Imaging is on: cutoff sits 5% past original Nyquist (about {:d}%), so the first image is not fully killed. Tap count stays fixed.", prefix, pct);
        return;
    }
    const int pb = int(std::round(nyquistFrac(passband) * 100.0));
    (void)formatInto(std::span<char>(dst, cap), "{}Imaging is on: the transition is centered between {:d}% and Nyquist (cutoff about {:d}%), so the filter is less steep. Tap count stays fixed.", prefix, pb, pct);
}

void headline(const QuantapDSPExplainerFacts& f, int L, int phase, int half, int bandwidth, int spectral,
              int protoLive, char* dst, size_t cap) {
    char rateBit[64];
    if (L <= 1) {
        presentationCopy(rateBit, sizeof(rateBit), "1× (no upsample)");
    } else if (f.autoMode != 0) {
        (void)formatInto(rateBit, "Auto {:d}×", L);
    } else {
        (void)formatInto(rateBit, "{:d}×", L);
    }
    if (L <= 1) {
        (void)formatInto(std::span<char>(dst, cap), "{} · {} · upsampler bypassed", rateBit, f.outputRateLabel);
        return;
    }
    std::string kernelBit;
    if (half != 0) {
        kernelBit = "halfband cascade";
    } else if (bandwidth != 0) {
        kernelBit = "transient bandwidth";
    } else if (spectral != 0) {
        kernelBit = std::string(dspExplainerPhaseShort(phase)) + ", spectral mix";
    } else {
        kernelBit = dspExplainerPhaseShort(phase);
    }
    if (protoLive != 0 && f.prototype != 0 && spectral == 0) {
        kernelBit += ", ";
        kernelBit += dspExplainerProtoShort(f.prototype);
    }
    (void)formatInto(std::span<char>(dst, cap), "{} {} → {} · {:d}-bit {}", rateBit, kernelBit.c_str(), f.outputRateLabel, f.outputBits,
                     f.lastStageChrome);
}

void pathParagraph(const QuantapDSPExplainerFacts& f, int L, int phase, int half, int bandwidth, int spectral,
                   int mathLive, const char* splitName, const char* taps, char* dst, size_t cap) {
    if (L <= 1) {
        presentationCopy(dst, cap,
                         "PEQ, Equal-Loudness, crossfeed, and the limiter run at the source rate; with all off, the DAC receives the source bits unchanged.");
        return;
    }
    const char* dither = f.lastStagePath;
    if (half != 0) {
        int stages = 0;
        for (int n = L; n > 1; n /= 2) {
            stages += 1;
        }
        if (stages < 1) {
            stages = 1;
        }
        (void)formatInto(std::span<char>(dst, cap), "Integer {:d}× through a cascade of 2× halfband FIRs ({:d} stage{}). Kernel phase does not apply. The last stage uses {} taps; earlier stages are short. {}", L, stages, stages == 1 ? "" : "s", taps, dither);
        return;
    }
    if (bandwidth != 0) {
        const char* mixNote = (f.passband == 3 && f.allowImaging == 0)
                                  ? "Passband is already 90%, so both kernels match and the mix is a single min-phase path."
                                  : "Tones use the Passband cutoff; transients use 90% of original Nyquist.";
        (void)formatInto(std::span<char>(dst, cap), "Two min-phase interpolators mixed by {}. Kernel phase does not apply. {} {}", splitName,
                         mixNote, dither);
        return;
    }
    if (spectral != 0) {
        (void)formatInto(std::span<char>(dst, cap), "Hybrid: transients as one Source FFT per channel with two kernel delay lines (linear-phase and min-phase), mixed by {}. {}", splitName, dither);
        return;
    }
    if (phase == quantapDSPPhaseHybridBands) {
        (void)formatInto(std::span<char>(dst, cap), "Integer {:d}× with two delay-aligned interpolators: linear-phase on the low/harmonic path, min-phase on the high/percussive path, split by {}. They do not comb. {} taps. {}", L, splitName, taps, dither);
        return;
    }
    if (phase == quantapDSPPhaseHybridTransient) {
        (void)formatInto(std::span<char>(dst, cap), "Integer {:d}×: sustained audio uses linear-phase; transients crossfade to min-phase, split by {}. Group delay matches linear-phase. {} taps. {}", L, splitName, taps, dither);
        return;
    }
    const char* kernel = "";
    if (const DSPExplainerKernelRow* row = presentationFindByCode(std::span{kKernel}, int32_t(phase))) {
        const bool cepstral = row->kernelCepstral != nullptr && mathLive != 0 && f.phaseMath == quantapDSPPhaseMathCepstral;
        kernel = cepstral ? row->kernelCepstral : row->kernel;
        if (kernel == nullptr) {
            kernel = "";
        }
    }
    (void)formatInto(std::span<char>(dst, cap), "Integer {:d}× partitioned FFT interpolator, {} taps. {} {}", L, taps, kernel, dither);
}

void frequencyParagraph(const QuantapDSPExplainerFacts& f, int L, int phase, int half, int bandwidth, int passLive,
                        int protoLive, char* dst, size_t cap) {
    dst[0] = '\0';
    if (L <= 1) {
        return;
    }
    std::string bits;
    auto add = [&](const char* s) {
        if (s == nullptr || s[0] == '\0') {
            return;
        }
        if (!bits.empty()) {
            bits += " ";
        }
        bits += s;
    };
    if (half != 0) {
        add("Images are rejected at each octave.");
    } else if (bandwidth != 0) {
        if (f.passband != 3 || f.allowImaging != 0) {
            char tone[320];
            cutoffSentence(tone, sizeof(tone), f.passband, f.allowImaging, L, "Tone path: ");
            add(tone);
            add("Transient path stays at 90% of original Nyquist, no imaging.");
        }
    } else if (passLive != 0) {
        char line[320];
        cutoffSentence(line, sizeof(line), f.passband, f.allowImaging, L, "");
        add(line);
    } else if (phase == quantapDSPPhaseApodizing) {
        add("Cutoff is Nyquist-aligned (~95.35% of original Nyquist): flat through 20 kHz with deep stopband at 22.05 kHz on 44.1 kHz masters.");
    }
    if (protoLive != 0) {
        if (const DSPExplainerCodeText* row = presentationFindByCode(std::span{kPrototypeFrequency}, int32_t(f.prototype))) {
            if (f.prototype != quantapDSPPrototypeHann || passLive != 0 || half != 0 || bandwidth != 0) {
                add(row->text);
            }
        }
    }
    presentationCopy(dst, cap, bits.c_str());
}

void timeParagraph(const QuantapDSPExplainerFacts& f, int L, int phase, int half, int bandwidth, int kernelLive,
                   const char* taps, char* dst, size_t cap) {
    dst[0] = '\0';
    if (L <= 1) {
        return;
    }
    char delay[32];
    char fillWait[32];
    dspExplainerFormatSeconds(delay, sizeof(delay), f.delaySeconds);
    dspExplainerFormatSeconds(fillWait, sizeof(fillWait), f.delayRemainingSeconds);
    char filling[128] = {0};
    if (f.delayRemainingSeconds >= 0.05) {
        (void)formatInto(filling, " Kernel still filling — {} until audio clears the delay.", fillWait);
    }
    if (half != 0) {
        (void)formatInto(std::span<char>(dst, cap), "Halfband stages are linear-phase. {} taps set how steep the last octave is.{}", taps,
                         filling);
        return;
    }
    if (bandwidth != 0) {
        (void)formatInto(std::span<char>(dst, cap), "Both paths are min-phase, so playback tracks the source (delay {}).{}", delay, filling);
        return;
    }
    if (kernelLive == 0) {
        return;
    }
    if (const DSPExplainerDelayRow* row = presentationFindByCode(std::span{kDelay}, int32_t(phase))) {
        if (row->fmtShort != nullptr && f.delaySeconds < 0.015) {
            (void)formatIntoRuntime(std::span<char>(dst, cap), row->fmtShort, delay);
        } else if (row->fmt != nullptr) {
            (void)formatIntoRuntime(std::span<char>(dst, cap), row->fmt, delay, filling);
        }
    }
}

void paintLive(const QuantapDSPExplainerFacts& f, QuantapDSPComboCopyPresentation* out) {
    const int L = f.multiplier > 1 ? f.multiplier : 1;
    const int phase = f.phase;
    const int conv = quantap_dsp_clamp_convolve(f.convolve, phase);
    const int half = quantap_dsp_applies_halfband(conv, phase, L);
    const int bandwidth = quantap_dsp_applies_bandwidth_mix(conv, phase, L);
    const int spectral = quantap_dsp_applies_spectral_mix(conv, phase);
    const int kernelLive = quantap_dsp_kernel_applies(conv, phase, L);
    const int passLive = quantap_dsp_passband_applies(phase, conv, L);
    const int protoLive = quantap_dsp_prototype_applies(phase, conv, L);
    const int mathLive = quantap_dsp_phase_math_applies(phase, conv, L);
    const int solo = quantap_dsp_clamp_solo_delta(f.soloDelta, phase, conv, L);
    char taps[16];
    dspExplainerTapsLabel(taps, sizeof(taps), f.taps);
    const char* splitName =
        (f.hybridSplit == 1) ? "HPSS (harmonic vs percussive)" : "the 5 kHz / envelope split";
    headline(f, L, phase, half, bandwidth, spectral, protoLive, out->headlineBuf, sizeof(out->headlineBuf));
    char path[512];
    pathParagraph(f, L, phase, half, bandwidth, spectral, mathLive, splitName, taps, path, sizeof(path));
    addPara(out, path);
    char freq[512];
    frequencyParagraph(f, L, phase, half, bandwidth, passLive, protoLive, freq, sizeof(freq));
    addPara(out, freq);
    char time[320];
    timeParagraph(f, L, phase, half, bandwidth, kernelLive, taps, time, sizeof(time));
    addPara(out, time);
    if (solo != 0) {
        addPara(out, "Solo delta is on: you are hearing the ringing difference between the two paths, not the music.");
    }
    if (f.toneABBypass != 0) {
        addPara(out, "PEQ Bypass — curve stays loaded but is bypassed on System B.");
    } else if (f.toneShaping != 0) {
        const char* badge = (f.toneShaping == 3) ? "IR" : (f.toneShaping == 2) ? "GEQ"
                                                                               : "PEQ";
        char trim[16];
        dspExplainerTrimCaption(trim, sizeof(trim), f.trimDb);
        char line[256];
        (void)formatInto(line, "Room / Headphones {} is on at Source rate (trim {}), then the interpolator. Linked L/R. Independent of any player EQ.", badge, trim);
        addPara(out, line);
    }
}

} // namespace

extern "C" {

void quantap_dsp_combo_copy_presentation(const QuantapDSPExplainerFacts* facts, QuantapDSPComboCopyPresentation* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapDSPComboCopyPresentation{};
    if (facts == nullptr) {
        return;
    }
    if (facts->enabled == 0) {
        QuantapDSPExplainerFacts on = *facts;
        on.enabled = 1;
        QuantapDSPComboCopyPresentation live{};
        paintLive(on, &live);
        presentationCopy(out->headlineBuf, sizeof(out->headlineBuf), "Bypass — packed bits, no interpolator, no dither");
        char parked[512];
        (void)formatInto(parked, "Saved combination: {}", live.headlineBuf);
        addPara(out, "Native source PCM goes straight to the output. These settings are inactive until DSP is on.");
        addPara(out, parked);
        for (int i = 0; i < live.paragraphCount && out->paragraphCount < 8; ++i) {
            addPara(out, live.paragraphs[i]);
        }
        return;
    }
    paintLive(*facts, out);
}

} // extern "C"
