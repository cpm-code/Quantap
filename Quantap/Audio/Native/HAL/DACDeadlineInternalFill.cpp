#include "DACDeadlineInternal.hpp"
#include "DACDeadlineInternalFillRamp.hpp"
#include "DACDeadlineInternalFillSoftVol.hpp"
#include "DACDeadlineInternalFillUnityWiden.hpp"
#include "QuantapStereoInt24.hpp"
#include <arm_neon.h>
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"
#include "AudioTimingAcc.hpp"
#include "QuantapNow.h"

Peaks fillFloat(
    AudioBufferList* abl,
    const uint8_t* packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int channels,
    float gain,
    float gainEnd,
    double panStartL,
    double panEndL,
    double panStartR,
    double panEndR) {
    const FillBounds lim = fillBounds(frames, gotFrames, pipeBPS);
    const int n = lim.frames;
    const int got = lim.got;
    pipeBPS = lim.pipeBPS;
    if (n <= 0) return {0, 0};
    const auto [from, to] = fillGainSpan(gain, gainEnd);
    int bits = 8 * pipeBPS;
    double inv = 1.0 / std::ldexp(1.0, bits - 1);
    int ch = std::max(channels, 1);
    int32_t peakL = 0, peakR = 0;
    auto word = [&](int frame, int channel) -> int32_t {
        const uint8_t* p = packed + (frame * ch + channel) * pipeBPS;
        return sampleWord(p, 0, 0, pipeBPS);
    };
    if (from <= 0 && to <= 0) {
        return fillMutePeaks(abl, n, packed, got, pipeBPS, ch);
    }
    const int rampFrames = (got < n && from > 0.0 && to <= 0.0) ? std::max(got, 1) : n;
    const bool constantGain = from == to;
    const bool panRamping = panStartL != panEndL || panStartR != panEndR;
    const fill_float_ramp::PanSpan pan{panStartL, panEndL, panStartR, panEndR};
    double scale = from * inv;
    bool planar = abl && abl->mNumberBuffers >= 2 && abl->mBuffers[0].mNumberChannels == 1;
    if (planar && abl->mBuffers[0].mData && abl->mBuffers[1].mData) {
        auto* left = (float*)abl->mBuffers[0].mData;
        auto* right = (float*)abl->mBuffers[1].mData;
        const bool wideBPS = pipeBPS == 2 || pipeBPS == 3 || pipeBPS == 4;
        if (!panRamping && constantGain && ch == 2 && wideBPS) {
            fill_float_const::convertPlanar(
                left, right, packed, got, pipeBPS, scale * panEndL, scale * panEndR, peakL, peakR);
        } else if (ch == 2 && wideBPS) {
            fill_float_ramp::rampPlanarStereo(left, right, packed, got, rampFrames, pipeBPS, from, to, inv, pan, peakL, peakR);
        } else if (ch == 1 && wideBPS) {
            fill_float_ramp::rampPlanarMono(left, right, packed, got, rampFrames, pipeBPS, from, to, inv, pan, peakL, peakR);
        } else {
            for (int i = 0; i < got; i++) {
                int32_t l = word(i, 0);
                int32_t r = ch > 1 ? word(i, 1) : l;
                peakL = std::max(peakL, magnitude(l));
                peakR = std::max(peakR, magnitude(r));
                const double g = (constantGain ? from : gainAt(from, to, rampFrames, i)) * inv;
                const double pL = panRamping ? gainAt(panStartL, panEndL, rampFrames, i) : panEndL;
                const double pR = panRamping ? gainAt(panStartR, panEndR, rampFrames, i) : panEndR;
                left[i] = (float)((double)l * (g * pL));
                right[i] = (float)((double)r * (g * pR));
            }
        }
        if (got < n) {
            memset(left + got, 0, (size_t)(n - got) * sizeof(float));
            memset(right + got, 0, (size_t)(n - got) * sizeof(float));
        }
        silenceBuffersFrom(abl, 2);
        return {peakScale(peakL, pipeBPS), peakScale(peakR, pipeBPS)};
    }
    if (!abl || abl->mNumberBuffers < 1 || !abl->mBuffers[0].mData) return {0, 0};
    auto* interleaved = (float*)abl->mBuffers[0].mData;
    int outCh = std::max((int)abl->mBuffers[0].mNumberChannels, 1);
    silenceBuffersFrom(abl, 1);
    const bool wideBPS = pipeBPS == 2 || pipeBPS == 3 || pipeBPS == 4;
    if (!panRamping && constantGain && ch == 2 && outCh == 2 && wideBPS) {
        fill_float_const::convertInterleaved(
            interleaved, packed, got, pipeBPS, scale * panEndL, scale * panEndR, peakL, peakR);
    } else if (ch == 2 && outCh == 2 && wideBPS) {
        fill_float_ramp::rampInterleavedStereo(interleaved, packed, got, rampFrames, pipeBPS, from, to, inv, pan, peakL, peakR);
    } else if (ch == 1 && (outCh == 1 || outCh == 2) && wideBPS) {
        fill_float_ramp::rampInterleavedMono(interleaved, outCh, packed, got, rampFrames, pipeBPS, from, to, inv, pan, peakL, peakR);
    } else if (wideBPS && outCh >= 2 && (ch == 1 || ch == 2)) {
        fill_float_ramp::rampInterleavedWide(interleaved, outCh, ch, packed, got, rampFrames, pipeBPS, from, to, inv, pan, peakL, peakR);
    } else {
        for (int i = 0; i < got; i++) {
            const double g = (constantGain ? from : gainAt(from, to, rampFrames, i)) * inv;
            const double pL = panRamping ? gainAt(panStartL, panEndL, rampFrames, i) : panEndL;
            const double pR = panRamping ? gainAt(panStartR, panEndR, rampFrames, i) : panEndR;
            int32_t l = word(i, 0);
            int32_t r = ch > 1 ? word(i, 1) : l;
            peakL = std::max(peakL, magnitude(l));
            peakR = std::max(peakR, magnitude(r));
            float* frame = interleaved + i * outCh;
            frame[0] = (float)((double)l * (g * pL));
            if (outCh >= 2) frame[1] = (float)((double)r * (g * pR));
            for (int c = 2; c < outCh; c++) frame[c] = 0.0f;
        }
    }
    if (got < n) memset(interleaved + got * outCh, 0, (size_t)(n - got) * (size_t)outCh * sizeof(float));
    return {peakScale(peakL, pipeBPS), peakScale(peakR, pipeBPS)};
}

Peaks fillInteger(
    AudioBufferList* abl,
    const uint8_t* packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int containerBytes,
    int bits,
    int alignedHigh,
    float gain,
    float gainEnd,
    Dither& dither) {
    return fillInteger(
        abl, packed, frames, gotFrames, pipeBPS, 2, containerBytes, bits, alignedHigh, gain, gainEnd, dither);
}

namespace {

void fillIntegerInterleavedRT(
    AudioBufferList* abl,
    const uint8_t* packed,
    int n,
    int got,
    int pipeBPS,
    int inCh,
    int containerBytes,
    int bits,
    int alignedHigh,
    const Grid& grid,
    double base,
    double from,
    double to,
    int rampFrames,
    bool unity,
    Dither& dither,
    int32_t& peakL,
    int32_t& peakR) QUANTAP_RT {
    auto* interleaved = (uint8_t*)abl->mBuffers[0].mData;
    const int ch = std::max((int)abl->mBuffers[0].mNumberChannels, 1);
    silenceBuffersFrom(abl, 1);
    const int stride = containerBytes * ch;
    if (inCh == 2 && unity && unityByteCopy(pipeBPS, containerBytes, bits) && ch == 2) {
        const int bytes = got * pipeBPS * 2;
        if (interleaved != packed) memcpy(interleaved, packed, (size_t)bytes);
        scanPackedPeaks(packed, got, pipeBPS, 2, peakL, peakR);
    } else if (inCh == 2 && ch == 2 && unity && fill_unity_widen::canUnityWidenPipe16(pipeBPS, containerBytes, bits, alignedHigh)) {
        tryUnityWidenPipe16Interleaved(
            packed, interleaved, got, containerBytes, containerBytes == 3 ? 8 : 16, peakL, peakR);
    } else if (inCh == 2 && ch == 2 && unity && fill_unity_widen::canUnityWidenPipe24(pipeBPS, containerBytes, bits)) {
        tryUnityWidenPipe24Interleaved(
            packed, interleaved, got, bits != 24 || alignedHigh, peakL, peakR);
    } else if (inCh == 2 && ch == 2 && !unity && fill_soft_vol::trySoftVolumeInterleaved(packed, interleaved, got, rampFrames, pipeBPS, containerBytes, grid, base, from, to, dither, peakL, peakR)) {
    } else {
        const bool usePsycho16 = quantap::Psycho16Shaper::supportedFor(grid.bits, dither.sampleRate);
        const bool panRamping = dither.panRamping;
        const double panStartL = panRamping ? dither.panStartL : dither.panL;
        const double panStartR = panRamping ? dither.panStartR : dither.panR;
        for (int i = 0; i < got; i++) {
            const uint8_t* f = packed + (size_t)i * (size_t)(inCh * pipeBPS);
            const int32_t l = sampleWord(f, 0, 0, pipeBPS);
            const int32_t r = inCh > 1 ? sampleWord(f, 0, 1, pipeBPS) : l;
            peakL = std::max(peakL, magnitude(l));
            peakR = std::max(peakR, magnitude(r));
            const double scale = base * gainAt(from, to, rampFrames, i);
            const double pL = panRamping ? gainAt(panStartL, dither.panL, rampFrames, i) : dither.panL;
            const double pR = panRamping ? gainAt(panStartR, dither.panR, rampFrames, i) : dither.panR;
            uint8_t* frame = interleaved + i * stride;
            auto put = [&](int32_t sample, uint8_t* dst, int channel, double chPan) {
                if (unity) {
                    writeUnity(sample, dst, containerBytes, bits, alignedHigh, pipeBPS);
                } else {
                    const double s = scale * chPan;
                    const int32_t word = usePsycho16
                                             ? dither.stepPsycho16(static_cast<double>(sample) * s, channel, grid.minV, grid.maxV, grid.shift)
                                             : softwareVolumeWord(sample, s, grid.bits, grid.shift, dither.next(channel));
                    writeWordBytes(word, dst, containerBytes);
                }
            };
            put(l, frame, 0, pL);
            if (ch >= 2) put(r, frame + containerBytes, 1, pR);
            if (ch > 2) memset(frame + 2 * containerBytes, 0, (size_t)(ch - 2) * (size_t)containerBytes);
        }
    }
    if (got < n) memset(interleaved + got * stride, 0, (size_t)(n - got) * (size_t)stride);
}

} // namespace

Peaks fillInteger(
    AudioBufferList* abl,
    const uint8_t* packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int channels,
    int containerBytes,
    int bits,
    int alignedHigh,
    float gain,
    float gainEnd,
    Dither& dither) {
    const FillBounds lim = fillBounds(frames, gotFrames, pipeBPS);
    const int n = lim.frames;
    const int got = lim.got;
    const int inCh = std::max(channels, 1);
    pipeBPS = lim.pipeBPS;
    if (n <= 0) return {0, 0};
    const auto [from, to] = fillGainSpan(gain, gainEnd);
    const int rampFrames = (got < n && from > 0.0 && to <= 0.0) ? std::max(got, 1) : n;
    if (from <= 0 && to <= 0) {
        dither.resetPsycho();
        return fillMutePeaks(abl, n, packed, got, pipeBPS, inCh);
    }
    const bool rawUnity = from == to && std::fabs(from - 1.0) < 0.0000001 &&
                          !dither.panRamping && dither.panL == 1.0 && dither.panR == 1.0;
    int32_t peakL = 0, peakR = 0;
    auto note = [&](int frame) {
        const uint8_t* f = packed + (size_t)frame * (size_t)(inCh * pipeBPS);
        const int32_t l = sampleWord(f, 0, 0, pipeBPS);
        const int32_t r = inCh > 1 ? sampleWord(f, 0, 1, pipeBPS) : l;
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        return std::pair<int32_t, int32_t>(l, r);
    };
    const bool planar = abl && abl->mNumberBuffers >= 2 && abl->mBuffers[0].mNumberChannels == 1;
    const Grid grid = gridOf(containerBytes, bits, alignedHigh);
    const bool ditherNarrowing = dither.shouldDitherUnityNarrowing(packed, got, inCh, pipeBPS, grid.bits);
    const bool unity = rawUnity && !ditherNarrowing;
    if (unity) dither.resetPsycho();
    const double base = softwareVolumeScale(1.0, pipeBPS, grid.bits);
    const bool usePsycho16 = quantap::Psycho16Shaper::supportedFor(grid.bits, dither.sampleRate);
    auto place = [&](int32_t sample, uint8_t* dest, int index, double scale, int channel) {
        uint8_t* p = dest + index * containerBytes;
        if (unity) {
            writeUnity(sample, p, containerBytes, bits, alignedHigh, pipeBPS);
        } else {
            const int32_t word = usePsycho16
                                     ? dither.stepPsycho16(static_cast<double>(sample) * scale, channel, grid.minV, grid.maxV, grid.shift)
                                     : softwareVolumeWord(sample, scale, grid.bits, grid.shift, dither.next(channel));
            writeWordBytes(word, p, containerBytes);
        }
    };
    if (planar && abl->mBuffers[0].mData && abl->mBuffers[1].mData) {
        auto* left = (uint8_t*)abl->mBuffers[0].mData;
        auto* right = (uint8_t*)abl->mBuffers[1].mData;
        if (inCh == 2 && unity && unityByteCopy(pipeBPS, containerBytes, bits)) {
            if (pipeBPS == 2) {
                deinterleavePlanarInt16RT(packed, left, right, got, peakL, peakR);
            } else if (pipeBPS == 4) {
                deinterleavePlanarInt32RT(packed, left, right, got, peakL, peakR);
            } else {
                deinterleavePlanarInt24RT(packed, left, right, got, peakL, peakR);
            }
        } else if (inCh == 2 && unity && fill_unity_widen::canUnityWidenPipe16(pipeBPS, containerBytes, bits, alignedHigh)) {
            tryUnityWidenPipe16Planar(
                packed, left, right, got, containerBytes, containerBytes == 3 ? 8 : 16, peakL, peakR);
        } else if (inCh == 2 && unity && fill_unity_widen::canUnityWidenPipe24(pipeBPS, containerBytes, bits)) {
            tryUnityWidenPipe24Planar(
                packed, left, right, got, bits != 24 || alignedHigh, peakL, peakR);
        } else if (inCh == 2 && !unity && fill_soft_vol::trySoftVolumePlanar(packed, left, right, got, rampFrames, pipeBPS, containerBytes, grid, base, from, to, dither, peakL, peakR)) {
        } else {
            const bool panRamping = dither.panRamping;
            const double panStartL = panRamping ? dither.panStartL : dither.panL;
            const double panStartR = panRamping ? dither.panStartR : dither.panR;
            for (int i = 0; i < got; i++) {
                const auto lr = note(i);
                const double scale = base * gainAt(from, to, rampFrames, i);
                const double pL = panRamping ? gainAt(panStartL, dither.panL, rampFrames, i) : dither.panL;
                const double pR = panRamping ? gainAt(panStartR, dither.panR, rampFrames, i) : dither.panR;
                place(lr.first, left, i, scale * pL, 0);
                place(lr.second, right, i, scale * pR, 1);
            }
        }
        if (got < n) {
            memset(left + got * containerBytes, 0, (size_t)(n - got) * (size_t)containerBytes);
            memset(right + got * containerBytes, 0, (size_t)(n - got) * (size_t)containerBytes);
        }
        silenceBuffersFrom(abl, 2);
        return {peakScale(peakL, pipeBPS), peakScale(peakR, pipeBPS)};
    }
    if (!abl || abl->mNumberBuffers < 1 || !abl->mBuffers[0].mData) return {0, 0};
    fillIntegerInterleavedRT(
        abl, packed, n, got, pipeBPS, inCh, containerBytes, bits, alignedHigh,
        grid, base, from, to, rampFrames, unity, dither, peakL, peakR);
    return {peakScale(peakL, pipeBPS), peakScale(peakR, pipeBPS)};
}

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
