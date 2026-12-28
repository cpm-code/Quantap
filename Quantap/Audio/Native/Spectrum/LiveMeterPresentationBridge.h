#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

double quantap_live_meter_max_frame_hertz(void);
float quantap_live_meter_silence(void);
float quantap_live_meter_presentation_quantum(void);
/// `choice` 0 follows the screen up to 120. 30, 60, and 120 are fixed rates.
float quantap_live_meter_preferred_frame_hertz(int32_t screenMaximum, int32_t choice);
int32_t quantap_live_meter_is_audible(float level);
int32_t quantap_live_meter_may_skip_frame(
    float instantL,
    float instantR,
    float left,
    float right,
    float holdL,
    float holdR);
float quantap_live_meter_presentation_key(float level);
int64_t quantap_live_meter_label_bucket(double db);

double quantap_vu_gpu_min_db(void);
double quantap_vu_gpu_db(float level);
double quantap_vu_gpu_fraction(double db, double floor, double ceiling);
double quantap_vu_gpu_fill_width(
    float level,
    double trackWidth,
    double floor,
    double ceiling);

/// Preferred fill-bar rate; screen clamps higher caps, slower caps stay at `maxFrameHertz`.
float quantap_fill_bar_preferred_frame_hertz(int32_t screenMaximum, double maxFrameHertz);

double quantap_delay_fill_fraction(int frames, int multiplier, int taps);
double quantap_delay_fill_sync(double seconds, double target);
/// Non-finite samples and gaps > `gapHoldSeconds` hold `*shown`.
void quantap_sync_fill_smooth_step(
    double* _Nonnull shown,
    int* _Nonnull primed,
    double sample,
    double dt,
    double seconds,
    double gapHoldSeconds);
double quantap_sync_fill_smooth_push(
    double* _Nonnull shown,
    int* _Nonnull primed,
    int* _Nonnull hasClock,
    double* _Nonnull lastTime,
    double sample,
    double now,
    double seconds,
    double gapHoldSeconds);

typedef enum QuantapMeterScalePreset : int32_t {
    quantapMeterScalePresetPeak __attribute__((swift_name("peak"))) = 0,
    quantapMeterScalePresetDeep24 __attribute__((swift_name("deep24"))) = 1,
    quantapMeterScalePresetK14 __attribute__((swift_name("k14"))) = 2,
    quantapMeterScalePresetLUFS __attribute__((swift_name("lufs"))) = 3
} __attribute__((enum_extensibility(open))) QuantapMeterScalePreset;

typedef enum QuantapLevelMeterZoomSpan : int32_t {
    quantapLevelMeterZoomSpanFull __attribute__((swift_name("full"))) = 0,
    quantapLevelMeterZoomSpanDB12 __attribute__((swift_name("db12"))) = 1,
    quantapLevelMeterZoomSpanDB24 __attribute__((swift_name("db24"))) = 2
} __attribute__((enum_extensibility(open))) QuantapLevelMeterZoomSpan;

typedef enum QuantapVUMeterGPUTone : int32_t {
    quantapVUMeterGPUToneGreen __attribute__((swift_name("green"))) = 0,
    quantapVUMeterGPUToneOrange __attribute__((swift_name("orange"))) = 1,
    quantapVUMeterGPUToneRed __attribute__((swift_name("red"))) = 2
} __attribute__((enum_extensibility(open))) QuantapVUMeterGPUTone;

typedef struct QuantapMeterScalePresentation {
    char persistBuf[16];
    char menuTitleBuf[24];
    char captionBuf[16];
    char helpBuf[160];
    char labelBuf[8];
    double floor;
    double ceiling;
    double reference;
    int32_t hasReference;
    double loudSpan;
    int32_t hasLoudSpan;
} QuantapMeterScalePresentation;

typedef struct QuantapVUMeterGPUTonePresentation {
    float r, g, b, a;
    float peakR, peakG, peakB, peakA;
} QuantapVUMeterGPUTonePresentation;

typedef struct QuantapMeterVertex {
    float x, y, r, g, b, a;
} QuantapMeterVertex;

typedef struct QuantapMeterColor {
    float r, g, b, a;
} QuantapMeterColor;

typedef struct QuantapMeterTrack {
    double x, y, width, height;
} QuantapMeterTrack;

typedef struct QuantapVUMeterBarsIn {
    float left, right, holdLeft, holdRight;
    QuantapMeterTrack trackL, trackR;
    double scale, floor, ceiling;
} QuantapVUMeterBarsIn;

typedef struct QuantapFillBarLane {
    double fill, peak;
    int32_t showWait;
    QuantapMeterColor fillColor, waitColor, marker;
} QuantapFillBarLane;

enum {
    quantapVUMeterBarsMaxVertices = 24,
    quantapFillBarVerticesPerLane = 24
};

/// VU fill + hold-peak triangles in points × `scale` (clamped to `cap`).
int32_t quantap_vu_meter_build_bars(
    const QuantapVUMeterBarsIn* _Nullable in,
    QuantapMeterVertex* _Nullable out,
    int32_t cap);

/// Stacked fill-bar lanes (track, wait, fill, marker), clamped to `cap`.
int32_t quantap_fill_bar_build(
    const QuantapFillBarLane* _Nullable lanes,
    int32_t laneCount,
    double width,
    double height,
    double scale,
    QuantapMeterVertex* _Nullable out,
    int32_t cap);

typedef struct QuantapLiveMeterChannel {
    float level;
    float hold;
    double holdUntil;
} QuantapLiveMeterChannel;

/// Advance one channel by `dt` s on -60..0 dB scale; peak hold is 1.7 s (3 s past -1 dBFS).
void quantap_live_meter_ballistics_step(
    QuantapLiveMeterChannel* _Nullable channel,
    float instant,
    double dt,
    double now);

void quantap_meter_scale_preset_presentation(int32_t code, QuantapMeterScalePresentation* _Nullable out);
void quantap_level_meter_zoom_span_presentation(int32_t code, QuantapMeterScalePresentation* _Nullable out);
int32_t quantap_vu_meter_gpu_tone_from_db(double db);
void quantap_vu_meter_gpu_tone_presentation(int32_t code, QuantapVUMeterGPUTonePresentation* _Nullable out);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_vu_meter_gpu_tone_color(double db, int32_t peak, QuantapMeterColor* _Nullable out);
#endif

QUANTAP_C_BRIDGE_END

#include "LiveMeterPresentBridge.h"
