#include "LivePipelineBridgeInternal.hpp"
#include "DSPBlockXInternal.h"
#include <memory>
#include "LivePipelineBridge.h"
#include "AudioDeadlinePolicy.h"
#include "DSPKernelBridge.h"
#include "DSPPolicyBridge.h"
#include "MixPlaybackBridge.h"
#include "QuantapPCMWord.hpp"
#include "UpsamplerDSP.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>

namespace quantap {
namespace livepipeline {

void prepareGraphProcess(QuantapDSPLiveGraph* graph, int outputBits, int solo) {
    int bits = outputBits;
    if (bits > 0) {
        graph->outputBits.store(bits, std::memory_order_release);
    } else {
        bits = graph->outputBits.load(std::memory_order_acquire);
    }
    int soloFlag = solo >= 0 ? (solo != 0 ? 1 : 0) : -1;
    if (soloFlag >= 0) {
        graph->solo.store(soloFlag, std::memory_order_release);
    } else {
        soloFlag = graph->solo.load(std::memory_order_acquire);
    }
    quantap_dsp_block_set_bits(graph->block, bits);
    quantap_dsp_block_set_solo(graph->block, soloFlag);
}

void finishGraphProcess(QuantapDSPLiveGraph* graph, QuantapDSPLiveProcessResult* result) {
    result->deltaPeak = quantap_dsp_block_delta_peak(graph->block);
    result->outL = quantap_dsp_block_out_l(graph->block);
    result->outR = quantap_dsp_block_out_r(graph->block);
}

} // namespace livepipeline
} // namespace quantap

extern "C" {

QuantapDSPBlock* quantap_dsp_live_graph_block(const QuantapDSPLiveGraph* graph) {
    return graph == nullptr ? nullptr : graph->block;
}

void quantap_dsp_live_graph_reset(QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) return;
    if (graph->block != nullptr) {
        quantap_dsp_block_reset(graph->block);
    } else {
        quantap_interpolator_reset(graph->upL);
        quantap_interpolator_reset(graph->upR);
        quantap_dsp_true_peak_limiter_state_reset(graph->limiter);
    }
}

void quantap_dsp_live_graph_destroy(QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) return;
    quantap_dsp_block_destroy(graph->block);
    quantap_interpolator_destroy(graph->upL);
    quantap_interpolator_destroy(graph->upR);
    quantap_dsp_quantizer_state_destroy(graph->quantizer);
    quantap_dsp_true_peak_limiter_state_destroy(graph->limiter);
    auto owned = std::unique_ptr<QuantapDSPLiveGraph>(graph);
}

void quantap_dsp_live_graph_note_sample_rate(QuantapDSPLiveGraph* graph, double sampleRate) {
    if (graph == nullptr) return;
    graph->sampleRate.store(sampleRate < 1.0 ? 1.0 : sampleRate, std::memory_order_release);
}

void quantap_dsp_live_graph_set_ceiling(QuantapDSPLiveGraph* graph, double db) {
    if (graph == nullptr) return;
    graph->limitCeilingDb.store(db, std::memory_order_release);
    quantap_dsp_true_peak_limiter_state_set_ceiling_db(graph->limiter, db);
}

void quantap_dsp_live_graph_set_dither(QuantapDSPLiveGraph* graph, int ditherMode) {
    if (graph == nullptr) return;
    graph->ditherMode.store(ditherMode, std::memory_order_release);
    quantap_dsp_quantizer_state_set_dither(graph->quantizer, ditherMode);
}

void quantap_dsp_live_graph_set_bits(QuantapDSPLiveGraph* graph, int outputBits) {
    if (graph == nullptr) return;
    const int bits = outputBits > 0 ? outputBits : 24;
    graph->outputBits.store(bits, std::memory_order_release);
    quantap_dsp_block_set_bits(graph->block, bits);
}

void quantap_dsp_live_graph_set_solo(QuantapDSPLiveGraph* graph, int solo) {
    if (graph == nullptr) return;
    const int flag = solo != 0 ? 1 : 0;
    graph->solo.store(flag, std::memory_order_release);
    quantap_dsp_block_set_solo(graph->block, flag);
}

int quantap_dsp_live_graph_matches(
    const QuantapDSPLiveGraph* graph, const QuantapLivePipelineKernelSnap* proposed) {
    if (graph == nullptr) return 0;
    return quantap_live_pipeline_matches_kernels(&graph->snap, proposed);
}

void quantap_dsp_live_graph_read(const QuantapDSPLiveGraph* graph, QuantapDSPLiveGraphInfo* out) {
    if (out == nullptr) return;
    *out = QuantapDSPLiveGraphInfo{};
    if (graph == nullptr) return;
    out->snap = graph->snap;
    out->sampleRate = graph->sampleRate.load(std::memory_order_acquire);
    out->limitCeilingDb = graph->limitCeilingDb.load(std::memory_order_acquire);
    out->truePeak = graph->truePeak;
    out->ditherMode = graph->ditherMode.load(std::memory_order_acquire);
    out->outputBits = graph->outputBits.load(std::memory_order_acquire);
    out->solo = graph->solo.load(std::memory_order_acquire);
    out->deltaPeak = quantap_dsp_block_delta_peak(graph->block);
}

float quantap_dsp_live_graph_render(
    QuantapDSPLiveGraph* graph,
    const double* inL,
    const double* inR,
    double* outL,
    double* outR,
    int solo) {
    if (graph == nullptr) return 0;
    int soloFlag = solo >= 0 ? (solo != 0 ? 1 : 0) : -1;
    if (soloFlag >= 0) {
        graph->solo.store(soloFlag, std::memory_order_release);
    } else {
        soloFlag = graph->solo.load(std::memory_order_acquire);
    }
    return quantap_dsp_block_render(graph->block, inL, inR, outL, outR, soloFlag);
}

int quantap_dsp_live_graph_look_ahead_tap_frames(const QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) return 0;
    return quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(graph->limiter);
}

int quantap_dsp_live_graph_peak_index(const QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) return 0;
    return graph->peakIndex;
}

float quantap_dsp_live_graph_limiter_last_gain(const QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) return 1;
    return quantap_dsp_true_peak_limiter_state_last_gain(graph->limiter);
}

void quantap_dsp_live_graph_process_words(
    QuantapDSPLiveGraph* graph,
    const int32_t* src,
    uint8_t* packed,
    float* toneTap,
    int toneABBypass,
    int outputBits,
    int solo,
    QuantapDSPLiveProcessResult* result) {
    if (result == nullptr) return;
    *result = QuantapDSPLiveProcessResult{};
    if (graph == nullptr) return;
    quantap::livepipeline::prepareGraphProcess(graph, outputBits, solo);
    quantap_dsp_block_process_words(
        graph->block, src, packed, toneTap, toneABBypass, &result->nanos, &result->peakL, &result->peakR);
    quantap::livepipeline::finishGraphProcess(graph, result);
}

void quantap_dsp_live_graph_process(
    QuantapDSPLiveGraph* graph,
    const float* src,
    uint8_t* packed,
    float* toneTap,
    int grid,
    int toneABBypass,
    int outputBits,
    int solo,
    QuantapDSPLiveProcessResult* result) {
    if (result == nullptr) return;
    *result = QuantapDSPLiveProcessResult{};
    if (graph == nullptr) return;
    quantap::livepipeline::prepareGraphProcess(graph, outputBits, solo);
    quantap_dsp_block_process(
        graph->block, src, packed, toneTap, grid, toneABBypass, &result->nanos, &result->peakL, &result->peakR);
    quantap::livepipeline::finishGraphProcess(graph, result);
}

} // extern "C"

namespace quantap {
namespace livepipeline {

int clampMultiplier(int multiplier) { return multiplier < 1 ? 1 : multiplier; }

int clampBlockFrames(int blockFrames) { return blockFrames < 1 ? 1 : blockFrames; }

int computeKernelPeakIndex(const QuantapLivePipelineKernelSnap& snap) {
    constexpr int kProtoLen = 255;
    const int n = std::max(snap.filterLength, 1);
    const int L = clampMultiplier(snap.multiplier);
    const int visualPhase =
        quantap_dsp_applies_bandwidth_mix(snap.convolve, snap.phase, L) != 0
            ? quantapDSPPhaseMinimum
            : snap.phase;
    double proto[kProtoLen]{};
    int protoMin = 0;
    if (quantap_dsp_kernel_fill(
            proto, kProtoLen, L, quantapDSPPhaseMinimum, snap.passband, snap.allowImaging, snap.prototype, 0) == kProtoLen) {
        protoMin = static_cast<int>(quantap_dsp_peak_index(proto, kProtoLen));
    }
    int protoScaled = 0;
    if (visualPhase == quantapDSPPhaseIntermediate || visualPhase == quantapDSPPhasePassbandLinear) {
        std::fill(proto, proto + kProtoLen, 0.0);
        if (quantap_dsp_kernel_fill(
                proto, kProtoLen, L, visualPhase, snap.passband, snap.allowImaging, snap.prototype, snap.phaseMath) == kProtoLen) {
            protoScaled = static_cast<int>(quantap_dsp_peak_index(proto, kProtoLen));
        }
    }
    return quantap_dsp_delay_visual_peak_index(
        n, L, snap.phase, snap.convolve, protoMin, protoScaled);
}

void destroyAssembleAttempt(
    QuantapDSPBlock* block,
    QuantapInterpolator* upL,
    QuantapInterpolator* upR,
    QuantapDSPQuantizerState* quantizer,
    QuantapDSPTruePeakLimiterState* limiter) {
    quantap_dsp_block_destroy(block);
    quantap_interpolator_destroy(upL);
    quantap_interpolator_destroy(upR);
    quantap_dsp_quantizer_state_destroy(quantizer);
    quantap_dsp_true_peak_limiter_state_destroy(limiter);
}

} // namespace livepipeline
} // namespace quantap

extern "C" {

int quantap_live_pipeline_matches_kernels(
    const QuantapLivePipelineKernelSnap* self,
    const QuantapLivePipelineKernelSnap* proposed) {
    if (self == nullptr || proposed == nullptr) return 0;
    if (self->phase != proposed->phase) return 0;
    if (self->filterLength != quantap_dsp_sinc_tap_length_clamp(proposed->filterLength)) {
        return 0;
    }
    if (self->multiplier != quantap::livepipeline::clampMultiplier(proposed->multiplier)) return 0;
    if (self->passband != proposed->passband) return 0;
    if ((self->allowImaging != 0) != (proposed->allowImaging != 0)) return 0;
    if (self->prototype != proposed->prototype) return 0;
    if (self->phaseMath != proposed->phaseMath) return 0;
    if (self->hybridSplit != proposed->hybridSplit) return 0;
    if (self->convolve != proposed->convolve) return 0;
    if (self->blockFrames != quantap::livepipeline::clampBlockFrames(proposed->blockFrames)) return 0;
    return 1;
}

int quantap_live_pipeline_adopt_tap_rate_skip(
    double currentRate, double proposedRate) {
    const double sr = proposedRate < 1.0 ? 1.0 : proposedRate;
    return quantap_hal_rate_matches(sr, currentRate);
}

int quantap_live_pipeline_pack_hold_bits(int outputBits) {
    return outputBits >= 32 ? 32 : 24;
}

double quantap_live_pipeline_budget_tap_rate(double tapHz) {
    const double floorHz = quantap_pcm_min_rate();
    // `>= minRate ? tapHz : fallbackRate`, where the fallback equals minRate.
    return tapHz >= floorHz ? tapHz : floorHz;
}

double quantap_live_pipeline_block_budget_ns(double tapRate, int blockFrames) {
    const double frames = blockFrames < 1 ? 1.0 : static_cast<double>(blockFrames);
    const double rate = std::max(tapRate, quantap_pcm_min_rate());
    return frames / rate * 1'000'000'000.0;
}

void quantap_dsp_live_assemble(
    const QuantapDSPLiveAssembleRequest* request,
    QuantapDSPLiveAssemble* out) {
    if (out == nullptr) return;
    *out = QuantapDSPLiveAssemble{};
    if (request == nullptr) return;
    QuantapDSPQuantizerState* quantizer = quantap_dsp_quantizer_create(request->quantizerSeed);
    QuantapDSPTruePeakLimiterState* limiter = quantap_dsp_true_peak_limiter_create();
    const int imaging = request->allowImaging != 0 ? 1 : 0;
    const int split = request->hpssSplit != 0 ? 1 : 0;
    const int limit = request->truePeakLimit != 0 ? 1 : 0;
    QuantapDSPRenderMode renderMode{};
    quantap_dsp_render_mode(request->phase, request->convolve, request->multiplier, &renderMode);
    QuantapRenderBuild build{};
    build.filterLength = request->taps;
    build.passbandCode = request->passband;
    build.allowImaging = imaging;
    build.prototype = request->prototype;
    build.hpssSplit = split;
    build.mode = renderMode.mode;
    build.phaseTransient = renderMode.phaseTransient;
    build.spectralMix = renderMode.spectralMix;
    QuantapInterpolator* upL = nullptr;
    QuantapInterpolator* upR = nullptr;
    if (renderMode.mode == 0 && request->multiplier > 1) {
        quantap_dsp_kernel_warm(
            request->taps, request->multiplier, request->phase, request->passband, imaging, request->prototype, request->phaseMath);
        upL = quantap_interpolator_create(request->taps, request->frames, request->multiplier);
        upR = quantap_interpolator_create(request->taps, request->frames, request->multiplier);
        if (upL == nullptr || upR == nullptr) {
            quantap::livepipeline::destroyAssembleAttempt(nullptr, upL, upR, quantizer, limiter);
            return;
        }
        if (quantap_interpolator_load_designed(
                upL, request->taps, request->multiplier, request->phase, request->passband, imaging, request->prototype, request->phaseMath) == 0) {
            quantap::livepipeline::destroyAssembleAttempt(nullptr, upL, upR, quantizer, limiter);
            return;
        }
        if (quantap_interpolator_adopt_primary(upR, upL) == 0 &&
            quantap_interpolator_load_designed(
                upR, request->taps, request->multiplier, request->phase, request->passband, imaging, request->prototype, request->phaseMath) == 0) {
            quantap::livepipeline::destroyAssembleAttempt(nullptr, upL, upR, quantizer, limiter);
            return;
        }
    }
    quantap_dsp_quantizer_state_set_dither(quantizer, request->ditherMode);
    quantap_dsp_true_peak_limiter_state_prepare(
        limiter, request->sampleRate * static_cast<double>(request->multiplier), request->outFrames, request->multiplier);
    quantap_dsp_true_peak_limiter_state_set_ceiling_db(limiter, request->limitCeilingDb);
    quantap_dsp_true_peak_limiter_state_set_enabled(limiter, limit);
    QuantapDSPBlock* block = quantap_dsp_block_create(
        request->frames, request->multiplier, request->sampleRate, 24, limit,
        request->limitCeilingDb, request->ditherMode, upL, upR, quantizer, limiter, request->tone, &build);
    if (block == nullptr) {
        quantap::livepipeline::destroyAssembleAttempt(nullptr, upL, upR, quantizer, limiter);
        return;
    }
    auto graphOwned = std::unique_ptr<QuantapDSPLiveGraph>(new (std::nothrow) QuantapDSPLiveGraph());
    QuantapDSPLiveGraph* graph = graphOwned.get();
    if (graph == nullptr) {
        quantap::livepipeline::destroyAssembleAttempt(block, upL, upR, quantizer, limiter);
        return;
    }
    graph->block = block;
    graph->upL = upL;
    graph->upR = upR;
    graph->quantizer = quantizer;
    graph->limiter = limiter;
    graph->tone = request->tone;
    graph->snap = {request->phase, request->taps, request->multiplier, request->passband,
                   imaging, request->prototype, request->phaseMath, split, request->convolve, request->frames};
    graph->sampleRate.store(request->sampleRate, std::memory_order_relaxed);
    graph->limitCeilingDb.store(request->limitCeilingDb, std::memory_order_relaxed);
    graph->truePeak = limit;
    graph->ditherMode.store(request->ditherMode, std::memory_order_relaxed);
    graph->peakIndex = quantap::livepipeline::computeKernelPeakIndex(graph->snap);
    out->build = build;
    out->graph = graphOwned.release();
    out->ok = 1;
}

#if QUANTAP_TEST_HOOKS
int gDSPLiveOpenFails = 0;

extern "C" void quantap_dsp_live_open_test_set_fails(int on) {
    gDSPLiveOpenFails = on != 0 ? 1 : 0;
}
#endif

int quantap_dsp_live_open(
    const QuantapLivePipelineKernelSnap* snap,
    QuantapToneEQ* tone,
    double sampleRate,
    int ditherMode,
    int truePeak,
    double limitCeilingDb,
    uint32_t quantizerSeed,
    QuantapDSPLiveGraph** outGraph) {
    if (outGraph == nullptr) return 0;
    *outGraph = nullptr;
#if QUANTAP_TEST_HOOKS
    if (gDSPLiveOpenFails != 0) return 0;
#endif
    if (snap == nullptr || tone == nullptr) return 0;
    const int frames = quantap::livepipeline::clampBlockFrames(snap->blockFrames);
    const int multiplier = quantap::livepipeline::clampMultiplier(snap->multiplier);
    QuantapDSPLiveAssembleRequest request{};
    request.phase = snap->phase;
    request.passband = snap->passband;
    request.allowImaging = snap->allowImaging != 0 ? 1 : 0;
    request.prototype = snap->prototype;
    request.phaseMath = snap->phaseMath;
    request.convolve = snap->convolve;
    request.hpssSplit = snap->hybridSplit != 0 ? 1 : 0;
    request.taps = snap->filterLength;
    request.sampleRate = sampleRate;
    request.frames = frames;
    request.multiplier = multiplier;
    const int64_t outFrames64 = static_cast<int64_t>(frames) * static_cast<int64_t>(multiplier);
    if (outFrames64 <= 0 || outFrames64 > quantap::pcm::kInt32Max) return 0;
    request.outFrames = static_cast<int>(outFrames64);
    request.ditherMode = ditherMode;
    request.truePeakLimit = truePeak != 0 ? 1 : 0;
    request.limitCeilingDb = limitCeilingDb;
    request.quantizerSeed = quantizerSeed;
    request.tone = tone;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&request, &assembled);
    if (assembled.ok == 0 || assembled.graph == nullptr) return 0;
    *outGraph = assembled.graph;
    return 1;
}

} // extern "C"
