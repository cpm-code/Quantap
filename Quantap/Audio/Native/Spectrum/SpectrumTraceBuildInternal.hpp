#pragma once

#include "SpectrumTraceBuild.h"

#include <cstdint>
#include <vector>

// Arithmetic mirrors Swift trace path operation-for-operation (FMA contraction off in callers).

namespace quantapSpectrumTrace {

struct Placed {
    float x = 0;
    float y = 0;
};

struct LaneView {
    const float* db = nullptr;
    int dbCount = 0;
    const float* sec = nullptr;
    int secCount = 0;
    double sampleRate = 0;
    int fftSize = 0;

    bool empty() const { return dbCount <= 0; }
};

struct LanePlane {
    std::vector<float> db;
    std::vector<float> sec;
};

struct ColumnMap {
    int binCount = 0;
    int fftSize = 0;
    int pixels = 0;
    double sampleRate = 0;
    double fMin = 0;
    double fMax = 0;
    std::vector<int32_t> column;
};

struct LaneDraw {
    LaneView bins;
    double floorDb = 0;
    double ceilDb = 0;
    int colorID = 0;
    bool fill = false;
    double fillFloorDb = 0;
    /// Below-zero stroke colour, or -1 for none.
    int negativeColorID = -1;
    bool positive = true;
    bool isSigned = false;
};

/// Second-arg tiebreak/signed-zero semantics matching Swift `min`/`max`.
inline double minOf(double x, double y) { return y < x ? y : x; }
inline double maxOf(double x, double y) { return y >= x ? y : x; }

struct VertexWriter {
    QuantapSpectrumTraceVertex* verts = nullptr;
    int cap = 0;
    int total = 0;

    void push(float x, float y, const float rgba[4]) {
        if (verts != nullptr && total < cap) {
            verts[total] = {x, y, rgba[0], rgba[1], rgba[2], rgba[3]};
        }
        ++total;
    }
};

void laneMasks(const QuantapSpectrumTraceSettings& s, uint32_t& laneMask, uint32_t& secMask);
LaneView hzAligned(const LaneView& lane, const LaneView& reference, LanePlane& out);
LaneView passbandMixShared(const LaneView& lane, const LaneView& mix, LanePlane& out);
LaneView displayLane(
    const LaneView& pipe, const LaneView& mix, double fMin, double fMax, int pixels, LanePlane& out);
LaneView pipeDisplayLane(
    const LaneView& pipe,
    const LaneView& tap,
    double fMin,
    double fMax,
    int pixels,
    LanePlane& mixRefOut,
    LanePlane& out);

} // namespace quantapSpectrumTrace

struct QuantapSpectrumTrace {
    std::vector<float> laneDb[quantapSpectrumLaneCount];
    std::vector<float> laneSec[quantapSpectrumLaneCount];
    QuantapSpectrumLaneOut lanes[quantapSpectrumLaneCount]{};
    QuantapSpectrumFrameScalars scalars{};
    /// `pipeDisplay` mix reference and the display lane built from it.
    quantapSpectrumTrace::LanePlane mixRef;
    quantapSpectrumTrace::LanePlane display;
    /// Most recent first.
    std::vector<quantapSpectrumTrace::ColumnMap> columns;
    std::vector<double> sampleT;
    std::vector<double> sampleDb;
    std::vector<quantapSpectrumTrace::Placed> placedPts;
};

namespace quantapSpectrumTrace {

const ColumnMap& columnMapFor(QuantapSpectrumTrace& trace, const LaneView& bins, const QuantapSpectrumTraceSettings& s);

QuantapSpectrumTraceLaneSpan emitLane(
    QuantapSpectrumTrace& trace, const LaneDraw& lane, const QuantapSpectrumTraceSettings& s, VertexWriter& w);

} // namespace quantapSpectrumTrace
