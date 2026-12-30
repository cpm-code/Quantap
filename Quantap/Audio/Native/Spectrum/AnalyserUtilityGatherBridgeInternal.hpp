#pragma once

#include "AnalyserUtilityGatherBridge.h"
#include "AudioDeadlineShared.h"
#include "MeterSyntheticBridge.h"
#include "SharedMeterBufferBridge.h"
#include "SpectrumFFT.h"
#include "SpectrumPolicyBridge.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

struct SpectrumPumpGatherState {
    std::vector<float> scratch[quantapSpectrumGatherScratchCount];
    uint64_t lastTapSeq = 0;
    int lastTapPlotUsesHold = 0;
    uint64_t lastDSPSeq = 0;
    uint64_t lastDSPBSeq = 0;
    uint64_t lastHoldSeq = 0;
    uint64_t lastToneSeq = 0;
    uint64_t lastSoloSeq = 0;
    uint64_t lastShapedSeq = 0;
    int lastZOHFrames = 0;
    double lastZOHRate = 0;
    int lastDSPNativeFrames = 0;
    double lastDSPNativeRate = 0;

    void resetCursors(size_t scratchFloats) noexcept {
        lastTapSeq = 0;
        lastTapPlotUsesHold = 0;
        lastDSPSeq = 0;
        lastDSPBSeq = 0;
        lastHoldSeq = 0;
        lastToneSeq = 0;
        lastSoloSeq = 0;
        lastShapedSeq = 0;
        lastZOHFrames = 0;
        lastZOHRate = 0;
        lastDSPNativeFrames = 0;
        lastDSPNativeRate = 0;
        for (int i = 0; i < quantapSpectrumGatherScratchCount; ++i) {
            if (scratch[i].size() == scratchFloats) {
                std::fill(scratch[i].begin(), scratch[i].end(), 0.f);
            } else {
                scratch[i].assign(scratchFloats, 0.f);
            }
        }
    }
};

namespace SpectrumPumpGather {

inline bool liveRate(double rate) noexcept {
    return pcmRateLive(rate);
}

inline double ringPublishedRate(const QuantapSpectrumRing* ring) noexcept {
    return ring != nullptr ? quantap_spectrum_ring_published_sample_rate(ring) : 0;
}

/// Meters always run on the Source (tap) lane; every other job is FFT only.
inline int pushWork(int job) noexcept {
    return job == quantapSpectrumGatherJobTap ? quantapSpectrumGatherPushMetersAndFFT
                                              : quantapSpectrumGatherPushFFTOnly;
}

struct CopyLatest {
    int frames = 0;
    double sampleRate = 0;
    uint64_t seq = 0;
};

struct HopBuild {
    QuantapSpectrumGatherHop hops[quantapSpectrumGatherMaxHops] = {};
    int hopCount = 0;
    int tapFrames = 0;
    double tapRate = 0;
    uint64_t tapSeq = 0;
    int sourceOutBits = 0;
    int dspLive = 0;
    int dspCopyFrames = 0;
    double dspCopyRate = 0;
    double dspPipeRate = 0;
    int samePCMMixFrames = 0;
    double samePCMMixRate = 0;
    int samePCMMixFFT = 0;
    int shapedPipeFrames = 0;
    int abLive = 0;
    /// Pipe-frame cursor copied for Shaped when clamped back into the ring.
    uint64_t shownPipeEnd = 0;
    int shownPipeClamped = 0;
    /// A lane's window fell off its ring; every cursor was reset this tick.
    int overrun = 0;
    /// Hold published this tick (Solo Δ subtracts only a same-tick Hold).
    int holdFresh = 0;
    /// Same-tick post-PEQ ZOH (ToneZOH) matches Hold; Solo Δ subtracts from it.
    int soloRefTone = 0;
    /// Source stamp (source frames) at the newest published window end, and its rate.
    uint64_t contentStamp = 0;
    double contentRate = 0;
};

/// Reset all gather cursors together so the next tick aligns on one shared pipe cursor.
void resetGatherCursors(SpectrumPumpGatherState* state) noexcept;
/// `copy_ending` returned a newer window (asked was overwritten): reset all lanes and skip publish.
bool noteOverrun(SpectrumPumpGatherState* state, HopBuild* build, uint64_t asked, uint64_t got) noexcept;

inline void pushHop(HopBuild* build, const QuantapSpectrumGatherHop& hop) noexcept {
    if (build == nullptr || build->hopCount >= quantapSpectrumGatherMaxHops) {
        return;
    }
    build->hops[build->hopCount++] = hop;
}

struct HopGates {
    QuantapSpectrumRing* tapFeed = nullptr;
    QuantapSpectrumRing* holdFeed = nullptr;
    QuantapSpectrumRing* dspFeed = nullptr;
    QuantapSpectrumRing* shapedFeed = nullptr;
    QuantapSpectrumRing* compareFeed = nullptr;
    QuantapSpectrumRing* toneFeed = nullptr;
    QuantapSpectrumHopGatesOut decide{};
    int dspOn = 0;
    int pipeCompare = 0;
    int compareReady = 0;
    int holdOutputAligned = 0;
    int sourceOutBits = 24;
};

inline void applyHopGatesDecide(
    HopGates* gates,
    const QuantapSpectrumHopGatesOut& out,
    const QuantapSpectrumPumpUtilityTickIn* in) noexcept {
    gates->decide = out;
    gates->tapFeed = out.alignUsesHold != 0 ? in->ringHold : in->ringTap;
    gates->holdFeed = in->ringHold;
    gates->dspFeed = in->ringDSP;
    gates->shapedFeed = in->ringShaped;
    gates->compareFeed = in->ringDSPB;
    gates->toneFeed = in->ringTone;
    gates->dspOn = in->dspOn;
    gates->pipeCompare = in->pipeCompare;
    gates->compareReady = in->compareReady;
    // Skip FIR lag only when output-referred Hold is the active Source feed.
    gates->holdOutputAligned = (in->holdOutputAligned != 0 && out.alignUsesHold != 0) ? 1 : 0;
    gates->sourceOutBits = in->sourceOutBits > 0 ? in->sourceOutBits : 24;
}

inline uint64_t ringPublishedCount(const QuantapSpectrumRing* ring) noexcept {
    return ring != nullptr ? quantap_spectrum_ring_published_count(ring) : 0;
}

inline CopyLatest copyLatestRing(
    float* scratch,
    int maxFrames,
    QuantapSpectrumRing* ring,
    uint64_t endOrZero) {
    CopyLatest got{};
    if (scratch == nullptr || ring == nullptr || maxFrames <= 0) {
        return got;
    }
    double rate = 0;
    uint64_t seq = 0;
    int frames = 0;
    if (endOrZero != 0) {
        frames = quantap_spectrum_ring_copy_ending(
            ring, endOrZero, scratch, maxFrames, 1, 0, &rate, &seq);
    } else {
        frames = quantap_spectrum_ring_copy_latest(ring, scratch, maxFrames, &rate, &seq);
    }
    got.frames = frames;
    got.sampleRate = rate;
    got.seq = seq;
    return got;
}

inline uint64_t ringStampAt(const QuantapSpectrumRing* ring, uint64_t end) noexcept {
    return ring != nullptr && end != 0 ? quantap_spectrum_ring_source_cursor(ring, end) : 0;
}

/// `skip`: do not publish this tick; `end == 0` without `skip`: newest audio.
struct FeedEnd {
    uint64_t end = 0;
    int skip = 0;
};

/// Match Hold frame whose source stamp equals the shared DSP cursor's pipe stamp, or skip.
FeedEnd matchPipeStamp(
    const QuantapSpectrumRing* feed, uint64_t end, const QuantapSpectrumRing* pipeFeed, uint64_t pipeEnd) noexcept;
FeedEnd feedCopyEnd(
    const HopGates& gates, const QuantapSpectrumRing* feed, bool pipeLagNeedsDSPOn, const HopBuild* build = nullptr) noexcept;
/// Match pipe-rate lane (Compare B) frame to `pipeEnd` source stamp, or skip.
FeedEnd endOnPipeStamp(
    const QuantapSpectrumRing* feed, const QuantapSpectrumRing* pipeFeed, uint64_t pipeEnd, int L) noexcept;
/// The shared DSP cursor this tick and the ring it counts (Shaped first).
struct PipeCursor {
    const QuantapSpectrumRing* feed = nullptr;
    uint64_t end = 0;
};
PipeCursor sharedPipeCursor(const HopGates& gates, const HopBuild* build) noexcept;
/// ZOH window ending `phase` output samples early (FIR peak % L); returns kept frames.
int holdWindowForPhase(float* zoh, int frames, int phase, int maxFrames) noexcept;

inline QuantapSpectrumGatherHop makeFFTOnlyHop(
    int job,
    int frames,
    double sampleRate,
    int fftSize,
    int scratchID) noexcept {
    QuantapSpectrumGatherHop hop{};
    hop.job = job;
    hop.frames = frames;
    hop.sampleRate = sampleRate;
    hop.fftSize = fftSize;
    hop.work = quantapSpectrumGatherPushFFTOnly;
    hop.scratchID = scratchID;
    return hop;
}

inline int hopGatesDecide(
    const QuantapSpectrumPumpUtilityTickIn* in,
    SpectrumPumpGatherState* state,
    HopGates* gates,
    QuantapSpectrumHopGatesOut* gatesOut) {
    if (in == nullptr || state == nullptr || gates == nullptr || gatesOut == nullptr) {
        return 0;
    }
    const uint64_t tapPeek = ringPublishedCount(in->ringTap);
    const uint64_t holdPeek = ringPublishedCount(in->ringHold);
    const uint64_t dspPeek = in->dspOn != 0 ? ringPublishedCount(in->ringDSP) : 0;
    const uint64_t bPeek =
        in->dspOn != 0 && in->pipeCompare != 0 && in->compareReady != 0
            ? ringPublishedCount(in->ringDSPB)
            : 0;
    const uint64_t shapedPeek = in->dspOn != 0 ? ringPublishedCount(in->ringShaped) : 0;

    const int alignUsesHold = in->dspOn != 0 && holdPeek > 0 ? 1 : 0;
    if (alignUsesHold != state->lastTapPlotUsesHold) {
        state->lastTapSeq = 0;
        state->lastTapPlotUsesHold = alignUsesHold;
    }

    const QuantapSpectrumRing* tapPlotRing =
        alignUsesHold != 0 ? in->ringHold : in->ringTap;
    const uint64_t tapPlotPeek = alignUsesHold != 0 ? holdPeek : tapPeek;

    QuantapSpectrumHopGatesIn gatesIn{};
    gatesIn.dspOn = in->dspOn;
    gatesIn.sessionMultiplier = in->sessionMultiplier;
    gatesIn.peakIndex = in->peakIndex;
    gatesIn.limiterTapFrames = in->limiterTapFrames;
    gatesIn.tapPeek = tapPlotPeek;
    gatesIn.dspPeek = dspPeek;
    gatesIn.bPeek = bPeek;
    gatesIn.holdPeek = holdPeek;
    gatesIn.shapedPeek = shapedPeek;
    gatesIn.tapFeedRate = ringPublishedRate(tapPlotRing);
    gatesIn.dspRate = ringPublishedRate(in->ringDSP);
    gatesIn.shapedRate = ringPublishedRate(in->ringShaped);
    gatesIn.compareRate = ringPublishedRate(in->ringDSPB);
    gatesIn.holdFeedRate = ringPublishedRate(in->ringHold);
    gatesIn.lastTapSeq = state->lastTapSeq;
    gatesIn.lastDSPSeq = state->lastDSPSeq;
    gatesIn.lastShapedSeq = state->lastShapedSeq;
    gatesIn.lastDSPBSeq = state->lastDSPBSeq;
    gatesIn.lastHoldSeq = state->lastHoldSeq;

    quantap_spectrum_hop_gates_decide(&gatesIn, gatesOut);
    if (gatesOut->anyReady == 0) {
        return 0;
    }

    applyHopGatesDecide(gates, *gatesOut, in);
    return 1;
}

inline void fillTickOut(SpectrumPumpGatherState* state, const HopBuild& build, QuantapSpectrumPumpUtilityTickOut* out) {
    if (state == nullptr || out == nullptr) {
        return;
    }
    out->idle = 0;
    out->hopCount = build.hopCount;
    std::memcpy(
        out->hops,
        build.hops,
        static_cast<size_t>(build.hopCount) * sizeof(QuantapSpectrumGatherHop));
    out->dspLive = build.dspLive;
    out->abLive = build.abLive;
    out->dspCopyFrames = build.dspCopyFrames;
    out->dspCopyRate = build.dspCopyRate;
    out->dspPipeRate = build.dspPipeRate;
    out->samePCMMixFrames = build.samePCMMixFrames;
    out->samePCMMixRate = build.samePCMMixRate;
    out->samePCMMixFFT = build.samePCMMixFFT;
    out->shapedPipeFrames = build.shapedPipeFrames;
    out->tapFrames = build.tapFrames;
    out->tapRate = build.tapRate;
    out->tapSeq = build.tapSeq;
    out->sourceOutBits = build.sourceOutBits;
    out->contentSourceFrames = build.contentStamp;
    out->contentSourceRate = build.contentRate;
    out->lastTapSeq = state->lastTapSeq;
    out->lastDSPSeq = state->lastDSPSeq;
    out->lastShapedSeq = state->lastShapedSeq;
    out->lastDSPBSeq = state->lastDSPBSeq;
    out->lastHoldSeq = state->lastHoldSeq;
    out->lastToneSeq = state->lastToneSeq;
    out->lastSoloSeq = state->lastSoloSeq;
    out->lastZOHFrames = state->lastZOHFrames;
    out->lastZOHRate = state->lastZOHRate;
    out->lastDSPNativeFrames = state->lastDSPNativeFrames;
    out->lastDSPNativeRate = state->lastDSPNativeRate;
}

void appendShapedHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
void appendDSPHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
void appendCompareHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
void appendHoldHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
/// Tone: the Source window (same end stamp, frames, FFT) from the post-PEQ ring.
void appendToneHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
void appendSoloHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);
void appendTapHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build);

} // namespace SpectrumPumpGather

namespace VUMeterGather {

void alignOutGain(
    QuantapVUMeterStore* store,
    uint64_t nowNs,
    uint64_t delayNs,
    int active,
    float inL,
    float inR,
    float* outL,
    float* outR);

} // namespace VUMeterGather
