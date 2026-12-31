#include "DACDeadlineInternal.hpp"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "AudioTimingAcc.hpp"
#include "GridHuntListen.h"
#include "LockFreePCMRingBuffer.hpp"
#include "PCMRateConverter.h"
#include "PolicyTables.h"
#include "QuantapAtomic.h"
#include "QuantapNow.h"
#include "QuantapRTLog.h"
#include "SpectrumFFT.h"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"

extern "C" int quantap_dac_underrun_streak_counts(int streak) {
    return streak >= kUnderrunBadgeStreak ? 1 : 0;
}

namespace {

bool spliceFormatOf(const Transport& t, quantap::pcm::SpliceFormat& f) QUANTAP_RT {
    const int bpf = std::max(t.bytesPerFrame, 1);
    const int pipe = bpf / 2;
    if (pipe < 2 || pipe > 4 || pipe * 2 != bpf) return false;
    f = quantap::pcm::SpliceFormat{2, pipe, 0};
    return true;
}

struct DACRenderNote {
    QuantapDACDeadline* deadline;
    UInt32 inFrames;
    uint64_t t0;
    ~DACRenderNote() QUANTAP_RT {
        if (__builtin_expect(gQuantapAudioSignpostsOptIn, 0)) quantap_signpost_dac_end();
        const uint64_t t1 = quantap_now_ns();
        const Transport& tr = deadline->transport;
        const uint64_t renderNs = t1 >= t0 ? t1 - t0 : 0;
        const uint64_t period = quantap_timing_period_ns((int)inFrames, tr.sampleRate);
        int64_t avail = 0;
        int sampledQ = 0;
        const QuantapDACStatus& st = deadline->status.writerView();
        if (deadline->callbacks > 0 && st.availFrames >= 0) {
            avail = st.availFrames;
            sampledQ = 1;
        }
        quantap_timing_note_single_stage(
            &deadline->timingDAC, t1, period, (int)inFrames, kTStDACRender, renderNs, avail, sampledQ);
    }
};

struct ClaimGuard {
    LockFreePCMRingBuffer* ring = nullptr;
    LockFreePCMRingBuffer::ReadSpans spans{};
    ~ClaimGuard() QUANTAP_RT { release(); }
    void release() QUANTAP_RT {
        if (ring != nullptr && spans.total > 0) {
            ring->finishRead(spans);
            spans.total = 0;
        }
    }
};

int selectPlaceDirect(
    const Transport& t,
    const AudioBufferList* abl,
    float gainStart,
    float gainEnd,
    bool panActive) QUANTAP_RT {
    if (panActive) {
        return 0;
    }
    const int devBuffers = abl != nullptr ? (int)abl->mNumberBuffers : 0;
    const int devChannels =
        abl != nullptr && abl->mNumberBuffers > 0 ? (int)abl->mBuffers[0].mNumberChannels : 0;
    const int pipeBPS = std::max(t.bytesPerFrame, 1) / std::max(t.channels, 1);
    if (quantap_unity_copies_packed_bytes(pipeBPS, t.containerBytes, t.bits) == 0) {
        return 0;
    }
    return quantap_dac_ring_places_in_device(
        t.clientIsFloat,
        t.channels,
        t.bytesPerFrame,
        t.containerBytes,
        gainStart,
        gainEnd,
        devBuffers,
        devChannels);
}

int readRingIntoPlaceOrClaim(
    LockFreePCMRingBuffer* ring,
    int place,
    uint8_t* packed,
    ClaimGuard& claimGuard,
    int bytes) QUANTAP_RT {
    if (place != 0) {
        return (int)ring->read(packed, (size_t)bytes);
    }
    return (int)ring->claimRead((size_t)bytes, claimGuard.spans);
}

bool sliceIsSilent(
    int place,
    const uint8_t* packed,
    const ClaimGuard& claimGuard,
    int bytes) QUANTAP_RT {
    if (place != 0) {
        return packedSilence(packed, bytes);
    }
    bool silentSpans = claimGuard.spans.firstBytes == 0 ||
                       packedSilence(claimGuard.spans.first, (int)claimGuard.spans.firstBytes);
    if (silentSpans && claimGuard.spans.secondBytes > 0) {
        silentSpans = packedSilence(claimGuard.spans.second, (int)claimGuard.spans.secondBytes);
    }
    return silentSpans;
}

void startGapFadeInRT(QuantapDACDeadline& d, double sampleRate, int frames, float& gainStart, float& gainEnd) QUANTAP_RT {
    if (d.beginGapFadeIn(sampleRate)) {
        if (d.fadeFramesTotal > 0) {
            d.outputGain = gainStart;
            d.fadeFrom = gainStart;
            d.fadeFramesLeft = d.fadeFramesTotal;
            d.applyFadeSlice(frames);
        } else {
            gainStart = d.outputGain;
        }
        gainEnd = d.outputGain;
        d.gapFullFrames = 0;
    }
}

int renderPrerollRT(
    QuantapDACDeadline& d,
    const Transport& t,
    int place,
    uint8_t* packed,
    ClaimGuard& claimGuard,
    int frames,
    int bpf,
    int want,
    int openLeadBytes,
    int avail,
    uint64_t outNs,
    bool& spliced,
    float& gainStart,
    float& gainEnd) QUANTAP_RT {
    // Leave lead unread; require armPlayable cushion past lead before opening preroll.
    int armPlayable = want;
    if (t.egressLeadFrames > 0 && t.prerollPlayableBytes > armPlayable) {
        armPlayable = t.prerollPlayableBytes;
    }
    if (d.underrunRecovering) {
        const int cap = (int)t.ring->capacity();
        const int maxAboveLead = cap > openLeadBytes ? (cap - openLeadBytes) / 2 : want;
        const int recoveryPlayable = std::min(want * 4, std::max(maxAboveLead, want));
        if (recoveryPlayable > armPlayable) {
            armPlayable = recoveryPlayable;
        }
    }
    if (avail <= openLeadBytes || avail - openLeadBytes < armPlayable) {
        return 0;
    }
    d.preRollMet = 1;
    d.underrunRecovering = false;
    const int got = readRingIntoPlaceOrClaim(t.ring, place, packed, claimGuard, want);
    quantap_timing_e2e_dac_read(t.ring, (size_t)got, bpf, t.sampleRate, outNs);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play first-audio hz=%.0f frames=%d", t.sampleRate, got / bpf);
    d.underrunStreak = 0;
    d.spliceResume = false;
    spliced = false;
    if (d.gapFading && !t.usbPassthrough && want > 0 && got >= want && t.egressAccepting &&
        !sliceIsSilent(place, packed, claimGuard, got)) {
        startGapFadeInRT(d, t.sampleRate, frames, gainStart, gainEnd);
    }
    return got;
}

int renderSteadyReadRT(
    QuantapDACDeadline& d,
    const Transport& t,
    int place,
    uint8_t* packed,
    ClaimGuard& claimGuard,
    int frames,
    int bpf,
    int want,
    int openLead,
    int avail,
    uint64_t outNs,
    float& gainStart,
    float& gainEnd) QUANTAP_RT {
    const int readable = avail - openLead * bpf;
    int got = 0;
    if (readable > 0) {
        const int toRead = want < readable ? want : readable;
        got = readRingIntoPlaceOrClaim(t.ring, place, packed, claimGuard, toRead);
        quantap_timing_e2e_dac_read(t.ring, (size_t)got, bpf, t.sampleRate, outNs);
    }
    if (got < want) {
        d.underrunStreak += 1;
        if (quantap_dac_underrun_streak_counts(d.underrunStreak) != 0) {
            quantap_timing_note_underrun();
        }
    } else {
        d.underrunStreak = 0;
    }
    const int fullSlice = want > 0 && got >= want;
    const int gotFrames = bpf > 0 ? got / bpf : 0;
    const int packedSilent =
        (d.gapFading && !t.usbPassthrough && fullSlice) ? (sliceIsSilent(place, packed, claimGuard, got) ? 1 : 0) : 0;
    const int actionFade = d.preRollMet && frames > 0 && gotFrames < frames && d.underrunStreak >= kUnderrunStreak;
    if (packedSilent || got < want)
        d.gapFullFrames = 0;
    else if (d.gapFading)
        d.gapFullFrames += gotFrames;
    // Fade on live TAP starve; short hitches stay under kUnderrunStreak (3).
    if (actionFade && !t.usbPassthrough) {
        const int taper = gotFrames > 0 && gotFrames < frames;
        const int started = d.beginGapFadeOut(t.sampleRate) ? 1 : 0;
        if (taper && d.fadeFramesTotal > 0) {
            d.outputGain = gainStart;
            d.fadeFrom = gainStart;
            d.fadeTo = 0;
            const int apply = std::max(gotFrames, 1);
            d.fadeFramesTotal = apply;
            d.fadeFramesLeft = apply;
            d.applyFadeSlice(apply);
            gainEnd = d.outputGain;
        } else if (started) {
            if (d.fadeFramesTotal > 0) {
                d.outputGain = gainStart;
                d.fadeFrom = gainStart;
                d.fadeFramesLeft = d.fadeFramesTotal;
                d.applyFadeSlice(frames);
            } else {
                gainStart = d.outputGain;
            }
            gainEnd = d.outputGain;
        }
    }
    if (t.egressLeadFrames > 0 && readable <= 0 && d.underrunStreak >= kUnderrunStreak &&
        (t.usbPassthrough || !d.gapFading || !std::isfinite(d.outputGain) || d.outputGain <= 0.0005f)) {
        d.underrunRecovering = true;
        d.preRollMet = 0;
        d.underrunStreak = 0;
    }
    if (!t.usbPassthrough && fullSlice && !packedSilent && t.egressAccepting && d.gapFading && d.gapFullFrames >= 1) {
        startGapFadeInRT(d, t.sampleRate, frames, gainStart, gainEnd);
    }
    return got;
}

int prepareFillSourceRT(
    QuantapDACDeadline& d,
    const Transport& t,
    int place,
    uint8_t* packed,
    ClaimGuard& claimGuard,
    int frames,
    int got,
    int gotFrames,
    bool spliced,
    const uint8_t** outFillSrc) QUANTAP_RT {
    if (place != 0) {
        *outFillSrc = packed;
        return d.spliceRead(t, frames, gotFrames, spliced, packed);
    }
    quantap::pcm::SpliceFormat sf{};
    const bool canSplice = !t.usbPassthrough && spliceFormatOf(t, sf);
    const bool needsSpliceWrite =
        canSplice && (gotFrames < frames || ((spliced || d.spliceResume) && !d.gateFadeIn));
    if (got > 0 && claimGuard.spans.secondBytes == 0 && !needsSpliceWrite) {
        *outFillSrc = claimGuard.spans.first;
        if (canSplice) {
            quantap::pcm::spliceCaptureLast(*outFillSrc, gotFrames, sf, d.spliceLast);
            d.spliceResume = false;
        }
        return gotFrames;
    }
    if (claimGuard.spans.total > 0) {
        std::memcpy(packed, claimGuard.spans.first, claimGuard.spans.firstBytes);
        if (claimGuard.spans.secondBytes > 0) {
            std::memcpy(
                packed + claimGuard.spans.firstBytes,
                claimGuard.spans.second,
                claimGuard.spans.secondBytes);
        }
        claimGuard.release();
    }
    *outFillSrc = packed;
    return d.spliceRead(t, frames, gotFrames, spliced, packed);
}

} // namespace

OSStatus QuantapDACDeadline::render(AudioBufferList* abl, UInt32 inFrames, uint64_t outNs) QUANTAP_RT {
    const uint64_t t0 = quantap_now_ns();
    if (__builtin_expect(gQuantapAudioSignpostsOptIn, 0)) quantap_signpost_dac_begin();
    DACRenderNote note{this, inFrames, t0};
    consumePrerollReset();
    const Transport& t = loadTransport();
    applyGainCommands(!t.usbPassthrough);
    if ((t.usbPassthrough & quantapDACTransportPassDoP) != 0) {
        const float target = fadeFramesTotal > 0 ? fadeTo : outputGain;
        outputGain = (target > 0.5f) ? 1.0f : 0.0f;
        fadeFrom = outputGain;
        fadeTo = outputGain;
        fadeFramesTotal = 0;
        fadeFramesLeft = 0;
        if (renderedSeq.load(std::memory_order_relaxed) != activeRenderSeq) {
            renderedSeq.store(activeRenderSeq, std::memory_order_release);
        }
        clearGap();
    } else if (t.usbPassthrough && (gapFading || gapRestoreGain > kGainSilent)) {
        outputGain = 1.f;
        fadeFrom = 1.f;
        fadeTo = 1.f;
        fadeFramesTotal = 0;
        fadeFramesLeft = 0;
        clearGap();
    }
    const int bps = t.clientIsFloat ? (int)sizeof(float) : std::max(t.containerBytes, 1);
    const int frames = renderBound((int)inFrames, abl, bps);
    float gainStart = outputGain;
    // Advance fade even when gated so it does not resume stale.
    applyFadeSlice(frames);
    float gainEnd = outputGain;
    // Hunt without proven lock: decay to zero and drop ring so lock does not play stale audio.
    if (quantap_audio_hunt_egress_gated()) {
        if (t.ring != nullptr) t.ring->drop(t.ring->availableBytes());
        return gateOut(abl, frames, t, quantapDACStatusHuntGated, gainStart, gainEnd);
    }
    if (!t.live || !t.egressAccepting || !t.ring || scratch == nullptr) {
        const int why = !t.live              ? quantapDACStatusNotLive
                        : !t.egressAccepting ? quantapDACStatusEgressClosed
                                             : quantapDACStatusNoRing;
        return gateOut(abl, frames, t, why, gainStart, gainEnd);
    }
    const int bpf = std::max(t.bytesPerFrame, 1);
    if (frames < 0 || frames > scratchBytes / bpf) return silentOut(abl, frames, t, quantapDACStatusOversize);
    const int want = frames * bpf;
    const int32_t softBal = std::clamp(softBalance.load(std::memory_order_acquire), -50, 50);
    const bool panActive = t.usbPassthrough == 0 &&
                           (softBal != 0 || renderedPanL != 1.0 || renderedPanR != 1.0);
    const int place = selectPlaceDirect(t, abl, gainStart, gainEnd, panActive);
    uint8_t* packed = scratch.get();
    if (place != 0 && abl != nullptr && abl->mBuffers[0].mData != nullptr) {
        packed = static_cast<uint8_t*>(abl->mBuffers[0].mData);
    }
    ClaimGuard claimGuard{t.ring};
    const int openLead = dacReadLeadFrames(t.egressLeadFrames, t.sampleRate, frames);
    const int openLeadBytes = openLead * bpf;
    t.ring->setConsumerFloor(quantap_ring_consumer_floor_frames(openLead, frames) * bpf);
    bool spliced = t.ring->takeDiscontinuity();
    const int avail = (int)t.ring->availableBytes();
    if (t.egressLeadFrames > 0 && avail == 0) {
        if (preRollMet != 0 && underrunStreak >= kUnderrunStreak) underrunRecovering = true;
        preRollMet = 0;
    }
    const int got = !preRollMet
                        ? renderPrerollRT(*this, t, place, packed, claimGuard, frames, bpf, want, openLeadBytes, avail, outNs, spliced, gainStart, gainEnd)
                        : renderSteadyReadRT(*this, t, place, packed, claimGuard, frames, bpf, want, openLead, avail, outNs, gainStart, gainEnd);
    const int gotFrames = bpf > 0 ? got / bpf : 0;
    if (gotFrames > 0 && gateFadeIn && !t.usbPassthrough) {
        if (quantap::pcm::spliceFadeRemoved()) {
            gateFadeIn = false;
        } else if (beginGateFadeIn(2 * quantap::pcm::spliceRampFrames(t.sampleRate))) {
            spliceResume = false;
            spliced = false;
            gainStart = outputGain;
            applyFadeSlice(frames);
            gainEnd = outputGain;
        }
    }
    const uint8_t* fillSrc = packed;
    const int fillFrames = prepareFillSourceRT(*this, t, place, packed, claimGuard, frames, got, gotFrames, spliced, &fillSrc);
    Peaks peaks = fillOut(abl, frames, fillFrames, t, gainStart, gainEnd, fillSrc, softBal);
    claimGuard.release();
    notePeaks(peaks.l, peaks.r);
    publishSnap();
    const int why = !preRollMet           ? quantapDACStatusPreroll
                    : gotFrames >= frames ? quantapDACStatusPlayed
                                          : quantapDACStatusShort;
    const int remainingFrames = std::max(avail - got, 0) / bpf;
    noteStatus(t, why, frames, gotFrames, openLead, t0, remainingFrames);
    return noErr;
}

Peaks QuantapDACDeadline::fillOut(
    AudioBufferList* abl,
    int frames,
    int fillFrames,
    const Transport& t,
    float gainStart,
    float gainEnd,
    const uint8_t* packed,
    int32_t softBal) QUANTAP_RT {
    const int pipeBPS = std::max(t.bytesPerFrame, 1) / std::max(t.channels, 1);
    double panStartL = 1.0;
    double panEndL = 1.0;
    double panStartR = 1.0;
    double panEndR = 1.0;
    if (t.usbPassthrough != 0) {
        renderedPanL = 1.0;
        renderedPanR = 1.0;
        panPrimed = true;
    } else {
        const int32_t bal = std::clamp(softBal, -50, 50);
        const double targetL = bal > 0 ? (1.0 - static_cast<double>(bal) / 50.0) : 1.0;
        const double targetR = bal < 0 ? (1.0 + static_cast<double>(bal) / 50.0) : 1.0;
        if (!panPrimed || (gainStart <= kGainSilent && gainEnd <= kGainSilent)) {
            renderedPanL = targetL;
            renderedPanR = targetR;
            panPrimed = true;
        }
        panStartL = renderedPanL;
        panStartR = renderedPanR;
        const double sr = t.sampleRate > 0.0 ? t.sampleRate : kPCMRate48000;
        const double maxStep = std::max(frames, 1) / std::max(0.015 * sr, 1.0);
        auto stepToward = [&](double cur, double target) {
            const double diff = target - cur;
            if (std::fabs(diff) <= maxStep) return target;
            return cur + (diff > 0.0 ? maxStep : -maxStep);
        };
        panEndL = stepToward(panStartL, targetL);
        panEndR = stepToward(panStartR, targetR);
        renderedPanL = panEndL;
        renderedPanR = panEndR;
    }
    if (!t.clientIsFloat) {
        dither.sampleRate = t.sampleRate;
        dither.bypassDither = (t.usbPassthrough & quantapDACTransportPassDoP) != 0;
        dither.panStartL = panStartL;
        dither.panStartR = panStartR;
        dither.panL = panEndL;
        dither.panR = panEndR;
        dither.panRamping = (panStartL != panEndL || panStartR != panEndR);
        return fillInteger(
            abl, packed, frames, fillFrames, pipeBPS, t.channels,
            t.containerBytes, t.bits, t.alignedHigh,
            gainStart, gainEnd, dither);
    }
    return fillFloat(
        abl, packed, frames, fillFrames, pipeBPS, t.channels, gainStart, gainEnd,
        panStartL, panEndL, panStartR, panEndR);
}

OSStatus QuantapDACDeadline::gateOut(
    AudioBufferList* abl, int frames, const Transport& t, int reason, float gainStart, float gainEnd) QUANTAP_RT {
    quantap::pcm::SpliceFormat f;
    const bool hot = spliceLast[0] != 0.0 || spliceLast[1] != 0.0;
    const bool audible = gainStart > kGainSilent || gainEnd > kGainSilent;
    const bool fits = scratch != nullptr && frames > 0 && (long long)frames * std::max(t.bytesPerFrame, 1) <= scratchBytes;
    if (t.usbPassthrough || !hot || !audible || !fits || !spliceFormatOf(t, f)) {
        spliceLast[0] = spliceLast[1] = 0;
        return silentOut(abl, frames, t, reason);
    }
    const int decayRamp = quantap::pcm::spliceFadeRemoved() ? 0 : 2 * quantap::pcm::spliceRampFrames(t.sampleRate);
    quantap::pcm::spliceDecay(scratch.get(), frames, f, spliceLast, decayRamp);
    spliceLast[0] = spliceLast[1] = 0;
    spliceResume = true;
    gateFadeIn = true;
    const Peaks peaks = fillOut(abl, frames, frames, t, gainStart, gainEnd, scratch.get());
    notePeaks(peaks.l, peaks.r);
    publishSnap();
    noteStatus(t, reason, frames, 0, -1);
    return noErr;
}

int QuantapDACDeadline::spliceRead(
    const Transport& t, int frames, int gotFrames, bool spliced, uint8_t* packed) QUANTAP_RT {
    quantap::pcm::SpliceFormat f;
    if (t.usbPassthrough || packed == nullptr || !spliceFormatOf(t, f)) return gotFrames;
    const int ramp = quantap::pcm::spliceRampFrames(t.sampleRate);
    if (gotFrames > 0) {
        // Gain fade-in from 0 already hides the edge.
        if ((spliced || spliceResume) && !gateFadeIn && !quantap::pcm::spliceFadeRemoved()) {
            quantap::pcm::spliceDeclickHead(packed, gotFrames, f, spliceLast, ramp);
        }
        quantap::pcm::spliceCaptureLast(packed, gotFrames, f, spliceLast);
        spliceResume = false;
    }
    if (gotFrames >= frames) return gotFrames;
    spliceResume = true;
    if (spliceLast[0] == 0.0 && spliceLast[1] == 0.0) return gotFrames;
    uint8_t* tail = packed + (size_t)gotFrames * (size_t)(2 * f.bytes);
    quantap::pcm::spliceDecay(tail, frames - gotFrames, f, spliceLast, quantap::pcm::spliceFadeRemoved() ? 0 : ramp);
    spliceLast[0] = spliceLast[1] = 0;
    return frames;
}
