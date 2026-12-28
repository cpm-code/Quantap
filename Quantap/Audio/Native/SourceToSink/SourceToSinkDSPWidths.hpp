#pragma once

// Applied multiplier L and DSP widths; include SourceToSinkInternal.hpp, not this.

namespace quantap {
namespace sourcesink {

int resolveAppliedMultiplier(const QuantapControlSessionPayload& payload);

/// Capped by live max because another port on the same DAC may limit it below cached max.
inline uint32_t effectiveDACMaxHz(uint32_t cachedHz, uint32_t liveHz) {
    if (liveHz == 0) {
        return cachedHz;
    }
    if (cachedHz == 0 || cachedHz > liveHz) {
        return liveHz;
    }
    return cachedHz;
}

inline int appliedMultiplier(const Slot* slot) {
    const double parkHz = slotLoopState(slot).parkHz;
    QuantapControlSessionPayload payload = slot->settings;
    payload.dacMaxRateHz = effectiveDACMaxHz(payload.dacMaxRateHz, slot->hal.liveDACMaxHz);
    if (parkHz >= quantap_pcm_min_rate()) {
        payload.endpointRate = parkHz;
    }
    return resolveAppliedMultiplier(payload);
}

inline double liveCeilingDb(const Slot* slot) {
    const double db = slot->dspLive.limitCeilingDb;
    return db > -0.5 ? db : -1.0;
}

struct DSPWidths {
    int musicBits;
    int rendererMax;
    int emitBits;
    int ringBpf;
};

inline DSPWidths dspWidths(const Slot* slot) {
    const QuantapControlSessionPayload& s = slot->settings;
    const int musicBits = slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
    const int endpointBits = s.endpointBits >= 16 && s.endpointBits < 32 ? s.endpointBits : 24;
    const int rendererMax =
        s.dspOutputCeilingBits >= 24
            ? (s.dspOutputCeilingBits >= 32 ? 32 : 24)
            : quantap_sourcesink_dsp_renderer_ceiling_bits(
                  endpointBits, appliedMultiplier(slot) < 2 ? 2 : appliedMultiplier(slot));
    const int dspOut = quantap_dsp_output_clamp(s.dspOutputBits, rendererMax);
    return {musicBits,
            rendererMax,
            quantap_packed_content_depth(musicBits, 1, 0, rendererMax, dspOut),
            quantap_dsp_egress_ring_bytes_per_frame(musicBits, rendererMax, dspOut)};
}

inline bool dspRebuildKeepsAU(const Slot* slot, int wantL, const DSPWidths& widths) {
    const auto& hal = slot->hal;
    return hal.dspRun != nullptr && hal.unit != nullptr && hal.unitRunning != 0 &&
           hal.dspParkHz == slotLoopState(slot).parkHz && hal.dspMultiplier == wantL && hal.dspRingBpf == widths.ringBpf &&
           hal.dspEmitBits == widths.emitBits;
}

inline QuantapLivePipelineKernelSnap wantedDSPKernelSnap(const Slot* slot) {
    QuantapLivePipelineKernelSnap snap = slot->dspKernelStaged != 0 ? slot->dspKernel : QuantapLivePipelineKernelSnap{};
    const int applied = appliedMultiplier(slot);
    snap.multiplier = applied > 0 ? applied : 1;
    snap.filterLength = snap.filterLength <= 0
                            ? quantap_dsp_sinc_tap_length_default()
                            : quantap_dsp_sinc_tap_length_clamp(snap.filterLength);
    if (snap.blockFrames < 1) snap.blockFrames = 512;
    return snap;
}

} // namespace sourcesink
} // namespace quantap
