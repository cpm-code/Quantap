#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "SpectrumFFTInternal.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "SpectrumFFTInternalMeter.hpp"
#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpExecuteBridgeInternal.hpp"
#include "SpectrumPumpPublishBridgeInternal.hpp"

#include <cstring>

namespace SpectrumPumpExecute {

namespace {

void mapPushMode(const QuantapSpectrumPumpPushMode* in, AnalyserMode* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    // Leave stored fftSize alone when Swift passes 0 so set_push_mode cannot shrink an active rate plan.
    if (in->fftSize > 0) {
        out->fftSize = in->fftSize;
    }
    out->window = in->window;
    out->hold = in->hold;
    out->channel = in->channel;
    out->otherChannel = in->otherChannel;
    out->underlayOther = in->underlayOther;
    out->average = in->average;
    out->averageInfinite = in->averageInfinite;
    out->averageAlpha = in->averageAlpha;
    out->smooth = in->smooth;
    out->slopeDbPerOctave = in->slopeDbPerOctave;
    out->floorDb = std::isfinite(in->floorDb) ? in->floorDb : -120.0;
    out->secondary = in->secondary;
    out->peakHoldSeconds = in->peakHoldSeconds;
    out->rmsTauSeconds = in->rmsTauSeconds;
    out->usesLUFS = in->usesLUFS;
    out->meteringIsLUFSSL = in->meteringIsLUFSSL;
    out->rmsBiasDb = in->rmsBiasDb;
    out->lufsOffsetDb = in->lufsOffsetDb;
}

} // namespace

SpectrumPumpExecuteState* executeAt(QuantapSpectrumPumpContext* ctx) noexcept {
    if (ctx == nullptr) {
        return nullptr;
    }
    if (!ctx->execute) {
        ctx->execute = std::make_unique<SpectrumPumpExecuteState>();
        ctx->execute->recordingFloor.windowSeconds =
            RecordingFloorAverage::kDefaultWindowSeconds;
        ctx->execute->recordingFloor.ring.resize(RecordingFloorAverage::kInitialCapacity);
    }
    return ctx->execute.get();
}

SpectrumPumpTrioState* trioAt(QuantapSpectrumPumpContext* ctx, int slot) noexcept {
    if (ctx == nullptr || slot < 0 || slot >= kTrioCount) {
        return nullptr;
    }
    return &ctx->trios[slot];
}

SpectrumPumpGatherState* gatherAt(QuantapSpectrumPumpContext* ctx) noexcept {
    if (ctx == nullptr) {
        return nullptr;
    }
    if (!ctx->gather) {
        ctx->gather = std::make_unique<SpectrumPumpGatherState>();
        for (int i = 0; i < quantapSpectrumGatherScratchCount; ++i) {
            ctx->gather->scratch[i].assign(
                static_cast<size_t>(quantapSpectrumGatherMaxScratchFloats), 0.f);
        }
    }
    return ctx->gather.get();
}

void initContext(QuantapSpectrumPumpContext* ctx) noexcept {
    if (ctx == nullptr) {
        return;
    }
    const size_t maxBins = static_cast<size_t>(quantapSpectrumMaxBins);
    for (int i = 0; i < quantapSpectrumLaneCount; ++i) {
        ctx->lanes[i].db.reserve(maxBins);
    }
    ctx->shapedRaw.db.reserve(maxBins);
    ctx->shapedPipeLive.db.reserve(maxBins);
    ctx->dspForDelta.db.reserve(maxBins);
    ctx->compare.db.reserve(maxBins);
    ctx->rawComb.reserve(maxBins);
    for (int i = 0; i < kTrioCount; ++i) {
        SpectrumPumpTrioState& state = ctx->trios[i];
        quantap_spectrum_trio_create(&state.trio);
        state.sampleRate = kPCMMinRate;
        state.hasFFT = 0;
        state.paintGridBits = 0;
    }
    executeAt(ctx);
}

void destroyTrios(QuantapSpectrumPumpContext* ctx) noexcept {
    if (ctx == nullptr) {
        return;
    }
    for (int i = 0; i < kTrioCount; ++i) {
        quantap_spectrum_trio_destroy(&ctx->trios[i].trio);
        ctx->trios[i] = SpectrumPumpTrioState{};
    }
}

void resetExecuteState(QuantapSpectrumPumpContext* ctx) noexcept {
    if (ctx == nullptr) {
        return;
    }
    ctx->hopSeq = 0;
    SpectrumPumpExecuteState* exec = executeAt(ctx);
    if (exec != nullptr) {
        exec->recordingFloor.reset();
    }
    for (int i = 0; i < kTrioCount; ++i) {
        SpectrumPumpTrioState& state = ctx->trios[i];
        if (state.trio.hop != nullptr) {
            quantap_spectrum_meter_kernel_reset(state.trio.meters);
            quantap_spectrum_hop_state_reset_secondary(
                state.trio.hop, static_cast<float>(kFloorDb));
            quantap_spectrum_hop_state_clear_averages(state.trio.hop);
            quantap_spectrum_hop_state_clear_fifo(state.trio.hop);
            quantap_spectrum_hop_state_reset_paint(state.trio.hop, static_cast<float>(kFloorDb));
        }
        state.hasFFT = 0;
        state.paintGridBits = 0;
    }
}

void applyAnalyserMode(
    SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    int prevFFTSize,
    int prevWindow,
    int prevAverageKind) noexcept {
    if (state == nullptr || mode == nullptr) {
        return;
    }
    const int fftN = mode->fftSize;
    const int initialized =
        state->trio.hop != nullptr && quantap_spectrum_hop_state_bin_count(state->trio.hop) > 0;
    if (initialized) {
        if (fftN != prevFFTSize) {
            quantap_spectrum_hop_state_rebuild(state->trio.hop, fftN, static_cast<float>(mode->floorDb));
            quantap_spectrum_fft_kernel_set_size(
                state->trio.fft,
                fftN,
                static_cast<QuantapSpectrumFFTWindow>(mode->window));
            state->hasFFT = 0;
        } else if (mode->window != prevWindow && state->trio.fft != nullptr) {
            quantap_spectrum_fft_kernel_set_size(
                state->trio.fft,
                fftN,
                static_cast<QuantapSpectrumFFTWindow>(mode->window));
        }
    }
    const int nextAvg = mode->averageInfinite != 0 ? 2 : (mode->average != 0 ? 1 : 0);
    if (nextAvg != prevAverageKind && state->trio.hop != nullptr) {
        quantap_spectrum_hop_state_clear_averages(state->trio.hop);
    }
}

int pushHop(
    SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    const float* interleaved,
    int frames,
    double sampleRate,
    double now,
    int work,
    int meterFrames,
    int gridBits,
    int fftSizeOverride) noexcept {
    if (state == nullptr || mode == nullptr || interleaved == nullptr || frames <= 0) {
        return state != nullptr && state->hasFFT != 0;
    }
    double fs = sampleRate;
    if (!pcmRateLive(fs)) {
        fs = quantap_pcm_min_rate();
    }
    const int rateChanged = quantap_hal_rate_matches(fs, state->sampleRate) == 0;
    if (rateChanged) {
        state->sampleRate = fs;
    }
    const int fftN = fftSizeOverride > 0 ? fftSizeOverride : mode->fftSize;
    const int binCount = quantap_spectrum_hop_state_bin_count(state->trio.hop);
    const int wantBins = fftN / 2 + 1;
    if (binCount != wantBins && state->trio.hop != nullptr) {
        quantap_spectrum_hop_state_rebuild(state->trio.hop, fftN, static_cast<float>(mode->floorDb));
        quantap_spectrum_fft_kernel_set_size(
            state->trio.fft, fftN, static_cast<QuantapSpectrumFFTWindow>(mode->window));
        state->hasFFT = 0;
    }
    QuantapSpectrumPushRequest request{};
    request.fft = state->trio.fft;
    request.meters = state->trio.meters;
    request.hop = state->trio.hop;
    request.interleaved = interleaved;
    request.frames = frames;
    request.sampleRate = fs;
    request.now = now;
    request.rateChanged = rateChanged;
    request.runMeters = work == quantapSpectrumGatherPushMetersAndFFT ? 1 : 0;
    // Gather copies trailing ring snapshots: run FFT only once a full window is present.
    request.runFFT = frames >= fftN ? 1 : 0;
    request.hold = mode->hold;
    request.meterFrames = meterFrames;
    request.gridBits = gridBits;
    request.rmsTauSeconds = mode->rmsTauSeconds;
    request.fftN = fftN;
    request.channel = mode->channel;
    request.otherChannel = mode->otherChannel;
    request.underlayOther = mode->underlayOther;
    request.average = mode->average;
    request.averageInfinite = mode->averageInfinite;
    request.averageAlpha = mode->averageAlpha;
    request.smooth = mode->smooth;
    request.slopeDbPerOctave = mode->slopeDbPerOctave;
    request.floorDb = mode->floorDb;
    request.secondary = mode->secondary;
    request.peakHoldSeconds = mode->peakHoldSeconds;
    const int produced = quantap_spectrum_push(&request);
    if (produced == 0) {
        return state->hasFFT;
    }
    state->paintGridBits = (gridBits == 16 || gridBits == 24) ? gridBits : 0;
    state->hasFFT = 1;
    return 1;
}

int pushPassbandFromPipeHop(
    SpectrumPumpTrioState* band,
    SpectrumPumpTrioState* pipe,
    const AnalyserMode* mode,
    double passRate,
    int passFFT,
    double now,
    int gridBits) noexcept {
    if (band == nullptr || pipe == nullptr || mode == nullptr || passFFT <= 1 ||
        pipe->trio.hop == nullptr || band->trio.hop == nullptr) {
        return band != nullptr && band->hasFFT != 0;
    }
    double fs = pcmRateLive(passRate) ? passRate : quantap_pcm_min_rate();
    if (quantap_hal_rate_matches(fs, band->sampleRate) == 0) {
        band->sampleRate = fs;
    }
    const int binCount = quantap_spectrum_hop_state_bin_count(band->trio.hop);
    if (binCount != passFFT / 2 + 1) {
        quantap_spectrum_hop_state_rebuild(band->trio.hop, passFFT, static_cast<float>(mode->floorDb));
        quantap_spectrum_fft_kernel_set_size(
            band->trio.fft, passFFT, static_cast<QuantapSpectrumFFTWindow>(mode->window));
        band->hasFFT = 0;
    }
    QuantapSpectrumPushRequest req{};
    req.fft = band->trio.fft;
    req.hop = band->trio.hop;
    req.sampleRate = fs;
    req.now = now;
    req.runFFT = 1;
    req.hold = mode->hold;
    req.gridBits = gridBits;
    req.fftN = passFFT;
    req.underlayOther = mode->underlayOther;
    req.smooth = mode->smooth;
    req.slopeDbPerOctave = mode->slopeDbPerOctave;
    req.floorDb = mode->floorDb;
    req.secondary = mode->secondary;
    req.peakHoldSeconds = mode->peakHoldSeconds;
    if (quantap_spectrum_paint_passband_from_pipe(&req, pipe->trio.hop) == 0) {
        return band->hasFFT;
    }
    band->paintGridBits = (gridBits == 16 || gridBits == 24) ? gridBits : 0;
    band->hasFFT = 1;
    return 1;
}

void fillPumpAnalyserIn(
    const SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    int secondaryNone,
    QuantapSpectrumPumpAnalyserIn* out) noexcept {
    if (out == nullptr) {
        return;
    }
    out->hop = state != nullptr ? state->trio.hop : nullptr;
    out->hasFFT = state != nullptr && state->hasFFT != 0 ? 1 : 0;
    out->sampleRate = state != nullptr ? state->sampleRate : 0;
    // Report the size the hop ran (rate plan), not the stored mode size.
    const int bins = state != nullptr ? quantap_spectrum_hop_state_bin_count(state->trio.hop) : 0;
    out->fftSize = bins > 1 ? (bins - 1) * 2 : (mode != nullptr ? mode->fftSize : 0);
    out->secondaryNone = secondaryNone;
}

} // namespace SpectrumPumpExecute

extern "C" {

void quantap_spectrum_pump_context_set_push_mode(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpPushMode* tapMode,
    const QuantapSpectrumPumpPushMode* overlayMode) {
    if (ctx == nullptr) {
        return;
    }
    SpectrumPumpExecuteState* exec = SpectrumPumpExecute::executeAt(ctx);
    if (exec == nullptr) {
        return;
    }
    const int prevTapFFT = exec->tapMode.fftSize;
    const int prevTapWindow = exec->tapMode.window;
    const int prevTapAvg = exec->tapMode.averageInfinite != 0 ? 2 : (exec->tapMode.average != 0 ? 1 : 0);
    const int prevOverlayFFT = exec->overlayMode.fftSize;
    const int prevOverlayWindow = exec->overlayMode.window;
    const int prevOverlayAvg = exec->overlayMode.averageInfinite != 0 ? 2 : (exec->overlayMode.average != 0 ? 1 : 0);

    SpectrumPumpExecute::mapPushMode(tapMode, &exec->tapMode);
    SpectrumPumpExecute::mapPushMode(overlayMode, &exec->overlayMode);
    exec->tapModeValid = tapMode != nullptr ? 1 : 0;

    SpectrumPumpExecute::applyAnalyserMode(
        SpectrumPumpExecute::trioAt(ctx, SpectrumPumpExecute::kTrioTap),
        &exec->tapMode, prevTapFFT, prevTapWindow, prevTapAvg);
    for (int slot = SpectrumPumpExecute::kTrioDSP; slot < SpectrumPumpExecute::kTrioCount; ++slot) {
        SpectrumPumpExecute::applyAnalyserMode(
            SpectrumPumpExecute::trioAt(ctx, slot),
            &exec->overlayMode, prevOverlayFFT, prevOverlayWindow, prevOverlayAvg);
    }
}

void quantap_spectrum_pump_context_set_publish_chrome(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpPublishChrome* chrome) {
    SpectrumPumpExecuteState* exec = SpectrumPumpExecute::executeAt(ctx);
    if (exec == nullptr || chrome == nullptr) {
        return;
    }
    exec->chrome.holdMode = chrome->holdMode;
    exec->chrome.deltaA = chrome->deltaA;
    exec->chrome.deltaB = chrome->deltaB;
    exec->chrome.underlayOther = chrome->underlayOther;
    exec->chrome.secondaryNone = chrome->secondaryNone;
}

void quantap_spectrum_pump_context_execute_reset(QuantapSpectrumPumpContext* ctx) {
    SpectrumPumpExecute::resetExecuteState(ctx);
}

} // extern "C"
