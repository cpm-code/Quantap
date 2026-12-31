#include "SpectrumTraceBuild.h"
#include <memory>
#include "SpectrumTraceBuildInternal.hpp"

#include "HostDiagPresentationBridge.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumPolicyBridge.h"

#include <algorithm>
#include <cmath>

#pragma clang fp contract(off)

// Analyser trace build: frame read, lane choice and order, then per-lane geometry.

namespace {

using quantapSpectrumTrace::LaneDraw;
using quantapSpectrumTrace::LaneView;

constexpr double kDeltaFloorDb = -24.0;
constexpr double kDeltaCeilingDb = 24.0;
/// Bit marks as painted on the card (round(exact, 2)).
constexpr double kLevelDb16 = -96.33;
constexpr double kLevelDb24 = -144.49;
constexpr int kMinTraceBins = 5;

bool finiteOrdered(double floor, double ceiling) {
    return std::isfinite(floor) && std::isfinite(ceiling) && ceiling > floor;
}

bool markShows(double mark, double floor, double ceiling) {
    return std::isfinite(mark) && finiteOrdered(floor, ceiling) && mark < ceiling;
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

bool paintMark(double mark, double floor, double ceiling, double* out) {
    if (!markShows(mark, floor, ceiling)) return false;
    if (out != nullptr) *out = mark < floor ? floor : mark;
    return true;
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

double quantap_spectrum_bit_floor_card_level_db(int bits) {
    return cardLevelDb(bits);
}

} // extern "C"
