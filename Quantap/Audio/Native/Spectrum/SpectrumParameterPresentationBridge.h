#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapSpectrumParameterPresentation {
    char persistBuf[24];
    char pickerLabelBuf[24];
    char helpBuf[640];
    double numeric;
    int32_t intNumeric;
    int32_t flagA;
    int32_t flagB;
} QuantapSpectrumParameterPresentation;

typedef enum QuantapSpectrumSlope : int32_t {
    quantapSpectrumSlopeNone __attribute__((swift_name("none"))) = 0,
    quantapSpectrumSlopePink __attribute__((swift_name("pink"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumSlope;

typedef enum QuantapSpectrumAveraging : int32_t {
    quantapSpectrumAveragingNone __attribute__((swift_name("none"))) = 0,
    quantapSpectrumAveragingFast __attribute__((swift_name("fast"))) = 1,
    quantapSpectrumAveragingSlow __attribute__((swift_name("slow"))) = 2,
    quantapSpectrumAveragingInfinite __attribute__((swift_name("infinite"))) = 3
} __attribute__((enum_extensibility(open))) QuantapSpectrumAveraging;

typedef enum QuantapSpectrumSmoothing : int32_t {
    quantapSpectrumSmoothingNone __attribute__((swift_name("none"))) = 0,
    quantapSpectrumSmoothingTwelfth __attribute__((swift_name("twelfth"))) = 1,
    quantapSpectrumSmoothingSixth __attribute__((swift_name("sixth"))) = 2,
    quantapSpectrumSmoothingThird __attribute__((swift_name("third"))) = 3,
    quantapSpectrumSmoothingOctave __attribute__((swift_name("octave"))) = 4
} __attribute__((enum_extensibility(open))) QuantapSpectrumSmoothing;

typedef enum QuantapSpectrumChannel : int32_t {
    quantapSpectrumChannelSum __attribute__((swift_name("sum"))) = 0,
    quantapSpectrumChannelLeft __attribute__((swift_name("left"))) = 1,
    quantapSpectrumChannelRight __attribute__((swift_name("right"))) = 2,
    quantapSpectrumChannelBoth __attribute__((swift_name("both"))) = 3,
    quantapSpectrumChannelDifference __attribute__((swift_name("difference"))) = 4
} __attribute__((enum_extensibility(open))) QuantapSpectrumChannel;

typedef enum QuantapSpectrumSecondary : int32_t {
    quantapSpectrumSecondaryNone __attribute__((swift_name("none"))) = 0,
    quantapSpectrumSecondaryRealtimeMax __attribute__((swift_name("realtimeMax"))) = 1,
    quantapSpectrumSecondaryAllTimeMax __attribute__((swift_name("allTimeMax"))) = 2
} __attribute__((enum_extensibility(open))) QuantapSpectrumSecondary;

typedef enum QuantapSpectrumWindow : int32_t {
    quantapSpectrumWindowHann __attribute__((swift_name("hann"))) = 0,
    quantapSpectrumWindowBlackman __attribute__((swift_name("blackman"))) = 1,
    quantapSpectrumWindowRectangular __attribute__((swift_name("rectangular"))) = 2
} __attribute__((enum_extensibility(open))) QuantapSpectrumWindow;

void quantap_spectrum_slope_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_slope_parse(const char* _Nullable raw);
void quantap_spectrum_averaging_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_averaging_parse(const char* _Nullable raw);
void quantap_spectrum_smoothing_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_smoothing_parse(const char* _Nullable raw);
void quantap_spectrum_channel_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_channel_parse(const char* _Nullable raw);
void quantap_spectrum_secondary_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_secondary_parse(const char* _Nullable raw);
void quantap_spectrum_window_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_window_parse(const char* _Nullable raw);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Picker `QuantapSpectrumWindow` → `QuantapSpectrumFFTWindow`. Unknown codes are Hann.
int32_t quantap_spectrum_window_fft_kernel(int32_t code);
/// Picker `QuantapSpectrumChannel` → `QuantapSpectrumFFTChannel`. Unknown codes are sum.
/// L&R (`both`) maps to left so Peak / Max follow the upper trace.
int32_t quantap_spectrum_channel_fft_kernel(int32_t code);
#endif

void quantap_spectrum_enable_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_enable_parse(const char* _Nullable raw);
void quantap_spectrum_push_work_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
void quantap_spectrum_fft_job_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_fft_job_parse(const char* _Nullable raw);
void quantap_spectrum_fft_fanout_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_fft_fanout_parse(const char* _Nullable raw);
void quantap_spectrum_plot_floor_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_plot_floor_parse(const char* _Nullable raw);
void quantap_spectrum_metering_presentation(int32_t code, QuantapSpectrumParameterPresentation* _Nullable out);
int32_t quantap_spectrum_metering_parse(const char* _Nullable raw);
int quantap_spectrum_metering_grid_levels(
    double floor, double ceiling, double step, double* _Nullable out, int cap);

typedef enum QuantapSpectrumEnable : int32_t {
    quantapSpectrumEnableOff __attribute__((swift_name("off"))) = 0,
    quantapSpectrumEnableOn __attribute__((swift_name("on"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumEnable;

typedef enum QuantapSpectrumPushWork : int32_t {
    quantapSpectrumPushWorkMetersAndFFT __attribute__((swift_name("metersAndFFT"))) = 0,
    quantapSpectrumPushWorkFFTOnly __attribute__((swift_name("fftOnly"))) = 1,
    quantapSpectrumPushWorkMetersOnly __attribute__((swift_name("metersOnly"))) = 2
} __attribute__((enum_extensibility(open))) QuantapSpectrumPushWork;

typedef enum QuantapSpectrumFFTJob : int32_t {
    quantapSpectrumFFTJobTap __attribute__((swift_name("tap"))) = 0,
    quantapSpectrumFFTJobDSP __attribute__((swift_name("dsp"))) = 1,
    quantapSpectrumFFTJobShaped __attribute__((swift_name("shaped"))) = 2,
    quantapSpectrumFFTJobCompare __attribute__((swift_name("compare"))) = 3,
    quantapSpectrumFFTJobHold __attribute__((swift_name("hold"))) = 4,
    quantapSpectrumFFTJobTone __attribute__((swift_name("tone"))) = 5,
    quantapSpectrumFFTJobSolo __attribute__((swift_name("solo"))) = 6
} __attribute__((enum_extensibility(open))) QuantapSpectrumFFTJob;

typedef enum QuantapSpectrumFFTFanout : int32_t {
    quantapSpectrumFFTFanoutSerial __attribute__((swift_name("serial"))) = 0,
    quantapSpectrumFFTFanoutConcurrent __attribute__((swift_name("concurrent"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumFFTFanout;

typedef enum QuantapSpectrumPlotFloor : int32_t {
    quantapSpectrumPlotFloorAuto __attribute__((swift_name("auto"))) = 0,
    quantapSpectrumPlotFloorDBFS110 __attribute__((swift_name("dbfs110"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumPlotFloor;

typedef enum QuantapSpectrumMetering : int32_t {
    quantapSpectrumMeteringDBFS __attribute__((swift_name("dbfs"))) = 0,
    quantapSpectrumMeteringDBFS30 __attribute__((swift_name("dbfs30"))) = 1,
    quantapSpectrumMeteringDBFS15 __attribute__((swift_name("dbfs15"))) = 2,
    quantapSpectrumMeteringK20 __attribute__((swift_name("k20"))) = 3,
    quantapSpectrumMeteringK14 __attribute__((swift_name("k14"))) = 4,
    quantapSpectrumMeteringK12 __attribute__((swift_name("k12"))) = 5,
    quantapSpectrumMeteringLUFSML __attribute__((swift_name("lufsML"))) = 6,
    quantapSpectrumMeteringLUFSSL __attribute__((swift_name("lufsSL"))) = 7
} __attribute__((enum_extensibility(open))) QuantapSpectrumMetering;

typedef enum QuantapSpectrumSourceOut : int32_t {
    quantapSpectrumSourceOutInt16 __attribute__((swift_name("int16"))) = 16,
    quantapSpectrumSourceOutInt24 __attribute__((swift_name("int24"))) = 24
} __attribute__((enum_extensibility(open))) QuantapSpectrumSourceOut;

int32_t quantap_spectrum_source_out_clamped_bits(int32_t bits);
void quantap_spectrum_source_out_presentation(
    int32_t bits, char* _Nullable picker, int pickerCap, char* _Nullable help, int helpCap);
double quantap_spectrum_source_out_scale(int32_t bits);

typedef enum QuantapSpectrumDSPAlign : int32_t {
    quantapSpectrumDSPAlignTapNow __attribute__((swift_name("tapNow"))) = 0,
    quantapSpectrumDSPAlignFIRPeak __attribute__((swift_name("firPeak"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumDSPAlign;

void quantap_spectrum_dsp_align_presentation(
    int32_t code, char* _Nullable persist, int persistCap, char* _Nullable help, int helpCap);
int32_t quantap_spectrum_dsp_align_parse(const char* _Nullable raw);
int32_t quantap_spectrum_dsp_align_uses_hold_feed(int32_t code);
int32_t quantap_spectrum_dsp_align_tap_lane(int32_t dspLive, uint64_t holdPublished);
int32_t quantap_spectrum_dsp_align_dsp_hop_frames(int32_t tapHop, int32_t multiplier);
int32_t quantap_spectrum_dsp_align_hold_hop_frames(int32_t tapHop);

double quantap_spectrum_hold_dsp_sample_rate(double tapRate, int32_t multiplier, int32_t tapRateLive);
int32_t quantap_spectrum_hold_tap_frames_for_fft(int32_t fftSize, int32_t multiplier);

typedef enum QuantapSpectrumPumpCadence : int32_t {
    quantapSpectrumPumpCadenceTapVU __attribute__((swift_name("tapVU"))) = 0,
    quantapSpectrumPumpCadenceFFT __attribute__((swift_name("fft"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumPumpCadence;

typedef enum QuantapSpectrumLegendItem : int32_t {
    quantapSpectrumLegendItemTap __attribute__((swift_name("tap"))) = 0,
    quantapSpectrumLegendItemDSP __attribute__((swift_name("dsp"))) = 1,
    quantapSpectrumLegendItemShaped __attribute__((swift_name("shaped"))) = 2,
    quantapSpectrumLegendItemBypassHold __attribute__((swift_name("bypassHold"))) = 3,
    quantapSpectrumLegendItemTone __attribute__((swift_name("tone"))) = 4,
    quantapSpectrumLegendItemSoloDelta __attribute__((swift_name("soloDelta"))) = 5,
    quantapSpectrumLegendItemPeak __attribute__((swift_name("peak"))) = 6,
    quantapSpectrumLegendItemUnderlay __attribute__((swift_name("underlay"))) = 7,
    quantapSpectrumLegendItemKernel __attribute__((swift_name("kernel"))) = 8,
    quantapSpectrumLegendItemNyquist __attribute__((swift_name("nyquist"))) = 9
} __attribute__((enum_extensibility(open))) QuantapSpectrumLegendItem;

void quantap_spectrum_legend_item_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap,
    double* _Nullable r, double* _Nullable g, double* _Nullable b);

void quantap_spectrum_legend_stored(uint32_t hiddenBits, char* _Nullable out, int cap);
uint32_t quantap_spectrum_legend_parse_stored(const char* _Nullable stored);
int32_t quantap_spectrum_legend_shows(uint32_t hiddenBits, int32_t code);
uint32_t quantap_spectrum_legend_toggled(uint32_t hiddenBits, int32_t code);

typedef enum QuantapSpectrumDeltaMark : int32_t {
    quantapSpectrumDeltaMarkAbove __attribute__((swift_name("above"))) = 0,
    quantapSpectrumDeltaMarkBelow __attribute__((swift_name("below"))) = 1,
    quantapSpectrumDeltaMarkNyquist __attribute__((swift_name("nyquist"))) = 2
} __attribute__((enum_extensibility(open))) QuantapSpectrumDeltaMark;

void quantap_spectrum_delta_mark_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap,
    double* _Nullable r, double* _Nullable g, double* _Nullable b);

void quantap_spectrum_delta_legend_stored(uint32_t hiddenBits, char* _Nullable out, int cap);
uint32_t quantap_spectrum_delta_legend_parse_stored(const char* _Nullable stored);
int32_t quantap_spectrum_delta_legend_shows(uint32_t hiddenBits, int32_t code);
uint32_t quantap_spectrum_delta_legend_toggled(uint32_t hiddenBits, int32_t code);

typedef enum QuantapSpectrumKernelBand : int32_t {
    quantapSpectrumKernelBandPassband __attribute__((swift_name("passband"))) = 0,
    quantapSpectrumKernelBandTransition __attribute__((swift_name("transition"))) = 1,
    quantapSpectrumKernelBandImages __attribute__((swift_name("images"))) = 2,
    quantapSpectrumKernelBandUltrasonic __attribute__((swift_name("ultrasonic"))) = 3
} __attribute__((enum_extensibility(open))) QuantapSpectrumKernelBand;

void quantap_spectrum_kernel_band_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap);
int32_t quantap_spectrum_kernel_band_parse(const char* _Nullable raw);
int32_t quantap_spectrum_kernel_band_bounds(
    int32_t code, double tapNyquist, double dspNyquist, double passbandFraction,
    int32_t multiplier, int32_t noiseShapeAt, double floorHz,
    double* _Nullable lo, double* _Nullable hi);

typedef enum QuantapSpectrumClockMismatch : int32_t {
    quantapSpectrumClockMismatchMatch __attribute__((swift_name("match"))) = 0,
    quantapSpectrumClockMismatchLogAboveTap __attribute__((swift_name("logAboveTap"))) = 1,
    quantapSpectrumClockMismatchTapAboveLog __attribute__((swift_name("tapAboveLog"))) = 2,
    quantapSpectrumClockMismatchUnknown __attribute__((swift_name("unknown"))) = 3
} __attribute__((enum_extensibility(open))) QuantapSpectrumClockMismatch;

void quantap_spectrum_clock_mismatch_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap);
int32_t quantap_spectrum_clock_mismatch_parse(const char* _Nullable raw);
int32_t quantap_spectrum_clock_mismatch_resolve(
    int32_t logOK, int32_t tapOK, int32_t ratesMatch, int32_t logAboveTap);
int32_t quantap_spectrum_clock_mismatch_is_mismatch(int32_t code);

typedef enum QuantapSpectrumCombKind : int32_t {
    quantapSpectrumCombKindNone __attribute__((swift_name("none"))) = 0,
    quantapSpectrumCombKindComb __attribute__((swift_name("comb"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumCombKind;

void quantap_spectrum_comb_kind_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap);

typedef enum QuantapSpectrumLastStageView : int32_t {
    quantapSpectrumLastStageViewOff __attribute__((swift_name("off"))) = 0,
    quantapSpectrumLastStageViewHPTPDF __attribute__((swift_name("hpTPDF"))) = 1,
    quantapSpectrumLastStageViewHPTPDFShaped __attribute__((swift_name("hpTPDFShaped"))) = 2
} __attribute__((enum_extensibility(open))) QuantapSpectrumLastStageView;

void quantap_spectrum_last_stage_view_presentation(
    int32_t code, char* _Nullable persist, int persistCap,
    char* _Nullable label, int labelCap, char* _Nullable help, int helpCap);
int32_t quantap_spectrum_last_stage_view_parse(const char* _Nullable raw);
int32_t quantap_spectrum_last_stage_view_resolve(int32_t mayShow, int32_t shaped);
int32_t quantap_spectrum_last_stage_view_shows_noise_shaping(int32_t code);

double quantap_spectrum_image_split_delta_db(double hold, double dsp, double clipDb);

QUANTAP_C_BRIDGE_END
