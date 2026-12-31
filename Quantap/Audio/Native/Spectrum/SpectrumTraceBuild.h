#pragma once

#include "SpectrumSharedBufferBridge.h"

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Builds Metal trace vertices for one pane at the presented frame; store lock held only for frame copy. One handle per pane, single-threaded.

/// Backing-pixel position + straight RGBA (matches Metal `TraceVertex`).
typedef struct QuantapSpectrumTraceVertex {
    float x;
    float y;
    float r;
    float g;
    float b;
    float a;
} QuantapSpectrumTraceVertex;

/// Legend visibility bitmask (`SpectrumMode.shows` / `showsDelta`).
enum {
    quantapSpectrumTraceShowTap = 1u << 0,
    quantapSpectrumTraceShowDSP = 1u << 1,
    quantapSpectrumTraceShowShaped = 1u << 2,
    quantapSpectrumTraceShowBypassHold = 1u << 3,
    quantapSpectrumTraceShowTone = 1u << 4,
    quantapSpectrumTraceShowSoloDelta = 1u << 5,
    quantapSpectrumTraceShowPeak = 1u << 6,
    quantapSpectrumTraceShowUnderlay = 1u << 7,
    quantapSpectrumTraceShowDeltaAbove = 1u << 8,
    quantapSpectrumTraceShowDeltaBelow = 1u << 9
};

typedef struct QuantapSpectrumTraceSettings {
    uint32_t showBits;
    /// 1 for the Δ pane (signed Δ lane only).
    int deltaPlot;
    int underlaySeparateLane;
    /// `quantap_spectrum_plot_floor_resolved` inputs (grid bits come from the frame).
    int plotFloorKind;
    int meteringIsDBFS;
    double meteringFloorDb;
    double ceilingDb;
    double fMin;
    double fMax;
    int pixels;
    double plotWidth;
    double plotHeight;
    double scale;
} QuantapSpectrumTraceSettings;

enum { quantapSpectrumTraceMaxLanes = 8 };

/// Vertex counts per drawn lane (draw order: fill, negative stroke, stroke).
typedef struct QuantapSpectrumTraceLaneSpan {
    int colorID;
    int fillCount;
    int negativeCount;
    int strokeCount;
} QuantapSpectrumTraceLaneSpan;

/// Caller-owned vertex buffer (`count = min(total, cap)`). Draw `count` vertices as one triangle list.
typedef struct QuantapSpectrumTraceOut {
    QuantapSpectrumTraceVertex* _Nullable verts;
    int cap;
    int count;
    int total;
    int laneCount;
    QuantapSpectrumTraceLaneSpan lanes[quantapSpectrumTraceMaxLanes];
} QuantapSpectrumTraceOut;

typedef struct QuantapSpectrumTrace QuantapSpectrumTrace;

QuantapSpectrumTrace* _Nonnull quantap_spectrum_trace_create(void);
void quantap_spectrum_trace_destroy(QuantapSpectrumTrace* _Nullable trace);

/// Build pane vertices at `presentSeq` (returns `out->total`, 0 on null/empty).
int quantap_spectrum_trace_build(
    QuantapSpectrumTrace* _Nullable trace,
    QuantapSpectrumStore* _Nullable store,
    uint64_t presentSeq,
    const QuantapSpectrumTraceSettings* _Nullable settings,
    QuantapSpectrumTraceOut* _Nullable out);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Under-trace fill stops at the card's bit mark when it sits inside [plotFloor, ceiling).
double quantap_spectrum_bit_floor_fill_floor_db(double plotFloor, int gridBits, double ceiling);
/// Card constant for a bit depth: −96.33 at ≤16, −144.49 otherwise. `bits` ≤ 0 uses 1.
double quantap_spectrum_bit_floor_card_level_db(int bits);
#endif

QUANTAP_C_BRIDGE_END
