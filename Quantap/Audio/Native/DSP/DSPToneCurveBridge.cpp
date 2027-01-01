#include "DSPToneCurveBridge.h"
#include "DSPToneSynthesis.hpp"

#include "DACAUHALBridgeVolume.h"
#include "DSPKernelBridge.h"
#include "DSPParameterPresentationBridge.h"
#include "DSPToneEQ.h"
#include "DSPToneEQInternal.hpp"
#include "PCMRateConverter.h"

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
constexpr double kMinTilt = -6.0;
constexpr double kMaxTilt = 6.0;
constexpr double kMinShelf = -12.0;
constexpr double kMaxShelf = 12.0;
constexpr double kEps = 0.05;
constexpr double kTiltPivotHz = 1000.0;
constexpr double kTiltQ = 0.5;
constexpr double kBassShelfHz = 105.0;
constexpr double kTrebleShelfHz = 5000.0;
constexpr double kShelfQ = 0.7071067811865476;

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

double quantap_dsp_tone_curve_min_tilt_db(void) { return kMinTilt; }
double quantap_dsp_tone_curve_max_tilt_db(void) { return kMaxTilt; }

double quantap_dsp_tone_curve_clamp_tilt_db(double db) {
    if (!std::isfinite(db)) return 0.0;
    if (db < kMinTilt) return kMinTilt;
    if (db > kMaxTilt) return kMaxTilt;
    return db;
}

double quantap_dsp_tone_curve_min_shelf_db(void) { return kMinShelf; }
double quantap_dsp_tone_curve_max_shelf_db(void) { return kMaxShelf; }

double quantap_dsp_tone_curve_clamp_shelf_db(double db) {
    if (!std::isfinite(db)) return 0.0;
    if (db < kMinShelf) return kMinShelf;
    if (db > kMaxShelf) return kMaxShelf;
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

namespace quantap::dsp {
namespace {

constexpr int kMaxConvTaps = 65536;

std::vector<double> resampleConvolutionIR(const std::vector<double>& src, double fromRate, double toRate) {
    if (src.empty()) return {};
    if (!std::isfinite(fromRate) || !std::isfinite(toRate) || !(fromRate > 0.0) || !(toRate > 0.0)) return {};
    if (std::fabs(fromRate - toRate) < 0.5) return src;
    const double ratio = toRate / fromRate;
    const double scaled = static_cast<double>(src.size()) * ratio;
    if (!std::isfinite(scaled) || !(scaled > 0.0)) return {};
    const double clampedScaled = std::min(scaled, static_cast<double>(kMaxConvTaps));
    const int outCount = std::min(std::max(1, static_cast<int>(std::llround(clampedScaled))), kMaxConvTaps);
    std::vector<double> dst(static_cast<size_t>(outCount), 0.0);
    const int written = quantap_ir_resample(
        src.data(), static_cast<int>(src.size()), fromRate, toRate, dst.data(), outCount);
    return written == outCount ? dst : std::vector<double>{};
}

bool hasAnyNonZero(const std::vector<double>& v) {
    return std::any_of(v.begin(), v.end(), [](double x) { return x != 0.0; });
}

} // namespace

OwnedToneSpec copyToneSpec(const QuantapToneSpec& spec) {
    OwnedToneSpec out{};
    out.on = spec.on != 0 ? 1 : 0;
    out.trimDb = spec.trimDb;
    out.linearPhase = spec.linearPhase != 0 ? 1 : 0;
    if (spec.bands != nullptr && spec.bandCount > 0) {
        const int n = std::min(spec.bandCount, kMaxBands);
        out.bands.assign(spec.bands, spec.bands + n);
    }
    if (spec.nodes != nullptr && spec.nodeCount > 0) {
        const int n = std::min(spec.nodeCount, kMaxNodes);
        out.nodes.assign(spec.nodes, spec.nodes + n);
    }
    out.hasConvolution = spec.hasConvolution != 0 ? 1 : 0;
    out.irSampleRate = spec.irSampleRate;
    if (out.hasConvolution != 0 && spec.irLeft != nullptr && spec.irTapCount > 0) {
        const int n = std::min(spec.irTapCount, kMaxConvTaps);
        out.irLeft.assign(spec.irLeft, spec.irLeft + n);
        if (spec.irRight != nullptr) {
            out.irRight.assign(spec.irRight, spec.irRight + n);
        }
    }
    out.tiltDb = quantap_dsp_tone_curve_clamp_tilt_db(spec.tiltDb);
    out.bassDb = quantap_dsp_tone_curve_clamp_shelf_db(spec.bassDb);
    out.trebleDb = quantap_dsp_tone_curve_clamp_shelf_db(spec.trebleDb);
    return out;
}

OwnedToneSpec applyPreGainToSpec(const OwnedToneSpec& base, double preGainDb) {
    if (!std::isfinite(preGainDb) || std::fabs(preGainDb) < kEps) {
        return base;
    }
    OwnedToneSpec adjusted = base;
    if (adjusted.on == 0) {
        adjusted.on = 1;
        adjusted.bands.clear();
        adjusted.nodes.clear();
        adjusted.hasConvolution = 0;
        adjusted.irSampleRate = 0.0;
        adjusted.irLeft.clear();
        adjusted.irRight.clear();
        adjusted.tiltDb = 0.0;
        adjusted.bassDb = 0.0;
        adjusted.trebleDb = 0.0;
        adjusted.trimDb = quantap_dsp_tone_curve_clamp_trim_db(preGainDb);
    } else {
        adjusted.trimDb = quantap_dsp_tone_curve_clamp_trim_db(adjusted.trimDb + preGainDb);
    }
    return adjusted;
}

bool sameToneSpec(const OwnedToneSpec& a, const OwnedToneSpec& b) {
    if (a.on != b.on || a.linearPhase != b.linearPhase || a.hasConvolution != b.hasConvolution ||
        a.trimDb != b.trimDb || a.irSampleRate != b.irSampleRate ||
        a.tiltDb != b.tiltDb || a.bassDb != b.bassDb || a.trebleDb != b.trebleDb ||
        a.bands.size() != b.bands.size() || a.nodes.size() != b.nodes.size() ||
        a.irLeft.size() != b.irLeft.size() || a.irRight.size() != b.irRight.size()) {
        return false;
    }
    for (size_t i = 0; i < a.bands.size(); ++i) {
        const auto& ba = a.bands[i];
        const auto& bb = b.bands[i];
        if (ba.enabledCode != bb.enabledCode || ba.kindCode != bb.kindCode ||
            ba.topologyCode != bb.topologyCode || ba.slopeCode != bb.slopeCode ||
            ba.frequency != bb.frequency || ba.gainDb != bb.gainDb || ba.q != bb.q) {
            return false;
        }
    }
    for (size_t i = 0; i < a.nodes.size(); ++i) {
        if (a.nodes[i].hz != b.nodes[i].hz || a.nodes[i].db != b.nodes[i].db) {
            return false;
        }
    }
    return a.irLeft == b.irLeft && a.irRight == b.irRight;
}

namespace {

struct BuiltToneDesign {
    SynthesizedToneBlob synthesized;
    std::vector<QuantapToneSOSCoeff> sections;
    std::vector<double> nodeHz;
    std::vector<double> nodeDb;
    double sampleRate = 1.0;
    bool usesConvolution = false;
    bool usesGraphic = false;
};

void appendVoicingSections(
    double tiltDb,
    double bassDb,
    double trebleDb,
    double sr,
    std::vector<QuantapToneSOSCoeff>& sections) {
    const double tilt = quantap_dsp_tone_curve_clamp_tilt_db(tiltDb);
    const double bass = quantap_dsp_tone_curve_clamp_shelf_db(bassDb);
    const double treble = quantap_dsp_tone_curve_clamp_shelf_db(trebleDb);
    QuantapToneSOSCoeff sos{};
    // Cookbook (topology = 0) gives an exact 0 dB tilt pivot at 1 kHz and overshoot-free Butterworth shelves.
    if (std::fabs(tilt) >= kEps) {
        if (quantap_tone_sos_make(quantapDSPToneLowShelf, 0, 1, kTiltPivotHz, -0.5 * tilt, kTiltQ, sr, &sos) != 0) {
            sections.push_back(sos);
        }
        if (quantap_tone_sos_make(quantapDSPToneHighShelf, 0, 1, kTiltPivotHz, 0.5 * tilt, kTiltQ, sr, &sos) != 0) {
            sections.push_back(sos);
        }
    }
    if (std::fabs(bass) >= kEps) {
        if (quantap_tone_sos_make(quantapDSPToneLowShelf, 0, 1, kBassShelfHz, bass, kShelfQ, sr, &sos) != 0) {
            sections.push_back(sos);
        }
    }
    if (std::fabs(treble) >= kEps) {
        if (quantap_tone_sos_make(quantapDSPToneHighShelf, 0, 1, kTrebleShelfHz, treble, kShelfQ, sr, &sos) != 0) {
            sections.push_back(sos);
        }
    }
}

void packSections(const std::vector<QuantapToneSOSCoeff>& sections, std::vector<double>& outSOS) {
    outSOS.clear();
    outSOS.reserve(sections.size() * 5);
    for (const auto& s : sections) {
        outSOS.push_back(s.b0);
        outSOS.push_back(s.b1);
        outSOS.push_back(s.b2);
        outSOS.push_back(s.a1);
        outSOS.push_back(s.a2);
    }
}

BuiltToneDesign buildToneDesign(const OwnedToneSpec& spec, double sampleRate, bool synthesizeFIR) {
    BuiltToneDesign built{};
    const double sr = (std::isfinite(sampleRate) && sampleRate > 1.0) ? sampleRate : 1.0;
    built.sampleRate = sr;

    QuantapDSPToneCurvePresentation inPaint{};
    inPaint.on = spec.on != 0 ? 1 : 0;
    inPaint.trimDb = spec.trimDb;
    inPaint.bandCount = static_cast<int32_t>(spec.bands.size());
    inPaint.nodeCount = static_cast<int32_t>(spec.nodes.size());
    inPaint.hasConvolution = spec.hasConvolution != 0 ? 1 : 0;

    QuantapDSPToneCurvePresentation outPaint{};
    std::vector<QuantapDSPToneBand> outBands(static_cast<size_t>(kMaxBands));
    std::vector<QuantapDSPToneGraphicNode> outNodes(std::max<size_t>(spec.nodes.size(), 1));
    quantap_dsp_tone_curve_clamp(
        inPaint,
        sr,
        spec.bands.empty() ? nullptr : spec.bands.data(),
        spec.nodes.empty() ? nullptr : spec.nodes.data(),
        &outPaint,
        outBands.data(),
        kMaxBands,
        outNodes.data(),
        static_cast<int>(outNodes.size()));
    outBands.resize(static_cast<size_t>(std::max<int32_t>(0, outPaint.bandCount)));
    outNodes.resize(static_cast<size_t>(outPaint.hasConvolution != 0 ? 0 : std::max<int32_t>(0, outPaint.nodeCount)));

    built.usesConvolution = outPaint.hasConvolution != 0;
    built.usesGraphic =
        quantap_dsp_tone_curve_uses_graphic_eq(built.usesConvolution ? 1 : 0, static_cast<int32_t>(outNodes.size())) != 0;
    const double trimGain = quantap_tone_from_db(outPaint.trimDb);

    built.nodeHz.reserve(outNodes.size());
    built.nodeDb.reserve(outNodes.size());
    for (const auto& node : outNodes) {
        built.nodeHz.push_back(node.hz);
        built.nodeDb.push_back(node.db);
    }
    const double tiltDb = quantap_dsp_tone_curve_clamp_tilt_db(spec.tiltDb);
    const double bassDb = quantap_dsp_tone_curve_clamp_shelf_db(spec.bassDb);
    const double trebleDb = quantap_dsp_tone_curve_clamp_shelf_db(spec.trebleDb);
    const bool hasVoicing = std::fabs(tiltDb) >= kEps || std::fabs(bassDb) >= kEps || std::fabs(trebleDb) >= kEps;
    const bool baseShaping = quantap_dsp_tone_curve_is_shaping(
                                 outPaint.on,
                                 outPaint.trimDb,
                                 built.usesConvolution ? 1 : 0,
                                 built.usesGraphic ? 1 : 0,
                                 built.nodeDb.empty() ? nullptr : built.nodeDb.data(),
                                 static_cast<int>(built.nodeDb.size()),
                                 outBands.empty() ? nullptr : outBands.data(),
                                 static_cast<int>(outBands.size())) != 0;
    const bool isShaping = baseShaping || (outPaint.on != 0 && hasVoicing);

    SynthesizedToneBlob& out = built.synthesized;
    out.trimGain = trimGain;
    if (!isShaping) {
        out.bypass = 1;
        out.kind = "bypass";
        return built;
    }

    bool linearPEQActive = false;

    if (built.usesConvolution) {
        out.ir = resampleConvolutionIR(spec.irLeft, spec.irSampleRate, sr);
        if (synthesizeFIR && !out.ir.empty() && !spec.irRight.empty()) {
            out.irR = resampleConvolutionIR(spec.irRight, spec.irSampleRate, sr);
            if (out.irR.size() != out.ir.size()) {
                out.ir.clear();
                out.irR.clear();
            }
        }
        if (hasVoicing) {
            appendVoicingSections(tiltDb, bassDb, trebleDb, sr, built.sections);
            if (synthesizeFIR && !built.sections.empty()) {
                packSections(built.sections, out.sos);
            }
        }
    } else if (built.usesGraphic) {
        const bool linear = spec.linearPhase != 0;
        if (synthesizeFIR) {
            const double passedRate = linear ? -std::fabs(sr) : std::fabs(sr);
            const int totalTaps = quantap_tone_graphic_tap_count_for_rate(passedRate);
            std::vector<double> ir(static_cast<size_t>(std::max(totalTaps, 0)), 0.0);
            if (!ir.empty() &&
                quantap_tone_graphic_make(
                    built.nodeHz.data(), built.nodeDb.data(), static_cast<int>(outNodes.size()), passedRate, ir.data()) != 0) {
                if (linear) {
                    ir.resize(static_cast<size_t>(std::max(totalTaps - 1, 0)));
                }
                if (hasAnyNonZero(ir)) {
                    out.ir = std::move(ir);
                }
            }
            linearPEQActive = linear && !out.ir.empty();
        } else {
            linearPEQActive = linear;
        }
        if (hasVoicing) {
            appendVoicingSections(tiltDb, bassDb, trebleDb, sr, built.sections);
            if (synthesizeFIR && !built.sections.empty()) {
                packSections(built.sections, out.sos);
            }
        }
    } else {
        bool droppedBand = false;
        for (const QuantapDSPToneBand& band : outBands) {
            QuantapDSPParameterPresentation paint{};
            quantap_dsp_tone_kind_presentation(band.kindCode, &paint);
            const int topology = (band.topologyCode == 1 && paint.usesTopology != 0) ? 1 : 0;
            const int slope = band.slopeCode >= 0 ? band.slopeCode : 12;
            QuantapToneSOSCoeff buf[8]{};
            const int made = quantap_tone_sos_make_all(
                band.kindCode,
                topology,
                band.enabledCode != 0 ? 1 : 0,
                band.frequency,
                band.gainDb,
                band.q,
                slope,
                sr,
                buf,
                8);
            const bool bandShapes =
                quantap_dsp_tone_band_shapes(band.enabledCode != 0 ? 1 : 0, paint.usesGain, band.gainDb) != 0;
            if (made == 0 && bandShapes) {
                droppedBand = true;
            }
            for (int i = 0; i < made; ++i) {
                built.sections.push_back(buf[i]);
            }
        }
        if (droppedBand) {
            built.sections.clear();
        } else if (hasVoicing) {
            appendVoicingSections(tiltDb, bassDb, trebleDb, sr, built.sections);
        }
        if (synthesizeFIR) {
            const int sectionCount = static_cast<int>(built.sections.size());
            packSections(built.sections, out.sos);
            if (spec.linearPhase != 0 && !out.sos.empty()) {
                const int totalTaps = quantap_tone_graphic_tap_count_for_rate(-std::fabs(sr));
                std::vector<double> ir(static_cast<size_t>(std::max(totalTaps, 0)), 0.0);
                if (!ir.empty() &&
                    quantap_tone_graphic_make(out.sos.data(), nullptr, -sectionCount, std::fabs(sr), ir.data()) != 0) {
                    ir.resize(static_cast<size_t>(std::max(totalTaps - 1, 0)));
                    if (hasAnyNonZero(ir)) {
                        out.ir = std::move(ir);
                        out.sos.clear();
                        linearPEQActive = true;
                    }
                }
            }
        }
    }

    QuantapToneDesignClass classified{};
    const int32_t classifiedIRCount =
        (!synthesizeFIR && built.usesGraphic) ? 1 : static_cast<int32_t>(out.ir.size());
    quantap_tone_design_classify(
        1,
        built.usesConvolution ? 1 : 0,
        built.usesGraphic ? 1 : 0,
        classifiedIRCount,
        static_cast<int32_t>(built.sections.size()),
        trimGain,
        &classified);
    out.bypass = classified.bypass != 0 ? 1 : 0;
    if (linearPEQActive) {
        out.kind = built.usesGraphic ? "linear-graphic" : "linear-peq";
    } else {
        out.kind = classified.kind;
    }
    return built;
}

} // namespace

SynthesizedToneBlob synthesizeToneBlob(const OwnedToneSpec& spec, double sampleRate) {
    return buildToneDesign(spec, sampleRate, true).synthesized;
}

} // namespace quantap::dsp

extern "C" void quantap_tone_spec_evaluate_magnitude(
    const QuantapToneSpec* spec,
    double sampleRate,
    double minHz,
    double maxHz,
    int32_t count,
    double singleHz,
    double* outHz,
    double* outDb,
    int32_t outCap,
    QuantapToneMagnitudeResult* out) {
    if (out != nullptr) {
        *out = QuantapToneMagnitudeResult{};
    }
    if (spec == nullptr) {
        return;
    }
    const auto built = quantap::dsp::buildToneDesign(quantap::dsp::copyToneSpec(*spec), sampleRate, false);
    const int bypass = built.synthesized.bypass != 0 ? 1 : 0;
    const int usesConv = built.usesConvolution ? 1 : 0;
    const int usesGraphic = built.usesGraphic ? 1 : 0;
    const double* irPtr = built.synthesized.ir.empty() ? nullptr : built.synthesized.ir.data();
    const int irCount = static_cast<int>(built.synthesized.ir.size());
    const double* hzPtr = built.nodeHz.empty() ? nullptr : built.nodeHz.data();
    const double* dbPtr = built.nodeDb.empty() ? nullptr : built.nodeDb.data();
    const int nodeCount = static_cast<int>(built.nodeHz.size());
    const QuantapToneSOSCoeff* secPtr = built.sections.empty() ? nullptr : built.sections.data();
    const int secCount = static_cast<int>(built.sections.size());

    if (out != nullptr && std::isfinite(singleHz) && singleHz > 0.0) {
        out->pointDb = quantap_tone_design_magnitude_db(
            bypass, usesConv, usesGraphic, singleHz, built.sampleRate, built.synthesized.trimGain,
            irPtr, irCount, hzPtr, dbPtr, nodeCount, secPtr, secCount);
    }
    if (outHz != nullptr && outDb != nullptr && outCap > 0) {
        const int wrote = quantap_tone_magnitude_trace(
            bypass, usesConv, usesGraphic, built.sampleRate, built.synthesized.trimGain,
            irPtr, irCount, hzPtr, dbPtr, nodeCount, secPtr, secCount,
            minHz, maxHz, count, outHz, outDb, outCap);
        if (out != nullptr) {
            out->traceWritten = wrote;
            out->meanDb = quantap_dac_volume_bump_level_db(outDb, wrote);
        }
    } else if (out != nullptr && count > 0) {
        quantap_tone_magnitude_peak(
            bypass, usesConv, usesGraphic, built.sampleRate, built.synthesized.trimGain,
            irPtr, irCount, hzPtr, dbPtr, nodeCount, secPtr, secCount,
            minHz, maxHz, count, &out->peakHz, &out->peakDb);
    }
}
