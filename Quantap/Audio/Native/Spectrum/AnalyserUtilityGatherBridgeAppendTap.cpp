#include "AnalyserUtilityGatherBridgeInternal.hpp"

#include <algorithm>

namespace SpectrumPumpGather {

void resetGatherCursors(SpectrumPumpGatherState* state) noexcept {
    if (state == nullptr) {
        return;
    }
    state->lastTapSeq = 0;
    state->lastDSPSeq = 0;
    state->lastDSPBSeq = 0;
    state->lastHoldSeq = 0;
    state->lastToneSeq = 0;
    state->lastSoloSeq = 0;
    state->lastShapedSeq = 0;
    state->lastZOHFrames = 0;
    state->lastZOHRate = 0;
    state->lastDSPNativeFrames = 0;
    state->lastDSPNativeRate = 0;
}

bool noteOverrun(
    SpectrumPumpGatherState* state, HopBuild* build, uint64_t asked, uint64_t got) noexcept {
    if (asked == 0 || got <= asked || build == nullptr) {
        return false;
    }
    resetGatherCursors(state);
    build->overrun = 1;
    build->hopCount = 0;
    return true;
}

/// Match Hold frame whose stamp equals `pipeEnd` stamp; correct once by stamp delta, else skip.
FeedEnd matchPipeStamp(
    const QuantapSpectrumRing* feed,
    uint64_t end,
    const QuantapSpectrumRing* pipeFeed,
    uint64_t pipeEnd) noexcept {
    FeedEnd out{};
    out.skip = 1;
    if (feed == nullptr || pipeFeed == nullptr || end == 0 || pipeEnd == 0) {
        return out;
    }
    const uint64_t want = ringStampAt(pipeFeed, pipeEnd);
    const uint64_t got = ringStampAt(feed, end);
    if (want == 0 || got == 0) {
        return out;
    }
    uint64_t fixed = end;
    if (want > got) {
        fixed = end + (want - got);
    } else if (got > want) {
        fixed = end > (got - want) ? end - (got - want) : 0;
    }
    if (fixed == 0 || fixed > ringPublishedCount(feed)) {
        return out;
    }
    if (fixed != end && ringStampAt(feed, fixed) != want) {
        return out;
    }
    out.end = fixed;
    out.skip = 0;
    return out;
}

FeedEnd endOnPipeStamp(
    const QuantapSpectrumRing* feed, const QuantapSpectrumRing* pipeFeed, uint64_t pipeEnd, int L) noexcept {
    FeedEnd out{};
    out.skip = 1;
    const uint64_t pipeHead = ringPublishedCount(pipeFeed);
    const uint64_t head = ringPublishedCount(feed);
    const uint64_t want = ringStampAt(pipeFeed, pipeEnd);
    if (feed == nullptr || want == 0 || head == 0 || pipeEnd > pipeHead) {
        return out;
    }
    // Same blocks/stamps: step back from B's head by A's lag + L * stamp delta.
    const auto pipeStamp = static_cast<int64_t>(quantap_spectrum_ring_published_source_cursor(pipeFeed));
    const auto headStamp = static_cast<int64_t>(quantap_spectrum_ring_published_source_cursor(feed));
    const int64_t back = static_cast<int64_t>(pipeHead - pipeEnd) + (headStamp - pipeStamp) * std::max(L, 1);
    if (back < 0 || static_cast<uint64_t>(back) >= head) {
        return out;
    }
    uint64_t end = head - static_cast<uint64_t>(back);
    const uint64_t got = ringStampAt(feed, end);
    if (got != want) {
        // A block one lane dropped sits between `end` and the head: correct once.
        const int64_t fixed = static_cast<int64_t>(end) +
                              (static_cast<int64_t>(want) - static_cast<int64_t>(got)) * std::max(L, 1);
        if (got == 0 || fixed <= 0 || static_cast<uint64_t>(fixed) > head ||
            ringStampAt(feed, static_cast<uint64_t>(fixed)) != want) {
            return out;
        }
        end = static_cast<uint64_t>(fixed);
    }
    out.end = end;
    out.skip = 0;
    return out;
}

PipeCursor sharedPipeCursor(const HopGates& gates, const HopBuild* build) noexcept {
    const auto& d = gates.decide;
    PipeCursor out{};
    if (d.hasShapedCursor == 0 && d.hasDSPCursor == 0) {
        return out;
    }
    out.feed = d.hasShapedCursor != 0 ? gates.shapedFeed : gates.dspFeed;
    out.end = (build != nullptr && build->shownPipeClamped != 0 && build->shownPipeEnd != 0)
                  ? build->shownPipeEnd
                  : (d.hasShapedCursor != 0 ? d.shapedCursor : d.dspCursor);
    return out;
}

FeedEnd feedCopyEnd(
    const HopGates& gates,
    const QuantapSpectrumRing* feed,
    bool pipeLagNeedsDSPOn,
    const HopBuild* build) noexcept {
    const auto& d = gates.decide;
    const int alignDelay = gates.holdOutputAligned != 0 ? 0 : d.tapDelayFrames;
    const int pipeLag = d.hasShapedCursor != 0 || d.hasDSPCursor != 0;
    const int dspGated = pipeLagNeedsDSPOn ? gates.dspOn : 1;
    // Hold shares the DSP block clock; TAP (cold start) does not.
    const bool lockstep = gates.dspOn != 0 && feed != nullptr && feed == gates.holdFeed;
    FeedEnd out{};
    if (pipeLag != 0 && dspGated != 0) {
        const PipeCursor pipe = sharedPipeCursor(gates, build);
        const uint64_t pipeEnd = pipe.end;
        const QuantapSpectrumRing* pipeFeed = pipe.feed;
        const int stride = quantap_spectrum_lrebin_stride(d.multiplier);
        out.end = quantap_spectrum_lrebin_hold_end_matching_pipe_lag(
            ringPublishedCount(feed),
            ringPublishedCount(pipeFeed),
            pipeEnd,
            stride,
            alignDelay);
        if (lockstep) {
            return matchPipeStamp(feed, out.end, pipeFeed, pipeEnd);
        }
        return out;
    }
    if (lockstep &&
        (ringPublishedCount(gates.dspFeed) > 0 || ringPublishedCount(gates.shapedFeed) > 0)) {
        // DSP is live but has no new hop: wait for it rather than show newest Hold.
        out.skip = 1;
        return out;
    }
    if (dspGated != 0 && alignDelay > 0) {
        const uint64_t head = ringPublishedCount(feed);
        const uint64_t delay = static_cast<uint64_t>(alignDelay);
        out.end = head > delay ? head - delay : 0;
    }
    return out;
}

/// Keep `maxFrames` ZOH frames ending `phase` samples before tail (aligns Hold to FIR peak).
int holdWindowForPhase(float* zoh, int frames, int phase, int maxFrames) noexcept {
    if (zoh == nullptr || frames <= 0 || phase <= 0 || maxFrames <= 0) {
        return frames;
    }
    const int endPos = frames > phase ? frames - phase : 0;
    const int start = endPos > maxFrames ? endPos - maxFrames : 0;
    const int kept = endPos - start;
    if (kept > 0 && start > 0) {
        std::memmove(zoh, zoh + static_cast<size_t>(start) * 2, static_cast<size_t>(kept) * 2 * sizeof(float));
    }
    return kept;
}

void appendTapHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr || gates.decide.tapReady == 0) {
        return;
    }
    float* const tapScratch = state->scratch[quantapSpectrumGatherScratchTap].data();
    const int tapFFT = gates.decide.tapPlan.fftSize;
    const QuantapSpectrumUsagePlan nativeTap =
        quantap_spectrum_usage_resolve(gates.decide.tapPlan.sampleRate);
    const int samePCMMixHop =
        gates.dspOn != 0 && gates.decide.tapPlan.live != 0 && nativeTap.live != 0 ? 1 : 0;
    const int stride = quantap_spectrum_lrebin_stride(gates.decide.multiplier);
    int wantFrames = tapFFT;
    if (samePCMMixHop != 0) {
        wantFrames = quantap_spectrum_lrebin_source_frames(tapFFT, stride) / stride;
    }
    const int gridBits = gates.sourceOutBits;

    // DSP on: Source is the FIR-delayed Hold window only (no decimated/undelayed stand-in).
    const int useAlignedHold =
        gates.dspOn != 0 && gates.holdOutputAligned != 0 && gates.decide.alignUsesHold != 0 ? 1 : 0;
    if (gates.dspOn != 0 && useAlignedHold == 0) {
        return;
    }

    const FeedEnd tapEnd = feedCopyEnd(gates, gates.tapFeed, true, build);
    if (tapEnd.skip != 0) {
        return;
    }
    CopyLatest tap = copyLatestRing(tapScratch, wantFrames, gates.tapFeed, tapEnd.end);
    if (noteOverrun(state, build, tapEnd.end, tap.seq)) {
        return;
    }
    if (tap.frames > 0) {
        quantap_spectrum_grid_quantize_interleaved(tapScratch, tap.frames, gridBits);
    }
    build->tapFrames = tap.frames;
    build->tapRate = tap.sampleRate;
    build->tapSeq = tap.seq;
    build->sourceOutBits = gridBits;
    if (tap.frames <= 0) {
        return;
    }
    build->contentStamp = ringStampAt(gates.tapFeed, tap.seq);
    build->contentRate = tap.sampleRate;
    const int meterFrames =
        quantap_spectrum_meter_span_frames(state->lastTapSeq, tap.seq, tap.frames);
    state->lastTapSeq = tap.seq;
    QuantapSpectrumGatherHop hop{};
    hop.job = quantapSpectrumGatherJobTap;
    hop.frames = tap.frames;
    hop.sampleRate = tap.sampleRate;
    hop.fftSize = gates.decide.tapPlan.fftSize;
    hop.work = pushWork(quantapSpectrumGatherJobTap);
    hop.meterFrames = meterFrames;
    hop.gridBits = gridBits;
    hop.scratchID = quantapSpectrumGatherScratchTap;
    pushHop(build, hop);
}

void appendToneHop(const HopGates& gates, SpectrumPumpGatherState* state, HopBuild* build) {
    if (state == nullptr || build == nullptr) {
        return;
    }
    // PEQ runs only inside the DSP block: with DSP off there is no Tone.
    if (gates.dspOn == 0 || gates.toneFeed == nullptr) {
        state->lastToneSeq = 0;
        return;
    }
    // Tone rides Source: only on a tick that published the Hold-aligned Source.
    if (build->tapFrames <= 0 || build->tapSeq == 0 || gates.holdOutputAligned == 0) {
        return;
    }
    // Same blocks/stamps as Hold while PEQ runs; skip if PEQ off or stale.
    const FeedEnd end = endOnPipeStamp(gates.toneFeed, gates.tapFeed, build->tapSeq, 1);
    float* const scratch = state->scratch[quantapSpectrumGatherScratchTone].data();
    if (end.skip != 0) {
        state->lastToneSeq = 0;
        return;
    }
    const CopyLatest tone = copyLatestRing(scratch, build->tapFrames, gates.toneFeed, end.end);
    if (tone.frames != build->tapFrames || tone.seq != end.end) {
        state->lastToneSeq = 0;
        return;
    }
    quantap_spectrum_grid_quantize_interleaved(scratch, tone.frames, build->sourceOutBits);
    state->lastToneSeq = tone.seq;
    QuantapSpectrumGatherHop hop = makeFFTOnlyHop(
        quantapSpectrumGatherJobTone,
        tone.frames,
        tone.sampleRate,
        gates.decide.tapPlan.fftSize,
        quantapSpectrumGatherScratchTone);
    hop.gridBits = build->sourceOutBits;
    pushHop(build, hop);
}

} // namespace SpectrumPumpGather
