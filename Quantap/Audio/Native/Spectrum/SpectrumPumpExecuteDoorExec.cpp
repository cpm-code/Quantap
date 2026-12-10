#include "AnalyserUtilityGatherDoorInternal.hpp"
#include "SpectrumFFTInternalMeter.hpp"
#include "SpectrumPumpExecuteDoorInternal.hpp"
#include "SpectrumPolicyDoor.h"
#include <array>
#include <dispatch/dispatch.h>
#include "AudioDeadlineShared.h"
namespace SpectrumPumpExecute {
namespace {
SpectrumPumpTrioState* trioForJob(QuantapSpectrumPumpContext* ctx, int job) noexcept {
    const int slot = job >= 0 && job < static_cast<int>(std::size(kGatherJobTrioSlot))
                         ? kGatherJobTrioSlot[job]
                         : kTrioTap;
    return trioAt(ctx, slot);
}
float* scratchPtr(QuantapSpectrumPumpContext* ctx, int scratchID) noexcept {
    SpectrumPumpGatherState* gather = gatherAt(ctx);
    if (gather == nullptr || scratchID < 0 || scratchID >= quantapSpectrumGatherScratchCount) {
        return nullptr;
    }
    return gather->scratch[scratchID].data();
}
int executePipeWithPassband(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumGatherHop* hop,
    const AnalyserMode* overlayMode,
    double now,
    int pipeSlot,
    int bandSlot) noexcept {
    float* pcm = scratchPtr(ctx, hop->scratchID);
    SpectrumPumpTrioState* pipe = trioAt(ctx, pipeSlot);
    SpectrumPumpTrioState* band = trioAt(ctx, bandSlot);
    const int L = hop->passbandStride;
    const double passRate = hop->passbandRate;
    if (L <= 1 || !pcmRateLive(passRate) || hop->passbandFFT <= 0) {
        if (pipe != nullptr) {
            pipe->hasFFT = 0;
        }
        return pushHop(
            band, overlayMode, pcm, hop->frames, hop->sampleRate, now,
            hop->work, hop->meterFrames, hop->gridBits, hop->fftSize);
    }
    if (hop->work == quantapSpectrumGatherPushMetersAndFFT && band != nullptr && pcm != nullptr && hop->frames > 0) {
        int span = hop->frames;
        if (hop->meterFrames > 0 && hop->meterFrames < hop->frames) {
            span = hop->meterFrames;
        }
        const double mRate = pcmRateLive(hop->sampleRate) ? hop->sampleRate : kPCMMinRate;
        quantap_spectrum_meter_kernel_set_rate(band->trio.meters, mRate);
        quantap_spectrum_meter_kernel_push(
            band->trio.meters,
            pcm + static_cast<ptrdiff_t>(hop->frames - span) * 2,
            span,
            mRate,
            overlayMode->rmsTauSeconds,
            hop->gridBits);
    }
    const int pipeHit = pushHop(
        pipe,
        overlayMode,
        pcm,
        hop->frames,
        hop->sampleRate,
        now,
        quantapSpectrumGatherPushFFTOnly,
        0,
        hop->gridBits,
        hop->fftSize);
    if (pipeHit == 0 || pipe == nullptr || pipe->hasFFT == 0) {
        return pipeHit;
    }
    const int bandHit = pushPassbandFromPipeHop(
        band,
        pipe,
        overlayMode,
        passRate,
        hop->passbandFFT,
        now,
        hop->gridBits);
    return bandHit || pipeHit ? 1 : 0;
}
} // namespace
int executeGatherHop(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumGatherHop* hop,
    double now) noexcept {
    if (ctx == nullptr || hop == nullptr || hop->frames <= 0) {
        return 0;
    }
    SpectrumPumpExecuteState* exec = executeAt(ctx);
    if (exec == nullptr) {
        return 0;
    }
    const AnalyserMode* tapMode = &exec->tapMode;
    const AnalyserMode* overlayMode = &exec->overlayMode;
    if (hop->job == quantapSpectrumGatherJobShaped) {
        return executePipeWithPassband(ctx, hop, overlayMode, now, kTrioShapedPipe, kTrioShaped);
    }
    if (hop->job == quantapSpectrumGatherJobDSP && hop->passbandStride > 1) {
        return executePipeWithPassband(ctx, hop, overlayMode, now, kTrioDSPPipe, kTrioDSP);
    }
    const AnalyserMode* mode =
        hop->job == quantapSpectrumGatherJobTap || hop->job == quantapSpectrumGatherJobTone ? tapMode : overlayMode;
    SpectrumPumpTrioState* trio = trioForJob(ctx, hop->job);
    return pushHop(
        trio,
        mode,
        scratchPtr(ctx, hop->scratchID),
        hop->frames,
        hop->sampleRate,
        now,
        hop->work,
        hop->meterFrames,
        hop->gridBits,
        hop->fftSize);
}
int runPendingHops(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpUtilityTickOut* tickOut,
    double now) noexcept {
    if (ctx == nullptr || tickOut == nullptr || tickOut->hopCount <= 0) {
        return 0;
    }
    const int n = tickOut->hopCount;
    if (n > quantapSpectrumGatherMaxHops) {
        return 0;
    }
    uint8_t hits[quantapSpectrumGatherMaxHops] = {};
    const int plan = quantap_spectrum_fft_fanout_plan(n);
    auto runIndex = [&](int index) {
        if (executeGatherHop(ctx, &tickOut->hops[index], now) != 0) {
            hits[static_cast<size_t>(index)] = 1;
        }
    };
    if (plan == quantapSpectrumFFTFanoutConcurrent && n > 1) {
        dispatch_apply(
            static_cast<size_t>(n),
            dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
            ^(size_t index) {
              runIndex(static_cast<int>(index));
            });
    } else {
        for (int i = 0; i < n; ++i) {
            runIndex(i);
        }
    }
    for (uint8_t h : hits) {
        if (h != 0) {
            return 1;
        }
    }
    return 0;
}
} // namespace SpectrumPumpExecute
#include "SpectrumKnobPaintDoor.h"
#include "SpectrumPumpExecuteDoor.h"
#include "SpectrumPumpPublishDoorInternal.hpp"
#include <cmath>
#include <cstring>
#include <optional>
namespace SpectrumPumpExecute {
namespace {
constexpr double kNearFloorMarginDb = 0.5;
constexpr double kContentPercentile = 0.05;
std::optional<double> recordingFloorRaw(
    const SpectrumPumpTrioState* tap,
    const AnalyserMode* tapMode,
    int gridBits) noexcept {
    if (tap == nullptr || tapMode == nullptr || tap->trio.hop == nullptr || tap->hasFFT == 0) {
        return std::nullopt;
    }
    const int n = quantap_spectrum_hop_state_paint_live_count(tap->trio.hop, 0);
    const float* db = quantap_spectrum_hop_state_mag_db(tap->trio.hop, 0);
    if (n <= 0 || db == nullptr) {
        return std::nullopt;
    }
    const double gridExclude = quantap_spectrum_recording_floor_exclude_grid_db(gridBits);
    double level = 0;
    if (quantap_spectrum_recording_floor_level_db(
            db,
            n,
            gridExclude,
            tapMode->floorDb,
            kNearFloorMarginDb,
            kContentPercentile,
            &level) == 0) {
        return std::nullopt;
    }
    return level;
}
} // namespace
QuantapSpectrumMeters snapshotMeters(QuantapSpectrumPumpContext* ctx) noexcept {
    QuantapSpectrumMeters out{};
    if (ctx == nullptr) {
        return out;
    }
    // Meters always read the Source (tap) trio.
    SpectrumPumpTrioState* live = trioAt(ctx, kTrioTap);
    SpectrumPumpExecuteState* exec = executeAt(ctx);
    if (live == nullptr || exec == nullptr || live->trio.meters == nullptr || live->trio.hop == nullptr) {
        return out;
    }
    const AnalyserMode* mode = &exec->tapMode;
    QuantapSpectrumMeterSnapshotIn request{};
    request.meters = live->trio.meters;
    request.hop = live->trio.hop;
    request.sampleRate = live->sampleRate;
    // Use the hop that actually ran (rate plan), not the leftover mode default.
    const int bins = quantap_spectrum_hop_state_bin_count(live->trio.hop);
    request.fftSize = bins > 1 ? (bins - 1) * 2 : 0;
    request.usesLUFS = mode->usesLUFS;
    request.meteringIsLUFSSL = mode->meteringIsLUFSSL;
    request.rmsBiasDb = mode->rmsBiasDb;
    request.lufsOffsetDb = mode->lufsOffsetDb;
    quantap_spectrum_meter_snapshot(&request, &out);
    return out;
}
void buildPublishIn(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpExecuteIn* execIn,
    const QuantapSpectrumPumpUtilityTickOut* tickOut,
    const PublishChrome* chrome,
    const AnalyserMode* tapMode,
    int didFFT,
    QuantapSpectrumPumpPublishIn* out) noexcept {
    if (ctx == nullptr || tickOut == nullptr || chrome == nullptr || tapMode == nullptr || out == nullptr) {
        return;
    }
    std::memset(out, 0, sizeof(*out));
    const int secondaryNone = chrome->secondaryNone;
    fillPumpAnalyserIn(trioAt(ctx, kTrioTap), tapMode, secondaryNone, &out->tap);
    fillPumpAnalyserIn(trioAt(ctx, kTrioDSP), tapMode, 1, &out->dsp);
    fillPumpAnalyserIn(trioAt(ctx, kTrioDSPB), tapMode, 1, &out->dspB);
    fillPumpAnalyserIn(trioAt(ctx, kTrioHold), tapMode, 1, &out->hold);
    fillPumpAnalyserIn(trioAt(ctx, kTrioTone), tapMode, 1, &out->tone);
    fillPumpAnalyserIn(trioAt(ctx, kTrioSolo), tapMode, 1, &out->solo);
    fillPumpAnalyserIn(trioAt(ctx, kTrioShaped), tapMode, 1, &out->shaped);
    fillPumpAnalyserIn(trioAt(ctx, kTrioShapedPipe), tapMode, 1, &out->shapedPipe);
    out->dspOn = execIn != nullptr && execIn->dspOn != 0 ? 1 : 0;
    out->dspLive = tickOut->dspLive;
    out->abLive = tickOut->abLive;
    out->holdLive = execIn != nullptr && execIn->holdLive != 0 ? 1 : 0;
    out->holdMode = chrome->holdMode;
    out->deltaA = chrome->deltaA;
    out->deltaB = chrome->deltaB;
    out->underlayOther = chrome->underlayOther;
    out->toneLive = tickOut->lastToneSeq != 0 ? 1 : 0;
    out->soloLive = tickOut->lastSoloSeq != 0 ? 1 : 0;
    out->shapedLive = tickOut->lastShapedSeq != 0 ? 1 : 0;
    out->holdTraceLive = out->dspOn != 0 && tickOut->lastHoldSeq != 0 ? 1 : 0;
    out->didFFT = didFFT;
    out->hopSeq = ctx->hopSeq;
    out->dspPipeSampleRate = tickOut->dspPipeRate;
    out->sourceOutBits = tickOut->sourceOutBits;
    const int multiplier = execIn != nullptr ? std::max(execIn->sessionMultiplier, 1) : 1;
    const int mayShow = tickOut->dspLive != 0 && multiplier >= 2 ? 1 : 0;
    const int shaped = multiplier >= 4 ? 1 : 0;
    out->lastStage = quantap_spectrum_last_stage_view_resolve(mayShow, shaped);
    SpectrumPumpExecuteState* exec = executeAt(ctx);
    if (exec != nullptr) {
        const SpectrumPumpTrioState* tapState = trioAt(ctx, kTrioTap);
        const auto raw = recordingFloorRaw(tapState, tapMode, tickOut->sourceOutBits);
        const double window = quantap_spectrum_recording_floor_window_seconds(
            tapState != nullptr ? tapState->sampleRate : kPCMMinRate);
        const double trough = exec->recordingFloor.push(raw, execIn != nullptr ? execIn->now : 0, window);
        out->recordingFloorDb = quantap_spectrum_recording_floor_display_level_db(
            trough,
            tickOut->sourceOutBits);
    }
    out->meters = snapshotMeters(ctx);
    if (tickOut->dspLive != 0) {
        quantap_spectrum_delta_end_title(chrome->deltaA, chrome->deltaB, out->deltaTitle, static_cast<int>(sizeof(out->deltaTitle)));
    }
}
} // namespace SpectrumPumpExecute
extern "C" {

void quantap_spectrum_pump_context_execute_and_publish(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumStore* store,
    const QuantapSpectrumPumpExecuteIn* execIn,
    const QuantapSpectrumPumpUtilityTickOut* tickOut) {
    if (ctx == nullptr || store == nullptr || execIn == nullptr || tickOut == nullptr || tickOut->idle != 0) {
        return;
    }
    SpectrumPumpExecuteState* exec = SpectrumPumpExecute::executeAt(ctx);
    if (exec == nullptr || exec->tapModeValid == 0) {
        return;
    }
    const int didFFT = SpectrumPumpExecute::runPendingHops(ctx, tickOut, execIn->now);
    QuantapSpectrumPumpPublishIn publish{};
    SpectrumPumpExecute::buildPublishIn(ctx, execIn, tickOut, &exec->chrome, &exec->tapMode, didFFT, &publish);
    // Stamp the frame by the source audio it analysed (its source stamp, the
    // same clock with DSP on or off), not by ring frame counts or tick time.
    const double contentSeconds =
        tickOut->contentSourceRate > 0.0 && tickOut->contentSourceFrames > 0
            ? static_cast<double>(tickOut->contentSourceFrames) / tickOut->contentSourceRate
            : 0.0;
    spectrumPumpPublishProduction(ctx, store, &publish, contentSeconds);
    ctx->hopSeq = publish.hopSeq;
}
} // extern "C"
