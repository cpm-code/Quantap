#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapHALProbeFacts {
    int32_t ingestOn;
    uint64_t ioCallbacks;
    uint32_t ioBufferFrames;
    double probeUs;
    double residualUs;
    double lsbUs;
    double missUs;
    double absorbUs;
    double packUs;
    double convertUs;
    double stereoPackUs;
    double writeUs;
    double gridUs;
    double huntUs;
} QuantapHALProbeFacts;

typedef struct QuantapHALOverloadFacts {
    int32_t tapOverloads;
    int32_t outputOverloads;
    int32_t droppedIngests;
    int32_t abnormalStops;
    int32_t hasLastEvent;
    char lastEvent[24];
} QuantapHALOverloadFacts;

void quantap_hal_probe_chip_label(
    const QuantapHALProbeFacts* _Nullable facts,
    char* _Nullable buf,
    int32_t cap);

void quantap_hal_overload_label(
    const QuantapHALOverloadFacts* _Nullable facts,
    char* _Nullable buf,
    int32_t cap);

enum {
    quantapSpectrumGPUColorBlue = 0,
    quantapSpectrumGPUColorTeal = 1,
    quantapSpectrumGPUColorTealSolid = 2,
    quantapSpectrumGPUColorTealFaint = 3,
    quantapSpectrumGPUColorOrange = 4,
    quantapSpectrumGPUColorOrangeSolid = 5,
    quantapSpectrumGPUColorPurple = 6,
    quantapSpectrumGPUColorIndigo = 7,
    quantapSpectrumGPUColorPink = 8,
    quantapSpectrumGPUColorShaped = 9
};

typedef struct QuantapRGBA {
    float r;
    float g;
    float b;
    float a;
} QuantapRGBA;

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dsp_tone_plot_min_db(void);
double quantap_dsp_tone_plot_max_db(void);
#endif
/// Log-frequency position in 0…1. Hz below `minHz` pins to the left. A flat range stays defined.
double quantap_dsp_tone_plot_log_fraction(double hz, double minHz, double maxHz);
/// Inverse of the log fraction. `t` is the 0…1 position across `[minHz, maxHz]`.
double quantap_dsp_tone_plot_hz_at_fraction(double t, double minHz, double maxHz);
/// dB position in 0…1 across the tone plot range, clamped.
double quantap_dsp_tone_plot_db_fraction(double db);
/// Inverse of the dB fraction. `t` 0 is the top of the plot.
double quantap_dsp_tone_plot_db_at_fraction(double t);
double quantap_dsp_tone_log10_hz(double hz);
double quantap_dsp_tone_hz_from_log10(double logHz);
int32_t quantap_dsp_tone_plot_major_hz(double* _Nullable out, int32_t cap);
int32_t quantap_dsp_tone_plot_minor_hz(double* _Nullable out, int32_t cap);
int32_t quantap_dsp_tone_plot_db_ticks(double* _Nullable out, int32_t cap);
void quantap_dsp_tone_plot_band_hsb(
    int32_t index,
    double* _Nullable hue,
    double* _Nullable saturation,
    double* _Nullable brightness);

QuantapRGBA quantap_spectrum_gpu_color(int32_t id);
QuantapRGBA quantap_spectrum_gpu_fill(float r, float g, float b);

void quantap_post_scrub_line(
    const char* _Nullable tag,
    int32_t hasPos,
    double posSeconds,
    double measuredHz,
    int32_t matches,
    int32_t lost,
    int32_t musicIO,
    int32_t hold,
    int32_t splice,
    double sinceScrubSeconds,
    char* _Nullable buf,
    int32_t cap);

void quantap_paths_app_support_name(char* _Nullable out, int cap);
int32_t quantap_paths_is_own_virtual_device(const char* _Nullable name);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_lan_pick_ipv4(const char* _Nullable prefer, const char* _Nullable packed, char* _Nullable out, int cap);
#endif
int32_t quantap_lan_active_keep(const char* _Nullable prefer, const char* _Nullable name);
void quantap_lan_system_image(
    const char* _Nullable interfaceType, const char* _Nullable displayName, char* _Nullable out, int cap);

QUANTAP_C_BRIDGE_END
