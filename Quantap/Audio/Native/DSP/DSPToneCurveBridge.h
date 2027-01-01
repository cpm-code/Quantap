#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapDSPToneBand {
    int32_t enabledCode;
    int32_t kindCode;
    int32_t topologyCode;
    int32_t slopeCode;
    double frequency;
    double gainDb;
    double q;
} QuantapDSPToneBand;

void quantap_dsp_tone_band_clamp(
    QuantapDSPToneBand in,
    double nyquist,
    int32_t usesSlope,
    int32_t usesTopology,
    QuantapDSPToneBand* _Nullable out);
int32_t quantap_dsp_tone_band_shapes(
    int32_t enabled, int32_t usesGain, double gainDb);

typedef struct QuantapDSPToneGraphicNode {
    double hz;
    double db;
} QuantapDSPToneGraphicNode;

int32_t quantap_dsp_tone_curve_default_slot_count(void);
int32_t quantap_dsp_tone_curve_max_band_count(void);
int32_t quantap_dsp_tone_curve_max_graphic_nodes(void);
double quantap_dsp_tone_curve_min_trim_db(void);
double quantap_dsp_tone_curve_max_trim_db(void);
double quantap_dsp_tone_curve_clamp_trim_db(double db);
double quantap_dsp_tone_curve_min_tilt_db(void);
double quantap_dsp_tone_curve_max_tilt_db(void);
double quantap_dsp_tone_curve_clamp_tilt_db(double db);
double quantap_dsp_tone_curve_min_shelf_db(void);
double quantap_dsp_tone_curve_max_shelf_db(void);
double quantap_dsp_tone_curve_clamp_shelf_db(double db);
int32_t quantap_dsp_tone_curve_default_grid(QuantapDSPToneBand* _Nullable out, int cap);
int32_t quantap_dsp_tone_curve_uses_graphic_eq(int32_t hasConvolution, int32_t nodeCount);
int32_t quantap_dsp_tone_curve_is_shaping(
    int32_t on, double trimDb, int32_t hasConvolution, int32_t usesGraphic,
    const double* _Nullable graphicDb, int graphicCount,
    const QuantapDSPToneBand* _Nullable bands, int bandCount);
void quantap_dsp_tone_curve_trim_caption(double trimDb, char* _Nullable out, int cap);

typedef struct QuantapDSPToneCurvePresentation {
    int32_t on;
    double trimDb;
    int32_t bandCount;
    int32_t nodeCount;
    int32_t hasConvolution;
} QuantapDSPToneCurvePresentation;

typedef struct QuantapToneSpec {
    int32_t on;
    double trimDb;
    int32_t linearPhase;
    const QuantapDSPToneBand* _Nullable bands;
    int32_t bandCount;
    const QuantapDSPToneGraphicNode* _Nullable nodes;
    int32_t nodeCount;
    int32_t hasConvolution;
    double irSampleRate;
    const double* _Nullable irLeft;
    const double* _Nullable irRight;
    int32_t irTapCount;
    double tiltDb;
    double bassDb;
    double trebleDb;
} QuantapToneSpec;

typedef struct QuantapToneMagnitudeResult {
    int32_t traceWritten;
    double pointDb;
    double peakHz;
    double peakDb;
    double meanDb;
} QuantapToneMagnitudeResult;

void quantap_tone_spec_evaluate_magnitude(
    const QuantapToneSpec* _Nullable spec,
    double sampleRate,
    double minHz,
    double maxHz,
    int32_t count,
    double singleHz,
    double* _Nullable outHz,
    double* _Nullable outDb,
    int32_t outCap,
    QuantapToneMagnitudeResult* _Nullable out);

void quantap_dsp_tone_curve_clamp(
    QuantapDSPToneCurvePresentation in,
    double sampleRate,
    const QuantapDSPToneBand* _Nullable bands,
    const QuantapDSPToneGraphicNode* _Nullable nodes,
    QuantapDSPToneCurvePresentation* _Nullable outPaint,
    QuantapDSPToneBand* _Nullable outBands,
    int outBandCap,
    QuantapDSPToneGraphicNode* _Nullable outNodes,
    int outNodeCap);
void quantap_dsp_tone_curve_soloing(
    QuantapDSPToneCurvePresentation in,
    int32_t index,
    const QuantapDSPToneBand* _Nullable bands,
    QuantapDSPToneCurvePresentation* _Nullable outPaint,
    QuantapDSPToneBand* _Nullable outBands,
    int outBandCap,
    int32_t* _Nullable changed);
enum {
    quantapHearingToneLive = 0,
    quantapHearingToneSolo = 1,
    quantapHearingTonePreset = 2,
    quantapHearingToneLevelMatch = 3,
    quantapHearingToneBypass = 4
};

typedef struct QuantapHearingToneChoice {
    int32_t choice;
    double trimDb;
} QuantapHearingToneChoice;

void quantap_hearing_tone_choose(
    int32_t holdBypass,
    double levelMatchDb,
    int32_t hasPreset,
    int32_t hasSolo,
    QuantapHearingToneChoice* _Nullable out);

void quantap_dsp_tone_curve_flattened(
    QuantapDSPToneCurvePresentation in,
    const QuantapDSPToneBand* _Nullable bands,
    QuantapDSPToneCurvePresentation* _Nullable outPaint,
    QuantapDSPToneBand* _Nullable outBands,
    int outBandCap);
void quantap_dsp_tone_curve_cookbook_bands(
    const QuantapDSPToneBand* _Nullable bands, int bandCount,
    QuantapDSPToneBand* _Nullable outBands, int outBandCap, int32_t* _Nullable outCount);
int32_t quantap_dsp_tone_curve_shipped_headphones(QuantapDSPToneBand* _Nullable outBands, int cap);
int32_t quantap_dsp_tone_curve_shipped_small_room(QuantapDSPToneBand* _Nullable outBands, int cap);
int32_t quantap_dsp_tone_curve_shipped_tilt(QuantapDSPToneBand* _Nullable outBands, int cap);

typedef struct QuantapToneImportFilter {
    int32_t ok;
    int32_t kind;
    int32_t analogMatched;
    double frequency;
    double gainDb;
    double q;
} QuantapToneImportFilter;

QuantapToneImportFilter quantap_tone_import_filter_line(const char* _Nullable line);
void quantap_tone_import_caption(
    int32_t format, int32_t dropped, int32_t count, char* _Nullable out, int cap);
void quantap_tone_import_apo_type(int32_t kind, char* _Nullable out, int cap);

QUANTAP_C_BRIDGE_END
