#pragma once

// Render-owned DAC gain/fade/gap/splice state; control only touches gainRing and gainOverflow under writerGate.

#include "QuantapPCMSplice.hpp"
#include "RTHandoff.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

inline constexpr int kUnderrunStreak = 3;
inline constexpr int kUnderrunBadgeStreak = 8;
inline constexpr int kSnapRampFrames = 64;
inline constexpr float kGainSilent = 0.0005f;

enum GainKind : int { kGainNone = 0,
                      kGainSnap = 1,
                      kGainFade = 2 };

struct DACGainState {
    struct GainCommand {
        int kind = kGainNone;
        float gain = 0;
        int frames = 0;
        uint32_t renderSeq = 0;
    };
    /// Coalesces snap/fade when gainRing is full.
    struct GainOverflow {
        uint32_t seq = 0;
        int hasSnap = 0;
        float snapGain = 0;
        uint32_t snapRenderSeq = 0;
        int hasFade = 0;
        float fadeGain = 0;
        int fadeFrames = 0;
        uint32_t fadeRenderSeq = 0;
    };
    // Control-written command/config lines (isolated from render-hot state).
    RTRing<GainCommand, 8> gainRing;
    Seqlock<GainOverflow> gainOverflow;
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> postedSeq{0};
    std::atomic<float> safetyCeiling{1.f};
    std::atomic<int32_t> softBalance{0};
    GainOverflow pendingOverflow{};
    bool overflowMode = false;
    float postedGain = 0;

    // Render-published sequence acknowledgements polled by control.
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> overflowApplied{0};
    std::atomic<uint32_t> renderedSeq{0};

    // Render-owned DAC gain/fade/gap/splice state.
    alignas(kQuantapCacheLineBytes) float outputGain = 0;
    float fadeFrom = 0;
    float fadeTo = 0;
    int fadeFramesLeft = 0;
    int fadeFramesTotal = 0;
    int preRollMet = 0;
    bool underrunRecovering = false;
    int underrunStreak = 0;
    int gapFading = 0;
    float gapRestoreGain = 0;
    int gapFullFrames = 0;
    uint32_t appliedOverflowSeq = 0;
    uint64_t seenOverflowVersion = 0;
    uint32_t activeRenderSeq = 0;
    double spliceLast[2] = {0, 0};
    bool spliceResume = false;
    bool gateFadeIn = false;

    /// Control, writers locked: ring first, then coalesce overflow to preserve order.
    void postGainLocked(int kind, float gain, int frames, uint32_t renderSeq = 0) {
        postedGain = std::isfinite(gain) ? std::min(1.f, std::max(0.f, gain)) : 0.f;
        if (overflowMode && overflowApplied.load(std::memory_order_acquire) == pendingOverflow.seq) {
            overflowMode = false;
            pendingOverflow.hasSnap = 0;
            pendingOverflow.hasFade = 0;
        }
        if (!overflowMode && gainRing.push(GainCommand{kind, gain, frames, renderSeq})) return;
        overflowMode = true;
        if (kind == kGainSnap) {
            pendingOverflow.hasSnap = 1;
            pendingOverflow.snapGain = gain;
            pendingOverflow.snapRenderSeq = renderSeq;
            pendingOverflow.hasFade = 0;
        } else if (kind == kGainFade) {
            pendingOverflow.hasFade = 1;
            pendingOverflow.fadeGain = gain;
            pendingOverflow.fadeFrames = frames;
            pendingOverflow.fadeRenderSeq = renderSeq;
        }
        pendingOverflow.seq += 1;
        gainOverflow.write(pendingOverflow);
    }

    void applyGainCommands(bool rampSnaps) QUANTAP_RT {
        GainCommand cmd;
        while (gainRing.pop(cmd)) applyGain(cmd.kind, cmd.gain, cmd.frames, cmd.renderSeq, rampSnaps);
        const uint64_t ver = gainOverflow.version();
        if (ver == seenOverflowVersion) return;
        GainOverflow o;
        if (!gainOverflow.tryRead(o)) return;
        seenOverflowVersion = ver;
        if (o.seq == appliedOverflowSeq) return;
        appliedOverflowSeq = o.seq;
        if (o.hasSnap) applyGain(kGainSnap, o.snapGain, 0, o.snapRenderSeq, rampSnaps);
        if (o.hasFade) applyGain(kGainFade, o.fadeGain, o.fadeFrames, o.fadeRenderSeq, rampSnaps);
        overflowApplied.store(o.seq, std::memory_order_release);
    }

    void applyGain(int kind, float g, int frames, uint32_t renderSeq, bool rampSnaps) QUANTAP_RT {
        if (!std::isfinite(g)) g = 0;
        g = std::min(1.f, std::max(0.f, g));
        const float ceil = safetyCeiling.load(std::memory_order_relaxed);
        if (ceil < 1.f && g > ceil) g = std::max(0.f, ceil);
        if (renderSeq != 0) activeRenderSeq = renderSeq;
        if (kind == kGainSnap) {
            gapFading = 0;
            gapRestoreGain = 0;
            gapFullFrames = 0;
            const bool audible =
                rampSnaps && preRollMet && outputGain > kGainSilent && std::fabs(outputGain - g) > 1e-6f;
            fadeFrom = audible ? outputGain : g;
            fadeTo = g;
            fadeFramesTotal = audible ? kSnapRampFrames : 0;
            fadeFramesLeft = fadeFramesTotal;
            if (!audible) {
                outputGain = g;
                renderedSeq.store(activeRenderSeq, std::memory_order_release);
            }
        } else if (kind == kGainFade) {
            // Mid TAP gap: explicit target becomes restore level so fade-to-0 stays muted.
            if (gapFading) {
                gapRestoreGain = g;
                return;
            }
            fadeFrom = outputGain;
            fadeTo = g;
            fadeFramesTotal = std::max(frames, 1);
            fadeFramesLeft = fadeFramesTotal;
        }
    }

    void applyFadeSlice(int frames) QUANTAP_RT {
        if (fadeFramesTotal > 0) {
            int elapsedEnd = std::min(fadeFramesTotal, fadeFramesTotal - fadeFramesLeft + frames);
            float t = (float)elapsedEnd / (float)std::max(fadeFramesTotal, 1);
            t = std::min(1.f, std::max(0.f, t));
            outputGain = fadeFrom + (fadeTo - fadeFrom) * t;
            fadeFramesLeft = std::max(0, fadeFramesLeft - frames);
            if (fadeFramesLeft == 0) {
                outputGain = fadeTo;
                fadeFramesTotal = 0;
                renderedSeq.store(activeRenderSeq, std::memory_order_release);
            }
        }
    }

    bool beginGateFadeIn(int frames) QUANTAP_RT {
        gateFadeIn = false;
        if (gapFading) return false;
        const float target = fadeFramesTotal > 0 ? fadeTo : outputGain;
        fadeFrom = 0;
        fadeTo = target;
        outputGain = 0;
        fadeFramesTotal = std::max(frames, 1);
        fadeFramesLeft = fadeFramesTotal;
        return true;
    }

    bool beginGapFadeOut(double sampleRate = kPCMRate48000) QUANTAP_RT {
        if (gapFading && fadeTo < kGainSilent) return false;
        if (!gapFading && fadeTo < kGainSilent && fadeFramesTotal > 0) return false;
        float restore = (fadeFramesTotal > 0 && fadeTo > kGainSilent) ? fadeTo : outputGain;
        if (!(restore > kGainSilent)) return false;
        gapRestoreGain = restore;
        gapFading = 1;
        gapFullFrames = 0;
        fadeFrom = outputGain;
        fadeTo = 0;
        const int count = quantap::pcm::spliceFadeRemoved()
                              ? 0
                              : quantap::pcm::outputFadeFramesForMs(quantap::pcm::outputFadeOutMs(), sampleRate);
        if (count <= 0) {
            outputGain = 0;
            fadeFramesTotal = 0;
            fadeFramesLeft = 0;
            return true;
        }
        fadeFramesTotal = count;
        fadeFramesLeft = count;
        return true;
    }

    bool beginGapFadeIn(double sampleRate = kPCMRate48000) QUANTAP_RT {
        if (!gapFading || !(gapRestoreGain > kGainSilent)) return false;
        fadeFrom = outputGain;
        fadeTo = gapRestoreGain;
        const int count = quantap::pcm::spliceFadeRemoved()
                              ? 0
                              : quantap::pcm::outputFadeFramesForMs(quantap::pcm::outputFadeInMs(), sampleRate);
        if (count <= 0) {
            outputGain = gapRestoreGain;
            fadeFramesTotal = 0;
            fadeFramesLeft = 0;
        } else {
            fadeFramesTotal = count;
            fadeFramesLeft = count;
        }
        gapFading = 0;
        gapRestoreGain = 0;
        return true;
    }

    void clearGap() QUANTAP_RT {
        gapFading = 0;
        gapRestoreGain = 0;
        gapFullFrames = 0;
    }
};
