#include "DSPHearingPaintInternal.hpp"
#include "DSPCrossfeed.h"

#include <array>
#include <span>

struct DSPHearingPhaseStoryRow {
    int32_t code{};
    const char* headline{};
    const char* timing{};
    const char* ring{};
    int32_t timingUsesDelay{};
};

constexpr auto kPhaseStory = std::to_array<DSPHearingPhaseStoryRow>({
    {.code = quantapDSPPhaseMinimum, .headline = "With Music · {}", .timing = "You hear each note when Music plays it (min-phase: the loudest tap is at the start).", .ring = "Ring sits after hits, not before."},
    {.code = quantapDSPPhaseLinear, .headline = "Later than Music · {}", .timing = "Music plays now; you hear it after the filter fills (linear-phase, about {}).", .ring = "Ring before and after hits — a swish into drums.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseApodizing, .headline = "Later than Music, softer top · {}", .timing = "Same wait as linear-phase (about {}).", .ring = "Cutoff is a little early so source ring is quieter; still ring before and after.", .timingUsesDelay = 1},
    {.code = quantapDSPPhasePassbandLinear, .headline = "Mostly with the music band · {}", .timing = "Wait is shorter than full linear-phase (about {}): linear in the music, min-phase above.", .ring = "Less pre-ring than linear-phase; not as tight as min-phase.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseIntermediate, .headline = "Between with-Music and later · {}", .timing = "The loudest tap sits between start and center (about {}).", .ring = "Some ring before hits, more after.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseMaximum, .headline = "Later than linear · {}", .timing = "The loudest tap is at the end (about {}) — later than linear-phase.", .ring = "Almost all ring is before the hit.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseMainLobe, .headline = "With Music, no wiggle · {}", .timing = "About one sample of wait. Timing stays with Music.", .ring = "No oscillating ring; images are softer than a brick-wall sinc."},
    {.code = quantapDSPPhaseGaussian, .headline = "With Music, no wiggle · {}", .timing = "Peak at the first sample. Timing stays with Music.", .ring = "No oscillating ring; the brick wall is softer (more leftover images)."},
    {.code = quantapDSPPhaseHybridBands, .headline = "Bass later, treble with Music · {}", .timing = "Wait matches linear-phase (about {}) so the two paths stay lined up.", .ring = "Low band rings before and after; high band rings after hits.", .timingUsesDelay = 1},
    {.code = quantapDSPPhaseHybridTransient, .headline = "Tones later, hits with Music · {}", .timing = "Wait matches linear-phase (about {}) so the mix does not comb.", .ring = "Sustained notes ring both sides; hits crossfade to ring-after.", .timingUsesDelay = 1},
});

constexpr auto kPrototypeExtra = std::to_array<DSPHearingCodeText>({
    {.code = quantapDSPPrototypeKaiser, .text = "Kaiser window: deeper silence above the music than Hann, same cutoff."},
    {.code = quantapDSPPrototypeRemez, .text = "Remez window: as brick-wall as this length allows."},
});

namespace {

void dspHearingAddCrossfeedChip(QuantapDSPHearingStoryPaint* out, int32_t code) {
    if (quantap_crossfeed_code_preset(code) != quantapCrossfeedOff) {
        dspHearingAddChip(out, "Crossfeed");
    }
}

void paintPhaseStory(QuantapDSPHearingStoryPaint* out, int phase, const char* rateBit, const char* delay) {
    const DSPHearingPhaseStoryRow* row = paintFindByCode(std::span{kPhaseStory}, int32_t(phase));
    if (row == nullptr) {
        (void)formatInto(out->headlineBuf, "With Music · {}", rateBit);
        return;
    }
    (void)formatIntoRuntime(out->headlineBuf, row->headline, rateBit);
    if (row->timing != nullptr) {
        if (row->timingUsesDelay != 0) {
            (void)formatIntoRuntime(out->timingBuf, row->timing, delay);
        } else {
            paintCopy(out->timingBuf, sizeof(out->timingBuf), row->timing);
        }
    }
    if (row->ring != nullptr) paintCopy(out->ringBuf, sizeof(out->ringBuf), row->ring);
}

void paintHold(const QuantapDSPHearingFacts& f, QuantapDSPHearingStoryPaint* out) {
    const int L = f.multiplier > 1 ? f.multiplier : 1;
    (void)formatInto(out->headlineBuf, "A/B Hold · {:d}× → {}", L, f.outputRateLabel);
    (void)formatInto(out->timingBuf, "Same Source rate, same pipe clock. Source is copied {:d}× and delayed to the interpolator peak so A/B does not jump.", L);
    if (f.toneShaping != 0) {
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "No interpolator ring. Room / Headphones PEQ, copied L×, no dither.");
        paintCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "Hold · PEQ");
        dspHearingAddChip(out, "A/B Hold");
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspHearingAddChip(out, lchip);
        dspHearingAddChip(out, "PEQ");
        dspHearingAddCrossfeedChip(out, f.crossfeedCode);
        dspHearingAddChip(out, "no dither");
    } else {
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "No interpolator ring. Lossless 16/24/32-bit pass-through, no dither.");
        paintCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "Hold");
        dspHearingAddChip(out, "A/B Hold");
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspHearingAddChip(out, lchip);
        dspHearingAddCrossfeedChip(out, f.crossfeedCode);
        dspHearingAddChip(out, "no dither");
    }
    paintCopy(out->extraBuf, sizeof(out->extraBuf),
              "Switch System B Filter from Hold to restore the interpolator. Mix and Source do not move.");
    out->fillCaptionBuf[0] = '\0';
}

void paintCompare(const QuantapDSPHearingFacts& f, QuantapDSPHearingStoryPaint* out) {
    const int L = f.multiplier > 1 ? f.multiplier : 1;
    const char* name = f.abName[0] != '\0' ? f.abName : "Preset";
    char chip[48];
    if (f.abPEQOff != 0) {
        paintCopy(chip, sizeof(chip), "A/B PEQ off");
    } else {
        (void)formatInto(chip, "A/B {}", name);
    }
    if (f.abFilling != 0) {
        (void)formatInto(out->headlineBuf, "Filling compare · {}", name);
        (void)formatInto(out->timingBuf, "Second interpolator is filling on its own thread. A is not delayed. Same Source rate, same {:d}× pipe.", L);
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "Wait for the fill — System B switches when ready.");
        paintCopy(out->extraBuf, sizeof(out->extraBuf),
                  "A second interpolator is running. Mix and Source do not move.");
        paintCopy(out->fillCaptionBuf, sizeof(out->fillCaptionBuf),
                  "Filling compare until B is time-aligned.");
        (void)formatInto(out->pipelineFilterBuf, "Compare · {}", name);
        dspHearingAddChip(out, chip);
        char lchip[16];
        (void)formatInto(lchip, "{:d}×", L);
        dspHearingAddChip(out, lchip);
        dspHearingAddChip(out, "Filling");
        dspHearingAddCrossfeedChip(out, f.crossfeedCode);
        return;
    }
    (void)formatInto(out->headlineBuf, "A/B {} · {:d}× → {}", name, L, f.outputRateLabel);
    paintCopy(out->timingBuf, sizeof(out->timingBuf),
              "Same Source rate, same pipe clock. A keeps its delay. B is padded only if it would peak sooner.");
    if (f.abPEQOff != 0) {
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "Same interpolator, curve not in this path. PEQ stays loaded.");
    } else {
        (void)formatInto(out->ringBuf, "Compare path is “{}”. Current knobs stay on A.", name);
    }
    paintCopy(out->extraBuf, sizeof(out->extraBuf),
              "System B menus pick PEQ, Crossfeed, and Filter. A second interpolator is running. Mix and Source do not move.");
    out->fillCaptionBuf[0] = '\0';
    (void)formatInto(out->pipelineFilterBuf, "Compare · {}", name);
    dspHearingAddChip(out, chip);
    char lchip[16];
    (void)formatInto(lchip, "{:d}×", L);
    dspHearingAddChip(out, lchip);
    if (f.abPEQOff != 0) {
        dspHearingAddChip(out, "no curve");
    }
    dspHearingAddCrossfeedChip(out, f.crossfeedCode);
}

void paintExtras(
    const QuantapDSPHearingFacts& live,
    QuantapDSPHearingStoryPaint* out,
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
        if (const DSPHearingCodeText* row = paintFindByCode(std::span{kPrototypeExtra}, int32_t(live.prototype))) {
            addEx(row->text);
        }
    }
    if (passLive != 0) {
        if (live.allowImaging != 0) {
            addEx("Images: a little of the first copy of the spectrum is let through so the filter can be less steep.");
        } else if (live.passband != 0) {
            char line[192];
            (void)formatInto(line, "Cutoff is {} of Music’s top frequency — a bit less ring, a little less air.", dspHearingPassPicker(live.passband));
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
        addEx("A/B Curve Off — PEQ stays on, curve not in the path. Press P for the curve.");
    } else if (live.toneShaping != 0) {
        char trim[16];
        dspHearingTrimCaption(trim, sizeof(trim), live.trimDb);
        char line[160];
        (void)formatInto(line, "Room / Headphones PEQ on (trim {}).", trim);
        addEx(line);
    }
    char last[256];
    (void)formatInto(last, "True-peak limit {} after the interpolator, then {:d}-bit Handoff, with a quiet hiss pushed above hearing when the rate is higher than Music.", dspHearingLimitPicker(live.limitCeilingDb), live.outputBits);
    addEx(last);
    paintCopy(out->extraBuf, sizeof(out->extraBuf), extras);
}

void paintChipsAndFillCaption(
    const QuantapDSPHearingFacts& live,
    QuantapDSPHearingStoryPaint* out,
    int filling,
    const char* delay,
    const char* fillWait,
    const char* taps) {
    dspHearingAddChip(out, live.outputRateLabel);
    if (filling != 0) {
        dspHearingAddChip(out, "Filling");
    } else if (live.delaySeconds < 0.015) {
        dspHearingAddChip(out, "With Music");
    } else {
        char wait[48];
        (void)formatInto(wait, "Wait {}", delay);
        dspHearingAddChip(out, wait);
    }
    dspHearingAddChip(out, taps);
    if (live.toneABBypass != 0) {
        dspHearingAddChip(out, "A/B Curve Off");
    } else if (live.toneShaping != 0) {
        dspHearingAddChip(out, "PEQ");
    }
    dspHearingAddCrossfeedChip(out, live.crossfeedCode);
    char limitChip[48];
    (void)formatInto(limitChip, "Limit {}", dspHearingLimitPicker(live.limitCeilingDb));
    dspHearingAddChip(out, limitChip);

    if (filling != 0) {
        (void)formatInto(out->fillCaptionBuf, "Filling until you hear Music — {} left.", fillWait);
    } else if (live.delaySeconds < 0.015) {
        paintCopy(out->fillCaptionBuf, sizeof(out->fillCaptionBuf), "Filled. Timing stays with Music.");
    } else {
        (void)formatInto(out->fillCaptionBuf, "Filled. Marker is when you hear Music (wait {}).", delay);
    }
}

void paintPipelineFilterLabel(
    const QuantapDSPHearingFacts& live,
    QuantapDSPHearingStoryPaint* out,
    const char* taps,
    int half,
    int bandwidth,
    int phase,
    int protoLive,
    int passLive) {
    char filter[128];
    paintCopy(filter, sizeof(filter), taps);
    auto addPart = [&](const char* p) {
        std::strncat(filter, " · ", sizeof(filter) - std::strlen(filter) - 1);
        std::strncat(filter, p, sizeof(filter) - std::strlen(filter) - 1);
    };
    if (half != 0) {
        addPart("octaves");
    } else if (bandwidth != 0) {
        addPart("hits tight");
    } else {
        addPart(dspHearingShort(phase));
    }
    if (protoLive != 0 && live.prototype != 0) {
        addPart(dspHearingProtoShort(live.prototype));
    }
    if (passLive != 0 && live.passband != 0) {
        addPart(dspHearingPassShort(live.passband));
    }
    paintCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), filter);
}

void paintMake(const QuantapDSPHearingFacts& f, QuantapDSPHearingStoryPaint* out, int enabled) {
    QuantapDSPHearingFacts live = f;
    live.enabled = enabled;
    const int L = live.multiplier > 1 ? live.multiplier : 1;
    const int phase = live.phase;
    const int conv = quantap_dsp_clamp_convolve(live.convolve, phase);
    const int half = quantap_dsp_applies_halfband(conv, phase, L);
    const int bandwidth = quantap_dsp_applies_bandwidth_mix(conv, phase, L);
    char delay[32];
    char fillWait[32];
    char taps[16];
    dspHearingFormatSeconds(delay, sizeof(delay), live.delaySeconds);
    dspHearingFormatSeconds(fillWait, sizeof(fillWait), live.delayRemainingSeconds);
    dspHearingTapsLabel(taps, sizeof(taps), live.taps);
    const int filling = live.delayRemainingSeconds >= 0.05 ? 1 : 0;
    const int passLive = quantap_dsp_passband_applies(phase, conv, L);
    const int protoLive = quantap_dsp_prototype_applies(phase, conv, L);
    const int splitLive = quantap_dsp_split_applies(phase, conv, L);

    if (enabled == 0) {
        QuantapDSPHearingStoryPaint parked{};
        paintMake(f, &parked, 1);
        paintCopy(out->headlineBuf, sizeof(out->headlineBuf), "As Music decoded");
        paintCopy(out->timingBuf, sizeof(out->timingBuf),
                  "No extra wait. The DAC plays what Source captured.");
        paintCopy(out->ringBuf, sizeof(out->ringBuf), "No extra filter ring.");
        (void)formatInto(out->extraBuf, "Turn DSP on to play more samples per second. Parked: {}.", parked.headlineBuf);
        out->fillCaptionBuf[0] = '\0';
        paintCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "—");
        dspHearingAddChip(out, "As Music decoded");
        return;
    }
    if (L <= 1) {
        paintCopy(out->headlineBuf, sizeof(out->headlineBuf), "1× — upsampler bypassed");
        paintCopy(out->timingBuf, sizeof(out->timingBuf),
                  "PEQ, Equal-Loudness, crossfeed and the limiter run at the source rate; with all off the DAC gets the source bits unchanged.");
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "No interpolator. Delay is the limiter look-ahead only.");
        out->extraBuf[0] = '\0';
        out->fillCaptionBuf[0] = '\0';
        paintCopy(out->pipelineFilterBuf, sizeof(out->pipelineFilterBuf), "×1 bypass");
        dspHearingAddChip(out, "1×");
        dspHearingAddCrossfeedChip(out, live.crossfeedCode);
        return;
    }

    char rateBit[80];
    if (live.autoMode != 0) {
        (void)formatInto(rateBit, "Auto {:d}× → {}", L, live.outputRateLabel);
    } else {
        (void)formatInto(rateBit, "{:d}× → {}", L, live.outputRateLabel);
    }

    if (half != 0) {
        (void)formatInto(out->headlineBuf, "With Music, octave by octave · {}", rateBit);
        paintCopy(out->timingBuf, sizeof(out->timingBuf),
                  "Each 2× halfband is linear-phase. Timing stays with Music after a short fill.");
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
                  "Ring before and after, mostly on the last (steepest) step.");
    } else if (bandwidth != 0) {
        (void)formatInto(out->headlineBuf, "Hits stay tight · {}", rateBit);
        paintCopy(out->timingBuf, sizeof(out->timingBuf),
                  "Tones and hits both keep time with Music (two min-phase filters mixed).");
        paintCopy(out->ringBuf, sizeof(out->ringBuf),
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

void quantap_dsp_hearing_story_paint(
    const QuantapDSPHearingFacts* facts,
    QuantapDSPHearingStoryPaint* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapDSPHearingStoryPaint{};
    if (facts == nullptr) {
        return;
    }
    switch (facts->mode) {
    case quantapDSPHearingStoryHold:
        paintHold(*facts, out);
        break;
    case quantapDSPHearingStoryCompare:
        paintCompare(*facts, out);
        break;
    default:
        paintMake(*facts, out, facts->enabled);
        break;
    }
}

} // extern "C"
