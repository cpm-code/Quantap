#pragma once

#include <stdint.h>
#include "DSPBlock.h"
#include "DSPQuantizer.h"
#include "DSPTruePeakLimiter.h"
#include "DSPParameterPresentationBridge.h"
#include "InterpolatorDSP.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapLivePipelineKernelSnap {
    int phase;        ///< DSPPhase bridgeCode
    int filterLength; ///< raw or clamped; compare clamps proposed
    int multiplier;
    int passband; ///< DSPPassband designCode
    int allowImaging;
    int prototype;   ///< DSPPrototype designCode
    int phaseMath;   ///< quantapDSPPhaseMath*
    int hybridSplit; ///< quantapDSPHybridSplit*
    int convolve;    ///< DSPConvolve bridgeCode
    int blockFrames;
} QuantapLivePipelineKernelSnap;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Clamps proposed filterLength via TapLength, multiplier/blockFrames via max(·,1).
int quantap_live_pipeline_matches_kernels(
    const QuantapLivePipelineKernelSnap* self,
    const QuantapLivePipelineKernelSnap* proposed);
int quantap_live_pipeline_adopt_tap_rate_skip(
    double currentRate, double proposedRate);
#endif

int quantap_live_pipeline_pack_hold_bits(int outputBits);

/// Clamps < floor or NaN to floor; +inf passes through.
double quantap_live_pipeline_budget_tap_rate(double tapHz);

double quantap_live_pipeline_block_budget_ns(double tapRate, int blockFrames);

/// Owns live block, interpolators, quantizer, and limiter (`tone` is not owned).
typedef struct QuantapDSPLiveGraph QuantapDSPLiveGraph;

typedef struct QuantapDSPLiveAssemble {
    QuantapRenderBuild build;             // cppcheck-suppress uninitMemberVarNoCtor
    QuantapDSPLiveGraph* _Nullable graph; // cppcheck-suppress uninitMemberVarNoCtor
    int ok;                               // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPLiveAssemble;

typedef struct QuantapDSPLiveAssembleRequest {
    int phase;                     // cppcheck-suppress uninitMemberVarNoCtor
    int passband;                  // cppcheck-suppress uninitMemberVarNoCtor
    int allowImaging;              // cppcheck-suppress uninitMemberVarNoCtor
    int prototype;                 // cppcheck-suppress uninitMemberVarNoCtor
    int phaseMath;                 // cppcheck-suppress uninitMemberVarNoCtor
    int convolve;                  // cppcheck-suppress uninitMemberVarNoCtor
    int hpssSplit;                 // cppcheck-suppress uninitMemberVarNoCtor
    int taps;                      // cppcheck-suppress uninitMemberVarNoCtor
    double sampleRate;             // cppcheck-suppress uninitMemberVarNoCtor
    int frames;                    // cppcheck-suppress uninitMemberVarNoCtor
    int multiplier;                // cppcheck-suppress uninitMemberVarNoCtor
    int outFrames;                 // cppcheck-suppress uninitMemberVarNoCtor
    int ditherMode;                // cppcheck-suppress uninitMemberVarNoCtor
    int truePeakLimit;             // cppcheck-suppress uninitMemberVarNoCtor
    double limitCeilingDb;         // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t quantizerSeed;        // cppcheck-suppress uninitMemberVarNoCtor
    QuantapToneEQ* _Nullable tone; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPLiveAssembleRequest;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_live_assemble(
    const QuantapDSPLiveAssembleRequest* _Nullable request,
    QuantapDSPLiveAssemble* _Nullable out);
#endif

/// Build live graph from kernel snap; `tone` is not owned.
int quantap_dsp_live_open(
    const QuantapLivePipelineKernelSnap* _Nullable snap,
    QuantapToneEQ* _Nullable tone,
    double sampleRate,
    int ditherMode,
    int truePeak,
    double limitCeilingDb,
    uint32_t quantizerSeed,
    QuantapDSPLiveGraph* _Nullable* _Nonnull outGraph);

QuantapDSPBlock* _Nullable quantap_dsp_live_graph_block(
    const QuantapDSPLiveGraph* _Nullable graph);

void quantap_dsp_live_graph_reset(QuantapDSPLiveGraph* _Nullable graph);
void quantap_dsp_live_graph_destroy(QuantapDSPLiveGraph* _Nullable graph);
void quantap_dsp_live_graph_set_ceiling(QuantapDSPLiveGraph* _Nullable graph, double db);
void quantap_dsp_live_graph_set_dither(QuantapDSPLiveGraph* _Nullable graph, int ditherMode);
void quantap_dsp_live_graph_set_bits(QuantapDSPLiveGraph* _Nullable graph, int outputBits);
void quantap_dsp_live_graph_set_solo(QuantapDSPLiveGraph* _Nullable graph, int solo);
float quantap_dsp_live_graph_render(
    QuantapDSPLiveGraph* _Nullable graph,
    const double* _Nonnull inL,
    const double* _Nonnull inR,
    double* _Nonnull outL,
    double* _Nonnull outR,
    int solo);
int quantap_dsp_live_graph_look_ahead_tap_frames(const QuantapDSPLiveGraph* _Nullable graph);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_live_graph_peak_index(const QuantapDSPLiveGraph* _Nullable graph);
#endif
float quantap_dsp_live_graph_limiter_last_gain(const QuantapDSPLiveGraph* _Nullable graph);

typedef struct QuantapDSPLiveProcessResult {
    float peakL;                  // cppcheck-suppress uninitMemberVarNoCtor
    float peakR;                  // cppcheck-suppress uninitMemberVarNoCtor
    float deltaPeak;              // cppcheck-suppress uninitMemberVarNoCtor
    const double* _Nullable outL; // cppcheck-suppress uninitMemberVarNoCtor
    const double* _Nullable outR; // cppcheck-suppress uninitMemberVarNoCtor
    QuantapDSPNanos nanos;        // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPLiveProcessResult;

void quantap_dsp_live_graph_process_words(
    QuantapDSPLiveGraph* _Nullable graph,
    const int32_t* _Nonnull src,
    uint8_t* _Nonnull packed,
    float* _Nullable toneTap,
    int toneABBypass,
    int outputBits,
    int solo,
    QuantapDSPLiveProcessResult* _Nullable result);

int quantap_dsp_live_graph_matches(
    const QuantapDSPLiveGraph* _Nullable graph,
    const QuantapLivePipelineKernelSnap* _Nullable proposed);

typedef struct QuantapDSPLiveGraphInfo {
    QuantapLivePipelineKernelSnap snap;
    double sampleRate;     // cppcheck-suppress uninitMemberVarNoCtor
    double limitCeilingDb; // cppcheck-suppress uninitMemberVarNoCtor
    int truePeak;          // cppcheck-suppress uninitMemberVarNoCtor
    int ditherMode;        // cppcheck-suppress uninitMemberVarNoCtor
    int outputBits;        // cppcheck-suppress uninitMemberVarNoCtor
    int solo;              // cppcheck-suppress uninitMemberVarNoCtor
    float deltaPeak;       // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDSPLiveGraphInfo;

void quantap_dsp_live_graph_read(
    const QuantapDSPLiveGraph* _Nullable graph,
    QuantapDSPLiveGraphInfo* _Nullable out);

/// Stamp Source Hz without retuning limiter.
void quantap_dsp_live_graph_note_sample_rate(
    QuantapDSPLiveGraph* _Nullable graph, double sampleRate);

void quantap_dsp_live_graph_process(
    QuantapDSPLiveGraph* _Nullable graph,
    const float* _Nonnull src,
    uint8_t* _Nonnull packed,
    float* _Nullable toneTap,
    int grid,
    int toneABBypass,
    int outputBits,
    int solo,
    QuantapDSPLiveProcessResult* _Nullable result);

QUANTAP_C_BRIDGE_END
