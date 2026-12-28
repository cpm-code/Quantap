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

/// Under-trace fill stops at the card's bit mark when it sits inside [plotFloor, ceiling).
double quantap_spectrum_bit_floor_fill_floor_db(double plotFloor, int gridBits, double ceiling);

/// 1 when `mark` is finite and strictly below `ceiling` on an ordered scale.
int quantap_spectrum_bit_floor_shows(double mark, double floor, double ceiling);
/// 1 when `shows` and `mark` is at or above `floor`.
int quantap_spectrum_bit_floor_shows_in_range(double mark, double floor, double ceiling);
/// Rounded 16/24 card mark. `gridBits` ≤ 0 still resolves through the floor rules.
double quantap_spectrum_bit_floor_mark_db(int gridBits, double floor, double ceiling);
/// Card constant for a bit depth: −96.33 at ≤16, −144.49 otherwise. `bits` ≤ 0 uses 1.
double quantap_spectrum_bit_floor_card_level_db(int bits);
/// "16-bit" or "24-bit" for that mark. A mark outside those constants uses the clamped depth.
void quantap_spectrum_bit_floor_card_label(
    int gridBits, double floor, double ceiling, char* _Nullable out, int cap);
/// 1 when `levelDb` is within 0.01 dB of a 16/20/24 mark that sits inside the scale.
int quantap_spectrum_bit_floor_is_gutter_bit_major(double levelDb, double floor, double ceiling);
/// Writes the bit depths of in-range scale marks (16, then 20, then 24). Returns how many.
int quantap_spectrum_bit_floor_visible_scale_bits(
    double floor, double ceiling, int* _Nullable out, int cap);
/// 1 when the card mark is inside the scale (`shows` of that mark).
int quantap_spectrum_bit_floor_shows_on_card(int gridBits, double floor, double ceiling);
/// 1 and `*outDb` when the mark is on the scale. A mark below `floor` paints at `floor`.
int quantap_spectrum_bit_floor_paint_db(double mark, double floor, double ceiling, double* _Nullable outDb);
int quantap_spectrum_bit_floor_paint_card_db(int gridBits, double floor, double ceiling, double* _Nullable outDb);
/// 1 when a grid line at `db` is the mark, its paint, or within 3 dB of an in-range mark.
int quantap_spectrum_bit_floor_replaces_grid_line(double db, double mark, double floor, double ceiling);
int quantap_spectrum_bit_floor_replaces_grid_line_for_scale_marks(double db, double floor, double ceiling);
int quantap_spectrum_bit_floor_replaces_grid_line_for_card(double db, int gridBits, double floor, double ceiling);
/// 1 when the 16-bit reference is in range and does not share the card mark's paint.
int quantap_spectrum_bit_floor_paints_separate_reference_16(int gridBits, double floor, double ceiling);
/// 1 dB when labels fit, otherwise 2. Unusable geometry returns 2.
double quantap_spectrum_bit_floor_gutter_axis_step_db(double floor, double ceiling, double plotHeight);
/// 1 when the caption fits above the line. Non-finite or non-positive height returns 0.
int quantap_spectrum_bit_floor_caption_toward_ceiling(double lineY, double plotMinY, double captionHeight);
double quantap_spectrum_bit_floor_caption_origin_y(
    double lineY, double plotMinY, double captionHeight, double captionGap);

QUANTAP_C_BRIDGE_END
