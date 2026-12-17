#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapSRCResultFrames = 0,
    quantapSRCResultDesigning = 1,
    quantapSRCResultUnsupported = 2
};

double quantap_src_stopband_db(void);
double quantap_src_passband_fraction(void);
int quantap_src_phases_per_lobe(void);
int quantap_src_min_phases(void);
int quantap_src_max_phases(void);
int quantap_src_max_half_width(void);
double quantap_src_min_rate(void);
int quantap_src_max_input_frames(void);
int quantap_src_max_output_frames(void);
double quantap_src_beta(void);

int quantap_src_supports(double inRate, double outRate);
int quantap_src_same_rate(double a, double b);
double quantap_src_lower_nyquist(double inRate, double outRate);
double quantap_src_cutoff(double inRate, double outRate);
double quantap_src_transition(double inRate, double outRate);
int quantap_src_half_width(double inRate, double outRate);
int quantap_src_phases(double cutoff);

void quantap_src_lagrange_weights(double u, double* _Nullable w0, double* _Nullable w1, double* _Nullable w2, double* _Nullable w3);

double quantap_src_bessel_i0(double x);
double quantap_src_kernel_continuous(double t, double cutoff, int halfWidth, double beta);

typedef struct QuantapSRCTable QuantapSRCTable;
QuantapSRCTable* _Nullable quantap_src_kernel_table_create(double inRate, double outRate);
void quantap_src_table_kernel_table_destroy(QuantapSRCTable* _Nullable table);
double quantap_src_table_kernel_in_rate(const QuantapSRCTable* _Nullable table);
double quantap_src_table_kernel_out_rate(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_half_width(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_taps(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_phases(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_rows(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_count(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_bytes(const QuantapSRCTable* _Nullable table);
double quantap_src_table_kernel_step(const QuantapSRCTable* _Nullable table);
double quantap_src_table_kernel_cutoff(const QuantapSRCTable* _Nullable table);
double quantap_src_table_kernel_beta(const QuantapSRCTable* _Nullable table);
int quantap_src_table_kernel_matches(const QuantapSRCTable* _Nullable table, double inRate, double outRate);
double quantap_src_table_kernel_entry(const QuantapSRCTable* _Nullable table, int phase, int tap);

/// Control-side IR resample using the live Kaiser table (allocates; never call on play path).
int quantap_ir_resample_lead(double inRate, double outRate);
int quantap_ir_resample(
    const double* _Nullable in,
    int inCount,
    double inRate,
    double outRate,
    double* _Nullable out,
    int outCount);

void quantap_ir_copy_float(const float* _Nullable src, double* _Nullable dst, int count);

typedef struct QuantapSRCStream QuantapSRCStream;
/// Table must outlive the stream.
QuantapSRCStream* _Nullable quantap_src_table_stream_create(QuantapSRCTable* _Nullable table);
void quantap_src_stream_destroy(QuantapSRCStream* _Nullable stream);
int quantap_src_stream_held(const QuantapSRCStream* _Nullable stream);
double quantap_src_stream_position(const QuantapSRCStream* _Nullable stream);
int quantap_src_stream_capacity(const QuantapSRCStream* _Nullable stream);
int quantap_src_stream_produced(const QuantapSRCStream* _Nullable stream);
int quantap_src_stream_skipped(const QuantapSRCStream* _Nullable stream);
int quantap_src_stream_process(
    QuantapSRCStream* _Nullable stream,
    const float* _Nullable interleaved,
    int frames,
    double* _Nullable out,
    int maxOut);

typedef struct QuantapSRC QuantapSRC;
QuantapSRC* _Nullable quantap_src_converter_create(void);
void quantap_src_converter_destroy(QuantapSRC* _Nullable converter);
void quantap_src_converter_reset(QuantapSRC* _Nullable converter);
void quantap_src_converter_prepare(QuantapSRC* _Nullable converter, double inRate, double outRate);
void quantap_src_converter_wait(QuantapSRC* _Nullable converter);
int quantap_src_converter_resample(
    QuantapSRC* _Nullable converter,
    const float* _Nullable interleaved,
    int inFrames,
    double inRate,
    double outRate,
    int32_t* _Nullable outFrames);
const double* _Nullable quantap_src_converter_output(const QuantapSRC* _Nullable converter);
int quantap_src_converter_design_waits(const QuantapSRC* _Nullable converter);
int quantap_src_converter_latency(const QuantapSRC* _Nullable converter);
int quantap_src_converter_has_current(const QuantapSRC* _Nullable converter);
int quantap_src_converter_current_matches(const QuantapSRC* _Nullable converter, double inRate, double outRate);

typedef struct QuantapSRCGrid {
    int bytes;
    double scale;
    double minValue;
    double maxValue;
} QuantapSRCGrid;

QuantapSRCGrid quantap_src_grid_of(int outBPS);
int32_t quantap_src_pack_word(double x, QuantapSRCGrid grid, double dither);
void quantap_src_pack_write(int32_t word, int bytes, uint8_t* _Nullable out);

typedef struct QuantapSRCPeaks {
    float peakL;
    float peakR;
} QuantapSRCPeaks;

typedef struct QuantapSRCHPTPDF {
    uint32_t state;
    double prevL;
    double prevR;
} QuantapSRCHPTPDF;

QuantapSRCPeaks quantap_src_pack(
    const double* _Nullable interleaved,
    int frames,
    int outBPS,
    QuantapSRCHPTPDF* _Nullable dither,
    uint8_t* _Nullable out);

QUANTAP_C_BRIDGE_END
