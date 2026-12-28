#include "DSPToneCurveBridge.h"

#include "DSPParameterPresentationBridge.h"
#include "DSPToneEQ.h"
#include "DSPToneEQInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "FixedText.hpp"

namespace {

constexpr int kSlots = 10;
constexpr int kMaxBands = 256;
constexpr int kMaxNodes = 512;
constexpr double kMinTrim = -36.0;
constexpr double kMaxTrim = 6.0;
constexpr double kEps = 0.05;

QuantapDSPToneBand gridBand(int32_t kind, double hz, double q) {
    QuantapDSPToneBand b{};
    b.enabledCode = 1;
    b.kindCode = kind;
    b.topologyCode = 1;
    b.slopeCode = -1;
    b.frequency = hz;
    b.gainDb = 0;
    b.q = q;
    return b;
}

void fillDefaultGrid(QuantapDSPToneBand* out) {
    out[0] = gridBand(quantapDSPToneLowShelf, 105, 0.70);
    out[1] = gridBand(quantapDSPTonePeak, 62, 1.41);
    out[2] = gridBand(quantapDSPTonePeak, 125, 1.41);
    out[3] = gridBand(quantapDSPTonePeak, 250, 1.0);
    out[4] = gridBand(quantapDSPTonePeak, 500, 1.0);
    out[5] = gridBand(quantapDSPTonePeak, 1000, 1.0);
    out[6] = gridBand(quantapDSPTonePeak, 2000, 1.0);
    out[7] = gridBand(quantapDSPTonePeak, 4000, 1.0);
    out[8] = gridBand(quantapDSPTonePeak, 8000, 1.0);
    out[9] = gridBand(quantapDSPToneHighShelf, 10000, 0.70);
}

// Factory presets keep the grid slots but stay cookbook, unlike DSPToneCurve.default.
void fillFactoryGrid(QuantapDSPToneBand* out) {
    fillDefaultGrid(out);
    for (int i = 0; i < kSlots; ++i) out[i].topologyCode = 0;
}

void clampBand(const QuantapDSPToneBand& in, double nyquist, QuantapDSPToneBand* out) {
    QuantapDSPParameterPresentation paint{};
    quantap_dsp_tone_kind_presentation(in.kindCode, &paint);
    quantap_dsp_tone_band_clamp(in, nyquist, paint.usesSlope, paint.usesTopology, out);
}

} // namespace

extern "C" {

int32_t quantap_dsp_tone_curve_default_slot_count(void) { return kSlots; }
int32_t quantap_dsp_tone_curve_max_band_count(void) { return kMaxBands; }
int32_t quantap_dsp_tone_curve_max_graphic_nodes(void) { return kMaxNodes; }
double quantap_dsp_tone_curve_min_trim_db(void) { return kMinTrim; }
double quantap_dsp_tone_curve_max_trim_db(void) { return kMaxTrim; }

double quantap_dsp_tone_curve_clamp_trim_db(double db) {
    if (!std::isfinite(db)) return 0.0;
    if (db < kMinTrim) return kMinTrim;
    if (db > kMaxTrim) return kMaxTrim;
    return db;
}

int32_t quantap_dsp_tone_curve_default_grid(QuantapDSPToneBand* out, int cap) {
    if (out == nullptr || cap < kSlots) return 0;
    fillDefaultGrid(out);
    return kSlots;
}

int32_t quantap_dsp_tone_curve_uses_graphic_eq(int32_t hasConvolution, int32_t nodeCount) {
    return (hasConvolution == 0 && nodeCount >= 2) ? 1 : 0;
}

int32_t quantap_dsp_tone_curve_is_shaping(
    int32_t on, double trimDb, int32_t hasConvolution, int32_t usesGraphic,
    const double* graphicDb, int graphicCount,
    const QuantapDSPToneBand* bands, int bandCount) {
    if (on == 0) return 0;
    if (hasConvolution != 0) return 1;
    if (std::isfinite(trimDb) && std::fabs(trimDb) >= kEps) return 1;
    if (usesGraphic != 0) {
        if (graphicDb == nullptr) return 0;
        for (int i = 0; i < graphicCount; ++i) {
            if (std::fabs(graphicDb[i]) >= kEps) return 1;
        }
        return 0;
    }
    if (bands == nullptr) return 0;
    for (int i = 0; i < bandCount; ++i) {
        if (quantap_dsp_tone_band_shapes(bands[i].enabledCode, usesGain(bands[i].kindCode) ? 1 : 0, bands[i].gainDb) != 0)
            return 1;
    }
    return 0;
}

void quantap_dsp_tone_curve_trim_caption(double trimDb, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (!std::isfinite(trimDb) || std::fabs(trimDb) < 0.05) {
        copyCStr(out, size_t(cap), "0 dB");
        return;
    }
    (void)formatInto(std::span<char>(out, size_t(cap)), "{:+.1f} dB", trimDb);
}

void quantap_dsp_tone_curve_clamp(
    QuantapDSPToneCurvePresentation in, double sampleRate,
    const QuantapDSPToneBand* bands, const QuantapDSPToneGraphicNode* nodes,
    QuantapDSPToneCurvePresentation* outPaint,
    QuantapDSPToneBand* outBands, int outBandCap,
    QuantapDSPToneGraphicNode* outNodes, int outNodeCap) {
    const double safeRate = std::isfinite(sampleRate) && sampleRate > 1.0 ? sampleRate : 48000.0;
    const double nyquist = safeRate / 2.0;
    QuantapDSPToneCurvePresentation next = in;
    next.trimDb = quantap_dsp_tone_curve_clamp_trim_db(in.trimDb);
    const double bandFloor = quantap_dsp_tone_band_min_hz();
    const double gTop = std::max(bandFloor + 1.0, nyquist);
    int nodeN = 0;
    if (nodes != nullptr && outNodes != nullptr) {
        const int take = std::max(0, std::min({in.nodeCount, kMaxNodes, outNodeCap}));
        for (int i = 0; i < take; ++i) {
            QuantapDSPToneGraphicNode n = nodes[i];
            const double rawHz = std::isfinite(n.hz) ? n.hz : bandFloor;
            const double rawDb = std::isfinite(n.db) ? n.db : 0.0;
            n.hz = std::min(std::max(rawHz, bandFloor), gTop);
            n.db = std::min(
                std::max(rawDb, quantap_dsp_tone_band_gain_min_db()),
                quantap_dsp_tone_band_gain_max_db());
            outNodes[i] = n;
        }
        std::sort(outNodes, outNodes + take, [](const QuantapDSPToneGraphicNode& a, const QuantapDSPToneGraphicNode& b) {
            return a.hz < b.hz;
        });
        nodeN = take;
    }
    next.nodeCount = nodeN;
    if (in.hasConvolution != 0) {
        next.nodeCount = 0;
        if (outBands != nullptr && outBandCap > 0) {
            QuantapDSPToneBand grid[kSlots];
            fillDefaultGrid(grid);
            const int take = std::min(kSlots, outBandCap);
            for (int i = 0; i < take; ++i) {
                grid[i].enabledCode = 0;
                grid[i].gainDb = 0;
                outBands[i] = grid[i];
            }
            next.bandCount = take;
        } else {
            next.bandCount = 0;
        }
        if (outPaint) *outPaint = next;
        return;
    }
    if (quantap_dsp_tone_curve_uses_graphic_eq(in.hasConvolution, nodeN) != 0) {
        next.bandCount = 0;
        next.hasConvolution = 0;
        if (outPaint) *outPaint = next;
        return;
    }
    if (outBands == nullptr || outBandCap <= 0) {
        next.bandCount = 0;
        if (outPaint) *outPaint = next;
        return;
    }
    QuantapDSPToneBand grid[kSlots];
    fillDefaultGrid(grid);
    const int n = bands != nullptr ? std::max(0, std::min({in.bandCount, kMaxBands, outBandCap})) : 0;
    int written = 0;
    for (int i = 0; i < n && written < outBandCap; ++i) {
        outBands[written++] = bands[i];
    }
    while (written < kSlots && written < outBandCap) {
        QuantapDSPToneBand pad = grid[written];
        pad.enabledCode = 0;
        outBands[written++] = pad;
    }
    for (int i = 0; i < written; ++i) {
        QuantapDSPToneBand clamped{};
        clampBand(outBands[i], nyquist, &clamped);
        outBands[i] = clamped;
    }
    next.bandCount = written;
    if (outPaint) *outPaint = next;
}

void quantap_dsp_tone_curve_soloing(
    QuantapDSPToneCurvePresentation in, int32_t index,
    const QuantapDSPToneBand* bands,
    QuantapDSPToneCurvePresentation* outPaint,
    QuantapDSPToneBand* outBands, int outBandCap,
    int32_t* changed) {
    if (changed) *changed = 0;
    if (outPaint) *outPaint = in;
    const int n = std::min(in.bandCount, outBandCap);
    if (bands == nullptr || outBands == nullptr) return;
    if (n > 0) std::copy_n(bands, n, outBands);
    const int usesGraphic = quantap_dsp_tone_curve_uses_graphic_eq(in.hasConvolution, in.nodeCount);
    if (index < 0 || index >= in.bandCount || usesGraphic != 0 || in.hasConvolution != 0) return;
    for (int i = 0; i < n; ++i) outBands[i].enabledCode = (i == index) ? 1 : 0;
    if (changed) *changed = 1;
}

void quantap_hearing_tone_choose(
    int32_t holdBypass,
    double levelMatchDb,
    int32_t hasPreset,
    int32_t hasSolo,
    QuantapHearingToneChoice* out) {
    if (out == nullptr) return;
    out->trimDb = 0;
    if (holdBypass != 0) {
        if (std::isfinite(levelMatchDb) && std::fabs(levelMatchDb) >= kEps) {
            out->choice = quantapHearingToneLevelMatch;
            out->trimDb = quantap_dsp_tone_curve_clamp_trim_db(levelMatchDb);
            return;
        }
        out->choice = quantapHearingToneBypass;
        return;
    }
    if (hasPreset != 0) {
        out->choice = quantapHearingTonePreset;
        return;
    }
    out->choice = hasSolo != 0 ? quantapHearingToneSolo : quantapHearingToneLive;
}

void quantap_dsp_tone_curve_flattened(
    QuantapDSPToneCurvePresentation in,
    const QuantapDSPToneBand* bands,
    QuantapDSPToneCurvePresentation* outPaint,
    QuantapDSPToneBand* outBands, int outBandCap) {
    QuantapDSPToneCurvePresentation next = in;
    if (in.hasConvolution != 0 || quantap_dsp_tone_curve_uses_graphic_eq(in.hasConvolution, in.nodeCount) != 0) {
        next.trimDb = 0;
        next.nodeCount = 0;
        next.hasConvolution = 0;
        next.bandCount = quantap_dsp_tone_curve_default_grid(outBands, outBandCap);
        if (outPaint) *outPaint = next;
        return;
    }
    next.trimDb = 0;
    next.nodeCount = 0;
    const int n = (bands != nullptr && outBands != nullptr && outBandCap > 0)
                      ? std::max(0, std::min({in.bandCount, outBandCap}))
                      : 0;
    for (int i = 0; i < n; ++i) {
        QuantapDSPToneBand row = bands[i];
        row.gainDb = 0;
        if (!usesGain(row.kindCode)) row.enabledCode = 0;
        outBands[i] = row;
    }
    next.bandCount = n;
    if (outPaint) *outPaint = next;
}

void quantap_dsp_tone_curve_cookbook_bands(
    const QuantapDSPToneBand* bands, int bandCount,
    QuantapDSPToneBand* outBands, int outBandCap, int32_t* outCount) {
    if (bands == nullptr || outBands == nullptr || bandCount <= 0 || outBandCap <= 0) {
        if (outCount) *outCount = 0;
        return;
    }
    const int n = std::min(bandCount, outBandCap);
    for (int i = 0; i < n; ++i) {
        QuantapDSPToneBand row = bands[i];
        row.topologyCode = 0;
        outBands[i] = row;
    }
    if (outCount) *outCount = n;
}

int32_t quantap_dsp_tone_curve_shipped_headphones(QuantapDSPToneBand* outBands, int cap) {
    if (outBands == nullptr || cap < kSlots) return 0;
    fillFactoryGrid(outBands);
    outBands[0] = QuantapDSPToneBand{1, quantapDSPToneLowShelf, 0, -1, 80, 3.5, 0.7};
    outBands[7] = QuantapDSPToneBand{1, quantapDSPTonePeak, 0, -1, 3200, -2.5, 1.2};
    return kSlots;
}

int32_t quantap_dsp_tone_curve_shipped_small_room(QuantapDSPToneBand* outBands, int cap) {
    if (outBands == nullptr || cap < kSlots) return 0;
    fillFactoryGrid(outBands);
    outBands[0] = QuantapDSPToneBand{1, quantapDSPToneLowCut, 0, -1, 40, 0, 0.707};
    outBands[1] = QuantapDSPToneBand{1, quantapDSPTonePeak, 0, -1, 60, -4, 4.0};
    outBands[2] = QuantapDSPToneBand{1, quantapDSPTonePeak, 0, -1, 120, -3, 4.0};
    return kSlots;
}

int32_t quantap_dsp_tone_curve_shipped_tilt(QuantapDSPToneBand* outBands, int cap) {
    if (outBands == nullptr || cap < kSlots) return 0;
    fillFactoryGrid(outBands);
    outBands[0] = QuantapDSPToneBand{1, quantapDSPToneLowShelf, 0, -1, 120, 2, 0.7};
    outBands[9] = QuantapDSPToneBand{1, quantapDSPToneHighShelf, 0, -1, 4000, -2, 0.7};
    return kSlots;
}

} // extern "C"
