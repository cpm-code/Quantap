#pragma once

#include "SourceToSinkInternal.hpp"
#include "QuantapFieldTrace.h"

namespace quantap {
namespace sourcesink {

/// Lock-free trace formatted at drain; safe on Control and host-pipe threads.
inline void logSourceToSinkSettingsCaptureSkip(const char* what, int32_t detail) {
    QUANTAP_FIELD_TRACE_NOTEF("play settings where=capture-skip what=%s detail=%d", what, detail);
}

/// Log token `play settings`: one line for UI stage, Control Settings, and HAL rebuild.
inline void logSourceToSinkSettings(
    const char* where,
    const Slot* slot,
    int32_t modeWire,
    int32_t resolvedL,
    int32_t multChanged,
    int32_t bitsChanged,
    int32_t dspRebuild,
    int32_t skipWhy,
    int32_t kernelStaged,
    int32_t needsHAL = -1,
    int32_t mayFeeder = -1,
    const QuantapLivePipelineKernelSnap* stageSnap = nullptr,
    double limitOverrideDb = -1.0,
    int32_t inFr = -1,
    int32_t outFr = -1,
    int32_t bpf = -1,
    int32_t emit = -1,
    int32_t lead = -1,
    int32_t x0 = -1) {
    if (where == nullptr) {
        return;
    }
    QuantapLivePipelineKernelSnap snap{};
    if (slot != nullptr) {
        snap = wantedDSPKernelSnap(slot);
    } else if (stageSnap != nullptr) {
        snap = *stageSnap;
    }
    const bool offLoop = isOffLoop(slot);
    const SlotJobState* ls = (slot != nullptr && !offLoop) ? &slotLoopState(slot) : nullptr;
    const int32_t job = ls != nullptr ? static_cast<int32_t>(ls->job) : -1;
    const int32_t playing = ls != nullptr ? ls->playing : (slot != nullptr ? copyPublishedState(slot).slotPlaying : -1);
    const int32_t dspOn = slot != nullptr ? slot->settings.dspOn : -1;
    const int32_t pendingMon = ls != nullptr ? ls->pendingMonitor : -1;
    const double parkHz = ls != nullptr ? ls->parkHz : -1.0;
    const int32_t multHAL = slot != nullptr ? slot->hal.dspMultiplier : -1;
    const double lockedHz = slot != nullptr ? slot->facts.lockedHz : -1.0;
    const double limitDb =
        limitOverrideDb >= -0.5 ? limitOverrideDb
                                : (slot != nullptr ? slot->dspLive.limitCeilingDb : -1.0);
    QUANTAP_FIELD_TRACE_NOTEF(
        "play settings where=%s job=%d playing=%d dspOn=%d pendingMon=%d "
        "lockedHz=%.0f modeWire=%d resolvedL=%d park=%.0f multHAL=%d "
        "taps=%d phase=%d pass=%d prot=%d conv=%d limit=%.2f "
        "multCh=%d bitsCh=%d dspRebuild=%d skipWhy=%d kernelStaged=%d "
        "needsHAL=%d mayFeeder=%d inFr=%d outFr=%d bpf=%d emit=%d lead=%d x0=%d",
        where,
        job,
        playing,
        dspOn,
        pendingMon,
        lockedHz,
        modeWire,
        resolvedL,
        parkHz,
        multHAL,
        snap.filterLength,
        snap.phase,
        snap.passband,
        snap.prototype,
        snap.convolve,
        limitDb,
        multChanged,
        bitsChanged,
        dspRebuild,
        skipWhy,
        kernelStaged,
        needsHAL,
        mayFeeder,
        inFr,
        outFr,
        bpf,
        emit,
        lead,
        x0);
}

} // namespace sourcesink
} // namespace quantap
