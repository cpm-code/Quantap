#include "SpectrumTraceBuild.h"
#include <memory>
#include "SpectrumTraceBuildInternal.hpp"

#include "HostDiagPresentationBridge.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumPolicyBridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#pragma clang fp contract(off)

// Analyser trace build: frame read, lane choice and order, then per-lane geometry.

namespace {

using quantapSpectrumTrace::LaneDraw;
using quantapSpectrumTrace::LaneView;

constexpr double kDeltaFloorDb = -24.0;
constexpr double kDeltaCeilingDb = 24.0;
/// Bit marks as painted on the card (round(exact, 2)).
constexpr double kLevelDb16 = -96.33;
constexpr double kLevelDb20 = -120.41;
constexpr double kLevelDb24 = -144.49;
constexpr double kGridReplaceHalfStepDb = 3.0;
constexpr double kGutterMinLabelSpacingPt = 10.0;
constexpr int kGutterLabelBudgetMax = 72;
constexpr double kScaleMarks[] = {kLevelDb16, kLevelDb20, kLevelDb24};
constexpr int kMinTraceBins = 5;

bool finiteOrdered(double floor, double ceiling) {
    return std::isfinite(floor) && std::isfinite(ceiling) && ceiling > floor;
}

bool markShows(double mark, double floor, double ceiling) {
    return std::isfinite(mark) && finiteOrdered(floor, ceiling) && mark < ceiling;
}

bool markInRange(double mark, double floor, double ceiling) {
    return markShows(mark, floor, ceiling) && mark >= floor;
}

double cardLevelDb(int bits) {
    const int clamped = quantap_spectrum_source_out_clamped_bits(bits > 0 ? bits : 1);
    return clamped <= 16 ? kLevelDb16 : kLevelDb24;
}

double markDbForCard(int gridBits, double floor, double ceiling) {
    if (gridBits > 0) return cardLevelDb(gridBits);
    if (std::fabs(floor - kLevelDb24) < 0.01 && markShows(kLevelDb24, floor, ceiling)) return kLevelDb24;
    if (markShows(kLevelDb16, floor, ceiling)) return kLevelDb16;
    return cardLevelDb(24);
}

void cardLabel(int gridBits, double floor, double ceiling, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    const double mark = markDbForCard(gridBits, floor, ceiling);
    if (std::fabs(mark - kLevelDb16) < 0.01) {
        std::snprintf(out, static_cast<size_t>(cap), "16-bit");
        return;
    }
    if (std::fabs(mark - kLevelDb24) < 0.01) {
        std::snprintf(out, static_cast<size_t>(cap), "24-bit");
        return;
    }
    const int raw = gridBits > 0 ? gridBits : 0;
    const int bits = raw > 0 ? quantap_spectrum_source_out_clamped_bits(raw) : 24;
    std::snprintf(out, static_cast<size_t>(cap), "%d-bit", bits);
}

bool paintMark(double mark, double floor, double ceiling, double* out) {
    if (!markShows(mark, floor, ceiling)) return false;
    if (out != nullptr) *out = mark < floor ? floor : mark;
    return true;
}

bool replacesMark(double db, double mark, double floor, double ceiling) {
    double paint = 0.0;
    if (!paintMark(mark, floor, ceiling, &paint) || !std::isfinite(db)) return false;
    if (db == mark || db == paint) return true;
    if (!markInRange(mark, floor, ceiling)) return false;
    return std::fabs(db - mark) < kGridReplaceHalfStepDb;
}

bool gutterBitMajor(double levelDb, double floor, double ceiling) {
    if (!std::isfinite(levelDb)) return false;
    for (double mark : kScaleMarks) {
        if (!markInRange(mark, floor, ceiling)) continue;
        if (std::fabs(mark - levelDb) < 0.01) return true;
    }
    return false;
}

int visibleScaleBits(double floor, double ceiling, int* out, int cap) {
    constexpr int kBits[] = {16, 20, 24};
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        if (!markInRange(kScaleMarks[i], floor, ceiling)) continue;
        if (out != nullptr && n < cap) out[n] = kBits[i];
        ++n;
    }
    return n;
}

bool replacesScaleMarks(double db, double floor, double ceiling) {
    if (!std::isfinite(db) || !finiteOrdered(floor, ceiling)) return false;
    for (double mark : kScaleMarks) {
        if (!markInRange(mark, floor, ceiling)) continue;
        if (db == mark || std::fabs(db - mark) < kGridReplaceHalfStepDb) return true;
    }
    return false;
}

bool shows(const QuantapSpectrumTraceSettings& s, uint32_t bit) { return (s.showBits & bit) != 0; }

/// Sizes reused buffers from the last frame; reads again only for a lane that grew (as SpectrumStore).
void readFrame(
    QuantapSpectrumTrace& trace,
    QuantapSpectrumStore* store,
    uint64_t presentSeq,
    const QuantapSpectrumTraceSettings& settings) {
    uint32_t laneMask = 0;
    uint32_t secMask = 0;
    quantapSpectrumTrace::laneMasks(settings, laneMask, secMask);
    for (int attempt = 0; attempt < 3; ++attempt) {
        for (int i = 0; i < quantapSpectrumLaneCount; ++i) {
            auto& db = trace.laneDb[i];
            auto& sec = trace.laneSec[i];
            trace.lanes[i] = {db.empty() ? nullptr : db.data(), static_cast<int>(db.size()), 0,
                              sec.empty() ? nullptr : sec.data(), static_cast<int>(sec.size()), 0, 0, 0, 0, 0};
        }
        quantap_spectrum_store_copy_present_masked(
            store, presentSeq, laneMask, secMask, trace.lanes, &trace.scalars);
        const bool last = attempt == 2;
        bool grew = false;
        for (int i = 0; i < quantapSpectrumLaneCount; ++i) {
            const QuantapSpectrumLaneOut& o = trace.lanes[i];
            auto& db = trace.laneDb[i];
            auto& sec = trace.laneSec[i];
            const int wantDb = last ? std::min(o.dbCount, static_cast<int>(db.size())) : o.dbTotal;
            const int wantSec = last ? std::min(o.dbSecondaryCount, static_cast<int>(sec.size())) : o.dbSecondaryTotal;
            grew = grew || static_cast<size_t>(std::max(wantDb, 0)) > db.size() ||
                   static_cast<size_t>(std::max(wantSec, 0)) > sec.size();
            db.resize(static_cast<size_t>(std::max(wantDb, 0)));
            sec.resize(static_cast<size_t>(std::max(wantSec, 0)));
        }
        if (!grew) return;
    }
}

LaneView laneAt(const QuantapSpectrumTrace& trace, int i) {
    LaneView v;
    v.db = trace.laneDb[i].data();
    v.dbCount = static_cast<int>(trace.laneDb[i].size());
    v.sec = trace.laneSec[i].data();
    v.secCount = static_cast<int>(trace.laneSec[i].size());
    v.sampleRate = trace.lanes[i].sampleRate;
    v.fftSize = trace.lanes[i].fftSize;
    return v;
}

struct Builder {
    QuantapSpectrumTrace& trace;
    const QuantapSpectrumTraceSettings& s;
    QuantapSpectrumTraceOut& out;
    quantapSpectrumTrace::VertexWriter w;
    double floorDb = 0;
    double ceilDb = 0;
    double fillFloorDb = 0;

    void emit(const LaneDraw& lane) {
        const QuantapSpectrumTraceLaneSpan span = quantapSpectrumTrace::emitLane(trace, lane, s, w);
        const bool drew = span.fillCount + span.negativeCount + span.strokeCount > 0;
        if (drew && out.laneCount < quantapSpectrumTraceMaxLanes) out.lanes[out.laneCount++] = span;
    }

    /// A plot lane (needs more than four bins), stroked in `colorID`.
    void add(const LaneView& bins, int colorID, bool fill, int negativeColorID = -1) {
        if (bins.dbCount < kMinTraceBins) return;
        LaneDraw lane;
        lane.bins = bins;
        lane.floorDb = floorDb;
        lane.ceilDb = ceilDb;
        lane.colorID = colorID;
        lane.fill = fill;
        lane.fillFloorDb = fill ? fillFloorDb : floorDb;
        lane.negativeColorID = negativeColorID;
        emit(lane);
    }

    LaneView pipeDisplay(const LaneView& pipe, const LaneView& tap) {
        return quantapSpectrumTrace::pipeDisplayLane(
            pipe, tap.empty() ? pipe : tap, s.fMin, s.fMax, std::max(s.pixels, 1), trace.mixRef, trace.display);
    }

    void deltaPane() {
        const bool above = shows(s, quantapSpectrumTraceShowDeltaAbove);
        const bool below = shows(s, quantapSpectrumTraceShowDeltaBelow);
        const LaneView delta = laneAt(trace, quantapSpectrumLaneDelta);
        if (delta.empty() || !(above || below)) return;
        LaneDraw lane;
        lane.bins = delta;
        lane.floorDb = kDeltaFloorDb;
        lane.ceilDb = kDeltaCeilingDb;
        lane.colorID = quantapSpectrumGPUColorTealSolid;
        lane.fillFloorDb = kDeltaFloorDb;
        lane.negativeColorID = below ? quantapSpectrumGPUColorOrangeSolid : -1;
        lane.positive = above;
        lane.isSigned = true;
        emit(lane);
    }

    void plotPane() {
        const int gridBits = trace.scalars.sourceOutBits;
        floorDb = quantap_spectrum_plot_floor_resolved(s.plotFloorKind, s.meteringIsDBFS, s.meteringFloorDb, gridBits);
        ceilDb = s.ceilingDb;
        fillFloorDb = quantap_spectrum_bit_floor_fill_floor_db(floorDb, gridBits, ceilDb);
        const LaneView tap = laneAt(trace, quantapSpectrumLaneTap);
        const LaneView dsp = laneAt(trace, quantapSpectrumLaneDSP);
        if (shows(s, quantapSpectrumTraceShowBypassHold)) {
            add(laneAt(trace, quantapSpectrumLaneBypassHold), quantapSpectrumGPUColorPurple, false);
        }
        if (shows(s, quantapSpectrumTraceShowTone)) {
            add(laneAt(trace, quantapSpectrumLaneTone), quantapSpectrumGPUColorIndigo, false);
        }
        if (shows(s, quantapSpectrumTraceShowSoloDelta)) {
            add(laneAt(trace, quantapSpectrumLaneSoloDelta), quantapSpectrumGPUColorPink, false);
        }
        if (shows(s, quantapSpectrumTraceShowUnderlay) && s.underlaySeparateLane != 0) {
            add(laneAt(trace, quantapSpectrumLaneUnderlay), quantapSpectrumGPUColorTealFaint, false);
        }
        if (shows(s, quantapSpectrumTraceShowPeak)) {
            if (tap.secCount >= kMinTraceBins) {
                LaneView peak = tap;
                peak.db = tap.sec;
                peak.dbCount = tap.secCount;
                peak.sec = nullptr;
                peak.secCount = 0;
                add(peak, quantapSpectrumGPUColorOrange, false);
            }
        }
        if (shows(s, quantapSpectrumTraceShowDSP)) {
            add(pipeDisplay(dsp, tap), quantapSpectrumGPUColorTeal, false);
        }
        if (shows(s, quantapSpectrumTraceShowShaped)) {
            const LaneView shaped = laneAt(trace, quantapSpectrumLaneShaped);
            const LaneView shapedPipe = laneAt(trace, quantapSpectrumLaneShapedPipe);
            const LaneView lane = shapedPipe.empty()
                                      ? shaped
                                      : quantapSpectrumTrace::displayLane(
                                            shapedPipe, shaped.empty() ? tap : shaped, s.fMin, s.fMax,
                                            std::max(s.pixels, 1), trace.display);
            add(lane, quantapSpectrumGPUColorShaped, false);
        }
        if (shows(s, quantapSpectrumTraceShowTap)) {
            add(tap, quantapSpectrumGPUColorBlue, true);
        }
    }
};

} // namespace

extern "C" {

QuantapSpectrumTrace* quantap_spectrum_trace_create(void) {
    return std::make_unique<QuantapSpectrumTrace>().release();
}

void quantap_spectrum_trace_destroy(QuantapSpectrumTrace* trace) {
    auto owned = std::unique_ptr<QuantapSpectrumTrace>(trace);
}

int quantap_spectrum_trace_build(
    QuantapSpectrumTrace* trace,
    QuantapSpectrumStore* store,
    uint64_t presentSeq,
    const QuantapSpectrumTraceSettings* settings,
    QuantapSpectrumTraceOut* out) {
    if (out != nullptr) {
        out->count = 0;
        out->total = 0;
        out->laneCount = 0;
    }
    if (trace == nullptr || store == nullptr || settings == nullptr || out == nullptr) return 0;
    readFrame(*trace, store, presentSeq, *settings);
    Builder b{*trace, *settings, *out, {out->verts, out->cap, 0}};
    if (settings->deltaPlot != 0) {
        b.deltaPane();
    } else {
        b.plotPane();
    }
    out->total = b.w.total;
    out->count = std::min(b.w.total, std::max(out->cap, 0));
    if (out->verts == nullptr) out->count = 0;
    return out->total;
}

double quantap_spectrum_bit_floor_fill_floor_db(double plotFloor, int gridBits, double ceiling) {
    double paint = 0.0;
    const double mark = markDbForCard(gridBits, plotFloor, ceiling);
    if (!paintMark(mark, plotFloor, ceiling, &paint)) return plotFloor;
    return paint;
}

int quantap_spectrum_bit_floor_shows(double mark, double floor, double ceiling) {
    return markShows(mark, floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_shows_in_range(double mark, double floor, double ceiling) {
    return markInRange(mark, floor, ceiling) ? 1 : 0;
}

double quantap_spectrum_bit_floor_mark_db(int gridBits, double floor, double ceiling) {
    return markDbForCard(gridBits, floor, ceiling);
}

double quantap_spectrum_bit_floor_card_level_db(int bits) {
    return cardLevelDb(bits);
}

void quantap_spectrum_bit_floor_card_label(
    int gridBits, double floor, double ceiling, char* out, int cap) {
    cardLabel(gridBits, floor, ceiling, out, cap);
}

int quantap_spectrum_bit_floor_is_gutter_bit_major(double levelDb, double floor, double ceiling) {
    return gutterBitMajor(levelDb, floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_visible_scale_bits(double floor, double ceiling, int* out, int cap) {
    return visibleScaleBits(floor, ceiling, out, cap);
}

int quantap_spectrum_bit_floor_shows_on_card(int gridBits, double floor, double ceiling) {
    return markShows(markDbForCard(gridBits, floor, ceiling), floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_paint_db(double mark, double floor, double ceiling, double* outDb) {
    return paintMark(mark, floor, ceiling, outDb) ? 1 : 0;
}

int quantap_spectrum_bit_floor_paint_card_db(int gridBits, double floor, double ceiling, double* outDb) {
    return paintMark(markDbForCard(gridBits, floor, ceiling), floor, ceiling, outDb) ? 1 : 0;
}

int quantap_spectrum_bit_floor_replaces_grid_line(double db, double mark, double floor, double ceiling) {
    return replacesMark(db, mark, floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_replaces_grid_line_for_scale_marks(double db, double floor, double ceiling) {
    return replacesScaleMarks(db, floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_replaces_grid_line_for_card(double db, int gridBits, double floor, double ceiling) {
    const double mark = markDbForCard(gridBits, floor, ceiling);
    if (replacesMark(db, mark, floor, ceiling)) return 1;
    return replacesScaleMarks(db, floor, ceiling) ? 1 : 0;
}

int quantap_spectrum_bit_floor_paints_separate_reference_16(int gridBits, double floor, double ceiling) {
    if (!markInRange(kLevelDb16, floor, ceiling)) return 0;
    const double mark = markDbForCard(gridBits, floor, ceiling);
    double paint = 0.0;
    if (!markShows(mark, floor, ceiling) || !paintMark(mark, floor, ceiling, &paint)) return 1;
    return std::fabs(paint - kLevelDb16) >= 0.01 ? 1 : 0;
}

double quantap_spectrum_bit_floor_gutter_axis_step_db(double floor, double ceiling, double plotHeight) {
    if (!finiteOrdered(floor, ceiling) || !std::isfinite(plotHeight) || !(plotHeight > 0.0)) return 2.0;
    const double span = ceiling - floor;
    const double oneSpacing = plotHeight / std::max(span, 1.0);
    const int labels = static_cast<int>(std::ceil(span)) + 1;
    if (oneSpacing >= kGutterMinLabelSpacingPt && labels <= kGutterLabelBudgetMax) return 1.0;
    return 2.0;
}

int quantap_spectrum_bit_floor_caption_toward_ceiling(double lineY, double plotMinY, double captionHeight) {
    if (!std::isfinite(lineY) || !std::isfinite(plotMinY) || !std::isfinite(captionHeight) || !(captionHeight > 0.0)) {
        return 0;
    }
    return lineY - captionHeight >= plotMinY ? 1 : 0;
}

double quantap_spectrum_bit_floor_caption_origin_y(
    double lineY, double plotMinY, double captionHeight, double captionGap) {
    if (quantap_spectrum_bit_floor_caption_toward_ceiling(lineY, plotMinY, captionHeight) != 0) {
        return lineY - captionHeight;
    }
    return lineY + captionGap;
}

} // extern "C"
