#include "DSPExplainerPresentationInternal.hpp"
#include "DSPBinaural.h"
#include "DSPCrossfeed.h"

#include <array>
#include <span>

struct DSPExplainerPhaseStoryRow {
    int32_t code{};
    const char* headline{};
    const char* timing{};
    const char* ring{};
    int32_t timingUsesDelay{};
};

constexpr auto kPhaseStory = std::to_array<DSPExplainerPhaseStoryRow>({
    {.code = quantapDSPPhaseMinimum, .headline = "On time · {}", .timing = "You hear each note as the source plays it (min-phase: the loudest tap is at the start).", .ring = "Ring sits after hits, not before."},
    {.code = quantapDSPPhaseLinear, .headline = "Delayed · {}", .timing = "Source plays now; you hear it after the filter fills (linear-phase, about {}).", .ring = "Ring before and after hits — a swish into drums.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseApodizing, .headline = "Delayed, softer top · {}", .timing = "Same wait as linear-phase (about {}).", .ring = "Cutoff is a little early so source ring is quieter; still ring before and after.", .timingUsesDelay = 1},
    {.code = quantapDSPPhasePassbandLinear, .headline = "Linear in-band · {}", .timing = "Wait is shorter than full linear-phase (about {}): linear in the music, min-phase above.", .ring = "Less pre-ring than linear-phase; not as tight as min-phase.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseIntermediate, .headline = "Between on-time and delayed · {}", .timing = "The loudest tap sits between start and center (about {}).", .ring = "Some ring before hits, more after.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseMaximum, .headline = "Later than linear · {}", .timing = "The loudest tap is at the end (about {}) — later than linear-phase.", .ring = "Almost all ring is before the hit.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseMainLobe, .headline = "On time, no ring · {}", .timing = "About one sample of wait. Timing stays with the source.", .ring = "No oscillating ring; images are softer than a brick-wall sinc."},
    {.code = quantapDSPPhaseGaussian, .headline = "On time, no ring · {}", .timing = "Peak at the first sample. Timing stays with the source.", .ring = "No oscillating ring; the brick wall is softer (more leftover images)."},
    {.code = quantapDSPPhaseHybridBands, .headline = "Bass delayed, treble on time · {}", .timing = "Wait matches linear-phase (about {}) so the two paths stay lined up.", .ring = "Low band rings before and after; high band rings after hits.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseHybridTransient, .headline = "Tones delayed, hits on time · {}", .timing = "Wait matches linear-phase (about {}) so the mix does not comb.", .ring = "Sustained notes ring both sides; hits crossfade to ring-after.", .timingUsesDelay = 1},
});

constexpr auto kPrototypeExtra = std::to_array<DSPExplainerCodeText>({
    {.code = quantapDSPPrototypeKaiser, .text = "Kaiser window: deeper silence above the music than Hann, same cutoff."},
    {.code = quantapDSPPrototypeRemez, .text = "Remez window: as brick-wall as this length allows."},
});

namespace {

const char* dspExplainerToneBadge(int32_t toneShaping) {
    if (toneShaping == 3) return "IR";
    if (toneShaping == 2) return "GEQ";
    return "PEQ";
}

void dspExplainerAddStageChip(QuantapDSPExplainerStoryPresentation* out, int32_t crossfeedCode, int32_t binauralCode) {
    if (quantap_crossfeed_code_preset(crossfeedCode) != quantapCrossfeedOff) {
        dspExplainerAddChip(out, "Crossfeed");
    } else if (quantap_binaural_code_preset(binauralCode) != quantapBinauralOff) {
        dspExplainerAddChip(out, "HRTF");
    }
}

void paintPhaseStory(QuantapDSPExplainerStoryPresentation* out, int phase, const char* rateBit, const char* delay) {
    const DSPExplainerPhaseStoryRow* row = presentationFindByCode(std::span{kPhaseStory}, int32_t(phase));
    if (row == nullptr) {
        (void)formatInto(out->headlineBuf, "On time · {}", rateBit);
        return;
    }
    (void)formatIntoRuntime(out->headlineBuf, row->headline, rateBit);
    if (row->timing != nullptr) {
        if (row->timingUsesDelay != 0) {
            (void)formatIntoRuntime(out->timingBuf, row->timing, delay);
        } else {
            presentationCopy(out->timingBuf, sizeof(out->timingBuf), row->timing);
        }
    }
    if (row->ring != nullptr) presentationCopy(out->ringBuf, sizeof(out->ringBuf), row->ring);
}

void paintHold(const QuantapDSPExplainerFacts& f, QuantapDSPExplainerStoryPresentation* out) {
    const int L = f.multiplier > 1 ? f.multiplier : 1;
    (void)formatInto(out->headlineBuf, "A/B Hold · {:d}× → {}", L, f.outputRateLabel);
    (void)formatInto(out->timingBuf, "Same Source rate, same pipe clock. Source is copied {:d}× and delayed to the interpolator peak so A/B does not jump.", L);
    if (f.toneShaping != 0) {
        const char* badge = dspExplainerToneBadge(f.toneShaping);
        (void)formatInto(out->ringBuf, "No interpolator ring. Room / Headphones {}, copied L×, no dither.", badge);
        (void)formatInto(out->pipelineFilterBuf, "Hold · {}", badge);
        dspExplainerAddChip(out, "A/B Hold");
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspExplainerAddChip(out, lchip);
        dspExplainerAddChip(out, badge);
        dspExplainerAddStageChip(out, f.crossfeedCode, f.binauralCode);
        dspExplainerAddChip(out, "no dither");
    } else {
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "No interpolator ring. Lossless 16/24/32-bit pass-through, no dither.");
        presentationCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "Hold");
        dspExplainerAddChip(out, "A/B Hold");
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspExplainerAddChip(out, lchip);
        dspExplainerAddStageChip(out, f.crossfeedCode, f.binauralCode);
        dspExplainerAddChip(out, "no dither");
    }
    presentationCopy(out->extraBuf, sizeof(out->extraBuf),
                     "Switch System B Filter from Hold to restore the interpolator. Mix and Source do not move.");
    out->fillCaptionBuf[0] = '\0';
}

void paintCompare(const QuantapDSPExplainerFacts& f, QuantapDSPExplainerStoryPresentation* out) {
    const int L = f.multiplier > 1 ? f.multiplier : 1;
    const char* name = f.abName[0] != '\0' ? f.abName : "Preset";
    char chip[48];
    if (f.abPEQOff != 0) {
        presentationCopy(chip, sizeof(chip), "A/B PEQ off");
    } else {
        (void)formatInto(chip, "A/B {}", name);
    }
    if (f.abFilling != 0) {
        (void)formatInto(out->headlineBuf, "Filling compare · {}", name);
        (void)formatInto(out->timingBuf, "Second interpolator is filling on its own thread. A is not delayed. Same Source rate, same {:d}× pipe.", L);
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "Wait for the fill — System B switches when ready.");
        presentationCopy(out->extraBuf, sizeof(out->extraBuf),
                         "A second interpolator is running. Mix and Source do not move.");
        presentationCopy(out->fillCaptionBuf, sizeof(out->fillCaptionBuf),
                         "Filling compare until B is time-aligned.");
        (void)formatInto(out->pipelineFilterBuf, "Compare · {}", name);
        dspExplainerAddChip(out, chip);
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspExplainerAddChip(out, lchip);
        dspExplainerAddChip(out, "Filling");
        dspExplainerAddStageChip(out, f.crossfeedCode, f.binauralCode);
        return;
    }
    (void)formatInto(out->headlineBuf, "A/B {} · {:d}× → {}", name, L, f.outputRateLabel);
    presentationCopy(out->timingBuf, sizeof(out->timingBuf),
                     "Same Source rate, same pipe clock. A keeps its delay. B is padded only if it would peak sooner.");
    if (f.abPEQOff != 0) {
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "Same interpolator, curve not in this path. PEQ stays loaded.");
    } else {
        (void)formatInto(out->ringBuf, "Compare path is “{}”. Current parameters stay on A.", name);
    }
    presentationCopy(out->extraBuf, sizeof(out->extraBuf),
                     "System B menus pick PEQ, Crossfeed, and Filter. A second interpolator is running. Mix and Source do not move.");
    out->fillCaptionBuf[0] = '\0';
    (void)formatInto(out->pipelineFilterBuf, "Compare · {}", name);
    dspExplainerAddChip(out, chip);
    char lchip[16];
    (void)formatInto(lchip, "{:d}×", L);
    dspExplainerAddChip(out, lchip);
    if (f.abPEQOff != 0) {
        dspExplainerAddChip(out, "no curve");
    }
    dspExplainerAddStageChip(out, f.crossfeedCode, f.binauralCode);
}

void paintExtras(
    const QuantapDSPExplainerFacts& live,
    QuantapDSPExplainerStoryPresentation* out,
    int L,
    int phase,
    int conv,
    int protoLive,
    int passLive,
    int splitLive) {
    char extras[1024] = {0};
    auto addEx = [&](const char* s) {
        if (s == nullptr || s[0] == '\0') {
            return;
        }
        if (extras[0] != '\0') {
            std::strncat(extras, " ", sizeof(extras) - std::strlen(extras) - 1);
        }
        std::strncat(extras, s, sizeof(extras) - std::strlen(extras) - 1);
    };
    if (protoLive != 0) {
        if (const DSPExplainerCodeText* row = presentationFindByCode(std::span{kPrototypeExtra}, int32_t(live.prototype))) {
            addEx(row->text);
        }
    }
    if (passLive != 0) {
        if (live.allowImaging != 0) {
            addEx("Images: a little of the first copy of the spectrum is let through so the filter can be less steep.");
        } else if (live.passband != 0) {
            char line[192];
            (void)formatInto(line, "Cutoff is {} of the source’s top frequency — a bit less ring, a little less air.", dspExplainerPassPicker(live.passband));
            addEx(line);
        }
    }
    if (splitLive != 0 && live.hybridSplit == 1) {
        addEx("Split is HPSS: tones vs hits, not a 5 kHz crossover.");
    }
    if (quantap_dsp_clamp_solo_delta(live.soloDelta, phase, conv, L) != 0) {
        addEx("Hear-ring-only is on: you are hearing the ring difference, not the music.");
    }
    if (live.toneABBypass != 0) {
        addEx("PEQ Bypass — curve stays loaded but is bypassed on System B.");
    } else if (live.toneShaping != 0) {
        const char* badge = dspExplainerToneBadge(live.toneShaping);
        char trim[16];
        dspExplainerTrimCaption(trim, sizeof(trim), live.trimDb);
        char line[160];
        (void)formatInto(line, "Room / Headphones {} on (trim {}).", badge, trim);
        addEx(line);
    }
    char last[256];
    (void)formatInto(last, "True-peak limit {} after the interpolator, then {:d}-bit Handoff, with a quiet hiss pushed above hearing when the output rate is higher than the source.", dspExplainerLimitPicker(live.limitCeilingDb), live.outputBits);
    addEx(last);
    presentationCopy(out->extraBuf, sizeof(out->extraBuf), extras);
}

void paintChipsAndFillCaption(
    const QuantapDSPExplainerFacts& live,
    QuantapDSPExplainerStoryPresentation* out,
    int filling,
    const char* delay,
    const char* fillWait,
    const char* taps) {
    dspExplainerAddChip(out, live.outputRateLabel);
    if (filling != 0) {
        dspExplainerAddChip(out, "Filling");
    } else if (live.delaySeconds < 0.015) {
        dspExplainerAddChip(out, "On time");
    } else {
        char wait[48];
        (void)formatInto(wait, "Wait {}", delay);
        dspExplainerAddChip(out, wait);
    }
    dspExplainerAddChip(out, taps);
    if (live.toneABBypass != 0) {
        dspExplainerAddChip(out, "A/B Curve Off");
    } else if (live.toneShaping != 0) {
        dspExplainerAddChip(out, dspExplainerToneBadge(live.toneShaping));
    }
    dspExplainerAddStageChip(out, live.crossfeedCode, live.binauralCode);
    char limitChip[48];
    (void)formatInto(limitChip, "Limit {}", dspExplainerLimitPicker(live.limitCeilingDb));
    dspExplainerAddChip(out, limitChip);

    if (filling != 0) {
        (void)formatInto(out->fillCaptionBuf, "Filling until audio plays — {} left.", fillWait);
    } else if (live.delaySeconds < 0.015) {
        presentationCopy(out->fillCaptionBuf, sizeof(out->fillCaptionBuf), "Filled. Timing stays with the source.");
    } else {
        (void)formatInto(out->fillCaptionBuf, "Filled. Marker shows when you hear audio (wait {}).", delay);
    }
}

void paintPipelineFilterLabel(
    const QuantapDSPExplainerFacts& live,
    QuantapDSPExplainerStoryPresentation* out,
    const char* taps,
    int half,
    int bandwidth,
    int phase,
    int protoLive,
    int passLive) {
    char filter[128];
    presentationCopy(filter, sizeof(filter), taps);
    auto addPart = [&](const char* p) {
        std::strncat(filter, " · ", sizeof(filter) - std::strlen(filter) - 1);
        std::strncat(filter, p, sizeof(filter) - std::strlen(filter) - 1);
    };
    if (half != 0) {
        addPart("octaves");
    } else if (bandwidth != 0) {
        addPart("hits tight");
    } else {
        addPart(dspExplainerShort(phase));
    }
    if (protoLive != 0 && live.prototype != 0) {
        addPart(dspExplainerProtoShort(live.prototype));
    }
    if (passLive != 0 && live.passband != 0) {
        addPart(dspExplainerPassShort(live.passband));
    }
    presentationCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), filter);
}

void paintMake(const QuantapDSPExplainerFacts& f, QuantapDSPExplainerStoryPresentation* out, int enabled) {
    QuantapDSPExplainerFacts live = f;
    live.enabled = enabled;
    const int L = live.multiplier > 1 ? live.multiplier : 1;
    const int phase = live.phase;
    const int conv = quantap_dsp_clamp_convolve(live.convolve, phase);
    const int half = quantap_dsp_applies_halfband(conv, phase, L);
    const int bandwidth = quantap_dsp_applies_bandwidth_mix(conv, phase, L);
    char delay[32];
    char fillWait[32];
    char taps[16];
    dspExplainerFormatSeconds(delay, sizeof(delay), live.delaySeconds);
    dspExplainerFormatSeconds(fillWait, sizeof(fillWait), live.delayRemainingSeconds);
    dspExplainerTapsLabel(taps, sizeof(taps), live.taps);
    const int filling = live.delayRemainingSeconds >= 0.05 ? 1 : 0;
    const int passLive = quantap_dsp_passband_applies(phase, conv, L);
    const int protoLive = quantap_dsp_prototype_applies(phase, conv, L);
    const int splitLive = quantap_dsp_split_applies(phase, conv, L);

    if (enabled == 0) {
        QuantapDSPExplainerStoryPresentation parked{};
        paintMake(f, &parked, 1);
        presentationCopy(out->headlineBuf, sizeof(out->headlineBuf), "Direct from source");
        presentationCopy(out->timingBuf, sizeof(out->timingBuf),
                         "No extra wait. The DAC plays what Source captured.");
        presentationCopy(out->ringBuf, sizeof(out->ringBuf), "No extra filter ring.");
        (void)formatInto(out->extraBuf, "Turn DSP on to play more samples per second. Saved: {}.", parked.headlineBuf);
        out->fillCaptionBuf[0] = '\0';
        presentationCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "—");
        dspExplainerAddChip(out, "Direct from source");
        return;
    }
    if (L <= 1) {
        presentationCopy(out->headlineBuf, sizeof(out->headlineBuf), "1× — upsampler bypassed");
        presentationCopy(out->timingBuf, sizeof(out->timingBuf),
                         "PEQ, Equal-Loudness, crossfeed and the limiter run at the source rate; with all off the DAC gets the source bits unchanged.");
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "No interpolator. Delay is the limiter look-ahead only.");
        out->extraBuf[0] = '\0';
        out->fillCaptionBuf[0] = '\0';
        presentationCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "×1 bypass");
        dspExplainerAddChip(out, "1×");
        dspExplainerAddStageChip(out, live.crossfeedCode, live.binauralCode);
        return;
    }

    char rateBit[80];
    if (live.autoMode != 0) {
        (void)formatInto(rateBit, "Auto {:d}× → {}", L, live.outputRateLabel);
    } else {
        (void)formatInto(rateBit, "{:d}× → {}", L, live.outputRateLabel);
    }

    if (half != 0) {
        (void)formatInto(out->headlineBuf, "On time, octave by octave · {}", rateBit);
        presentationCopy(out->timingBuf, sizeof(out->timingBuf),
                         "Each 2× halfband is linear-phase. Timing stays close to the source after a short fill.");
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "Ring before and after, mostly on the last (steepest) step.");
    } else if (bandwidth != 0) {
        (void)formatInto(out->headlineBuf, "Hits stay tight · {}", rateBit);
        presentationCopy(out->timingBuf, sizeof(out->timingBuf),
                         "Tones and hits both stay on time with the source (two min-phase filters mixed).");
        presentationCopy(out->ringBuf, sizeof(out->ringBuf),
                         "Hits use a gentler cutoff so they ring less; tones stay sharper.");
    } else {
        paintPhaseStory(out, phase, rateBit, delay);
    }

    paintExtras(live, out, L, phase, conv, protoLive, passLive, splitLive);
    paintChipsAndFillCaption(live, out, filling, delay, fillWait, taps);
    paintPipelineFilterLabel(live, out, taps, half, bandwidth, phase, protoLive, passLive);
}

} // namespace

extern "C" {

void quantap_dsp_explainer_story_presentation(
    const QuantapDSPExplainerFacts* facts,
    QuantapDSPExplainerStoryPresentation* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapDSPExplainerStoryPresentation{};
    if (facts == nullptr) {
        return;
    }
    switch (facts->mode) {
    case quantapDSPExplainerStoryHold:
        paintHold(*facts, out);
        break;
    case quantapDSPExplainerStoryCompare:
        paintCompare(*facts, out);
        break;
    default:
        paintMake(*facts, out, facts->enabled);
        break;
    }
}

} // extern "C"
