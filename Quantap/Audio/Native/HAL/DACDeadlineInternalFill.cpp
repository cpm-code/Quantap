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
    float gainEnd) {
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
    bool constantGain = from == to;
    double scale = from * inv;
    bool planar = abl && abl->mNumberBuffers >= 2 && abl->mBuffers[0].mNumberChannels == 1;
    if (planar && abl->mBuffers[0].mData && abl->mBuffers[1].mData) {
        auto* left = (float*)abl->mBuffers[0].mData;
        auto* right = (float*)abl->mBuffers[1].mData;
        const bool wideBPS = pipeBPS == 2 || pipeBPS == 3 || pipeBPS == 4;
        if (constantGain && ch == 2 && wideBPS) {
            fill_float_const::convertPlanar(left, right, packed, got, pipeBPS, scale, peakL, peakR);
        } else if (!constantGain && ch == 2 && wideBPS) {
            fill_float_ramp::rampPlanarStereo(left, right, packed, got, rampFrames, pipeBPS, from, to, inv, peakL, peakR);
        } else if (ch == 1 && wideBPS) {
            fill_float_ramp::rampPlanarMono(left, right, packed, got, rampFrames, pipeBPS, from, to, inv, peakL, peakR);
        } else {
            for (int i = 0; i < got; i++) {
                int32_t l = word(i, 0);
                int32_t r = ch > 1 ? word(i, 1) : l;
                peakL = std::max(peakL, magnitude(l));
                peakR = std::max(peakR, magnitude(r));
                double g = constantGain ? from : gainAt(from, to, rampFrames, i);
                left[i] = (float)((double)l * (g * inv));
                right[i] = (float)((double)r * (g * inv));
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
    if (constantGain && ch == 2 && outCh == 2 && wideBPS) {
        fill_float_const::convertInterleaved(interleaved, packed, got, pipeBPS, scale, peakL, peakR);
    } else if (!constantGain && ch == 2 && outCh == 2 && wideBPS) {
        fill_float_ramp::rampInterleavedStereo(interleaved, packed, got, rampFrames, pipeBPS, from, to, inv, peakL, peakR);
    } else if (ch == 1 && (outCh == 1 || outCh == 2) && wideBPS) {
        fill_float_ramp::rampInterleavedMono(interleaved, outCh, packed, got, rampFrames, pipeBPS, from, to, inv, peakL, peakR);
    } else if (wideBPS && outCh >= 2 && (ch == 1 || ch == 2)) {
        fill_float_ramp::rampInterleavedWide(
            interleaved, outCh, ch, packed, got, rampFrames, pipeBPS, from, to, inv, peakL, peakR);
    } else {
        for (int i = 0; i < got; i++) {
            double g = constantGain ? from : gainAt(from, to, rampFrames, i);
            int32_t l = word(i, 0);
            int32_t r = ch > 1 ? word(i, 1) : l;
            peakL = std::max(peakL, magnitude(l));
            peakR = std::max(peakR, magnitude(r));
            float* frame = interleaved + i * outCh;
            frame[0] = (float)((double)l * (g * inv));
            if (outCh >= 2) frame[1] = (float)((double)r * (g * inv));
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
    bool silent = from <= 0 && to <= 0;
    bool unity = from == to && std::fabs(from - 1.0) < 0.0000001;
    int32_t peakL = 0, peakR = 0;
    auto note = [&](int frame) {
        const uint8_t* f = packed + (size_t)frame * (size_t)(inCh * pipeBPS);
        int32_t l = sampleWord(f, 0, 0, pipeBPS);
        int32_t r = inCh > 1 ? sampleWord(f, 0, 1, pipeBPS) : l;
        peakL = std::max(peakL, magnitude(l));
        peakR = std::max(peakR, magnitude(r));
        return std::pair<int32_t, int32_t>(l, r);
    };
    if (silent) {
        return fillMutePeaks(abl, n, packed, got, pipeBPS, inCh);
    }
    bool planar = abl && abl->mNumberBuffers >= 2 && abl->mBuffers[0].mNumberChannels == 1;
    Grid grid = gridOf(containerBytes, bits, alignedHigh);
    double base = softwareVolumeScale(1.0, pipeBPS, grid.bits);
    auto place = [&](int32_t sample, uint8_t* dest, int index, double scale, int channel) {
        uint8_t* p = dest + index * containerBytes;
        if (unity) {
            writeUnity(sample, p, containerBytes, bits, alignedHigh, pipeBPS);
        } else {
            int32_t word = softwareVolumeWord(sample, scale, grid.bits, grid.shift, dither.next(channel));
            writeWordBytes(word, p, containerBytes);
        }
    };
    if (planar && abl->mBuffers[0].mData && abl->mBuffers[1].mData) {
        auto* left = (uint8_t*)abl->mBuffers[0].mData;
        auto* right = (uint8_t*)abl->mBuffers[1].mData;
        bool byteCopy = inCh == 2 && unity && unityByteCopy(pipeBPS, containerBytes, bits);
        if (byteCopy) {
            if (pipeBPS == 2) {
                const auto* src = reinterpret_cast<const int16_t*>(packed);
                auto* L = reinterpret_cast<int16_t*>(left);
                auto* R = reinterpret_cast<int16_t*>(right);
                int i = 0;
                int32x4_t maxL = vdupq_n_s32(0);
                int32x4_t maxR = vdupq_n_s32(0);
                for (; i + 8 <= got; i += 8) {
                    int16x8x2_t z = vld2q_s16(src + i * 2);
                    vst1q_s16(L + i, z.val[0]);
                    vst1q_s16(R + i, z.val[1]);
                    int32x4_t a0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[0])));
                    int32x4_t a1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[0])));
                    int32x4_t b0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[1])));
                    int32x4_t b1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[1])));
                    maxL = vmaxq_s32(maxL, vmaxq_s32(a0, a1));
                    maxR = vmaxq_s32(maxR, vmaxq_s32(b0, b1));
                }
                if (i > 0) {
                    peakL = std::max(peakL, vmaxvq_s32(maxL));
                    peakR = std::max(peakR, vmaxvq_s32(maxR));
                }
                for (; i < got; i++) {
                    int16_t lv = src[i * 2];
                    int16_t rv = src[i * 2 + 1];
                    L[i] = lv;
                    R[i] = rv;
                    peakL = std::max(peakL, magnitude((int32_t)lv));
                    peakR = std::max(peakR, magnitude((int32_t)rv));
                }
            } else if (pipeBPS == 4) {
                const auto* src = reinterpret_cast<const int32_t*>(packed);
                auto* L = reinterpret_cast<int32_t*>(left);
                auto* R = reinterpret_cast<int32_t*>(right);
                int i = 0;
                int32x4_t maxL = vdupq_n_s32(0);
                int32x4_t maxR = vdupq_n_s32(0);
                for (; i + 4 <= got; i += 4) {
                    int32x4x2_t z = vld2q_s32(src + i * 2);
                    vst1q_s32(L + i, z.val[0]);
                    vst1q_s32(R + i, z.val[1]);
                    maxL = vmaxq_s32(maxL, vqabsq_s32(z.val[0]));
                    maxR = vmaxq_s32(maxR, vqabsq_s32(z.val[1]));
                }
                if (i > 0) {
                    peakL = std::max(peakL, vmaxvq_s32(maxL));
                    peakR = std::max(peakR, vmaxvq_s32(maxR));
                }
                for (; i < got; i++) {
                    int32_t lv = src[i * 2];
                    int32_t rv = src[i * 2 + 1];
                    L[i] = lv;
                    R[i] = rv;
                    peakL = std::max(peakL, magnitude(lv));
                    peakR = std::max(peakR, magnitude(rv));
                }
            } else {
                int32x4_t accL = vdupq_n_s32(0);
                int32x4_t accR = vdupq_n_s32(0);
                int i = 0;
                for (; i + 4 <= got; i += 4) {
                    const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
                    storePlanarInt24x4(left + i * 3, z.left);
                    storePlanarInt24x4(right + i * 3, z.right);
                    accL = vmaxq_s32(accL, vqabsq_s32(z.left));
                    accR = vmaxq_s32(accR, vqabsq_s32(z.right));
                }
                peakL = std::max(peakL, vmaxvq_s32(accL));
                peakR = std::max(peakR, vmaxvq_s32(accR));
                for (; i < got; i++) {
                    const uint8_t* s = packed + i * 6;
                    uint8_t* ld = left + i * 3;
                    uint8_t* rd = right + i * 3;
                    ld[0] = s[0];
                    ld[1] = s[1];
                    ld[2] = s[2];
                    rd[0] = s[3];
                    rd[1] = s[4];
                    rd[2] = s[5];
                    peakL = std::max(peakL, magnitude(sampleWord(s, 0, 0, 3)));
                    peakR = std::max(peakR, magnitude(sampleWord(s, 0, 1, 3)));
                }
            }
        } else if (inCh == 2 && unity && fill_unity_widen::canUnityWidenPipe16(pipeBPS, containerBytes, bits, alignedHigh)) {
            tryUnityWidenPipe16Planar(
                packed, left, right, got, containerBytes, containerBytes == 3 ? 8 : 16, peakL, peakR);
        } else if (inCh == 2 && unity && fill_unity_widen::canUnityWidenPipe24(pipeBPS, containerBytes, bits)) {
            tryUnityWidenPipe24Planar(
                packed, left, right, got, bits != 24 || alignedHigh, peakL, peakR);
        } else if (inCh == 2 && !unity && fill_soft_vol::trySoftVolumePlanar(packed, left, right, got, rampFrames, pipeBPS, containerBytes, grid, base, from, to, dither, peakL, peakR)) {
        } else {
            for (int i = 0; i < got; i++) {
                auto lr = note(i);
                double scale = base * gainAt(from, to, rampFrames, i);
                place(lr.first, left, i, scale, 0);
                place(lr.second, right, i, scale, 1);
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
    auto* interleaved = (uint8_t*)abl->mBuffers[0].mData;
    int ch = std::max((int)abl->mBuffers[0].mNumberChannels, 1);
    silenceBuffersFrom(abl, 1);
    int stride = containerBytes * ch;
    if (inCh == 2 && unity && unityByteCopy(pipeBPS, containerBytes, bits) && ch == 2) {
        int bytes = got * pipeBPS * 2;
        // Ring was read straight into this buffer when placed in-device; avoid overlapping memcpy.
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
        for (int i = 0; i < got; i++) {
            auto lr = note(i);
            double scale = base * gainAt(from, to, rampFrames, i);
            uint8_t* frame = interleaved + i * stride;
            place(lr.first, frame, 0, scale, 0);
            if (ch >= 2) place(lr.second, frame + containerBytes, 0, scale, 1);
            if (ch > 2) memset(frame + 2 * containerBytes, 0, (size_t)(ch - 2) * (size_t)containerBytes);
        }
    }
    if (got < n) memset(interleaved + got * stride, 0, (size_t)(n - got) * (size_t)stride);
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

} // namespace

OSStatus QuantapDACDeadline::render(AudioBufferList* abl, UInt32 inFrames, uint64_t outNs) QUANTAP_RT {
    const uint64_t t0 = quantap_now_ns();
    quantap_signpost_dac_begin();
    struct DACRenderNote {
        QuantapDACDeadline* deadline;
        UInt32 inFrames;
        uint64_t t0;
        ~DACRenderNote() QUANTAP_RT {
            quantap_signpost_dac_end();
            const uint64_t t1 = quantap_now_ns();
            const Transport& tr = deadline->transport;
            uint64_t stages[kTStCount] = {};
            stages[kTStDACRender] = t1 >= t0 ? t1 - t0 : 0;
            const uint64_t period = quantap_timing_period_ns((int)inFrames, tr.sampleRate);
            int64_t avail = 0;
            int sampledQ = 0;
            const QuantapDACStatus& st = deadline->status.writerView();
            if (deadline->callbacks > 0 && st.availFrames >= 0) {
                avail = st.availFrames;
                sampledQ = 1;
            }
            quantap_timing_note(
                &deadline->timingDAC,
                t1,
                period,
                (int)inFrames,
                stages,
                avail,
                sampledQ,
                stages[kTStDACRender]);
        }
    } note{this, inFrames, t0};
    consumePrerollReset();
    const Transport& t = loadTransport();
    applyGainCommands(!t.usbPassthrough);
    if (t.usbPassthrough && (gapFading || gapRestoreGain > kGainSilent)) {
        outputGain = 1.f;
        fadeFrom = 1.f;
        fadeTo = 1.f;
        fadeFramesTotal = 0;
        fadeFramesLeft = 0;
        clearGap();
    }
    int bps = t.clientIsFloat ? (int)sizeof(float) : std::max(t.containerBytes, 1);
    int frames = renderBound((int)inFrames, abl, bps);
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
        int why = !t.live              ? quantapDACStatusNotLive
                  : !t.egressAccepting ? quantapDACStatusEgressClosed
                                       : quantapDACStatusNoRing;
        return gateOut(abl, frames, t, why, gainStart, gainEnd);
    }
    int bpf = std::max(t.bytesPerFrame, 1);
    if (frames < 0 || frames > scratchBytes / bpf) return silentOut(abl, frames, t, quantapDACStatusOversize);
    int want = frames * bpf;
    const int devBuffers = abl != nullptr ? (int)abl->mNumberBuffers : 0;
    const int devChannels =
        abl != nullptr && abl->mNumberBuffers > 0 ? (int)abl->mBuffers[0].mNumberChannels : 0;
    const int pipeBPS = std::max(t.bytesPerFrame, 1) / std::max(t.channels, 1);
    const int place = quantap_unity_copies_packed_bytes(pipeBPS, t.containerBytes, t.bits) != 0
                          ? quantap_dac_ring_places_in_device(
                                t.clientIsFloat,
                                t.channels,
                                t.bytesPerFrame,
                                t.containerBytes,
                                gainStart,
                                gainEnd,
                                devBuffers,
                                devChannels)
                          : 0;
    uint8_t* packed = scratch.get();
    if (place != 0 && abl != nullptr && abl->mBuffers[0].mData != nullptr) {
        packed = static_cast<uint8_t*>(abl->mBuffers[0].mData);
    }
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
    } claimGuard{t.ring};
    int got = 0;
    const int openLead = dacReadLeadFrames(t.egressLeadFrames, t.sampleRate, frames);
    int openLeadBytes = openLead * bpf;
    t.ring->setConsumerFloor(quantap_ring_consumer_floor_frames(openLead, frames) * bpf);
    bool spliced = t.ring->takeDiscontinuity();
    int avail = (int)t.ring->availableBytes();
    if (t.egressLeadFrames > 0 && avail == 0) {
        if (preRollMet != 0 && underrunStreak >= kUnderrunStreak) underrunRecovering = true;
        preRollMet = 0;
    }
    const auto sliceIsSilent = [&](int bytes) QUANTAP_RT -> bool {
        if (place != 0) {
            return packedSilence(packed, bytes);
        }
        bool silentSpans = claimGuard.spans.firstBytes == 0 ||
                           packedSilence(claimGuard.spans.first, (int)claimGuard.spans.firstBytes);
        if (silentSpans && claimGuard.spans.secondBytes > 0) {
            silentSpans = packedSilence(claimGuard.spans.second, (int)claimGuard.spans.secondBytes);
        }
        return silentSpans;
    };
    const auto startGapFadeIn = [&]() QUANTAP_RT {
        if (beginGapFadeIn()) {
            outputGain = gainStart;
            fadeFrom = gainStart;
            fadeFramesLeft = fadeFramesTotal;
            applyFadeSlice(frames);
            gainEnd = outputGain;
            gapFullFrames = 0;
        }
    };
    if (!preRollMet) {
        // Leave lead unread; require armPlayable cushion past lead before opening preroll.
        int armPlayable = want;
        if (t.egressLeadFrames > 0 && t.prerollPlayableBytes > armPlayable) {
            armPlayable = t.prerollPlayableBytes;
        }
        if (underrunRecovering) {
            const int cap = (int)t.ring->capacity();
            const int maxAboveLead = cap > openLeadBytes ? (cap - openLeadBytes) / 2 : want;
            const int recoveryPlayable = std::min(want * 4, std::max(maxAboveLead, want));
            if (recoveryPlayable > armPlayable) {
                armPlayable = recoveryPlayable;
            }
        }
        if (avail > openLeadBytes && avail - openLeadBytes >= armPlayable) {
            preRollMet = 1;
            underrunRecovering = false;
            if (place != 0) {
                got = (int)t.ring->read(packed, (size_t)want);
            } else {
                got = (int)t.ring->claimRead((size_t)want, claimGuard.spans);
            }
            quantap_timing_e2e_dac_read(t.ring, (size_t)got, bpf, t.sampleRate, outNs);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play first-audio hz=%.0f frames=%d", t.sampleRate, got / bpf);
            underrunStreak = 0;
            spliceResume = false;
            spliced = false;
            if (gapFading && !t.usbPassthrough && want > 0 && got >= want && t.egressAccepting && !sliceIsSilent(got)) {
                startGapFadeIn();
            }
        }
    } else {
        int leadBytes = openLead * bpf;
        int readable = avail - leadBytes;
        if (readable <= 0) {
            got = 0;
        } else {
            int toRead = want < readable ? want : readable;
            if (place != 0) {
                got = (int)t.ring->read(packed, (size_t)toRead);
            } else {
                got = (int)t.ring->claimRead((size_t)toRead, claimGuard.spans);
            }
            quantap_timing_e2e_dac_read(t.ring, (size_t)got, bpf, t.sampleRate, outNs);
        }
        if (got < want) {
            underrunStreak += 1;
            if (quantap_dac_underrun_streak_counts(underrunStreak) != 0) {
                quantap_timing_note_underrun();
            }
        } else {
            underrunStreak = 0;
        }
        int fullSlice = want > 0 && got >= want;
        int gotFrames = bpf > 0 ? got / bpf : 0;
        int packedSilent = (gapFading && !t.usbPassthrough && fullSlice) ? (sliceIsSilent(got) ? 1 : 0) : 0;
        int actionFade = preRollMet && frames > 0 && gotFrames < frames && underrunStreak >= kUnderrunStreak;
        if (packedSilent || got < want)
            gapFullFrames = 0;
        else if (gapFading)
            gapFullFrames += gotFrames;
        // Fade on live TAP starve; short hitches stay under kUnderrunStreak (3).
        if (actionFade && !t.usbPassthrough) {
            int taper = gotFrames > 0 && gotFrames < frames;
            int started = beginGapFadeOut() ? 1 : 0;
            if (taper) {
                outputGain = gainStart;
                fadeFrom = gainStart;
                fadeTo = 0;
                int apply = std::max(gotFrames, 1);
                fadeFramesTotal = apply;
                fadeFramesLeft = apply;
                applyFadeSlice(apply);
                gainEnd = outputGain;
            } else if (started) {
                outputGain = gainStart;
                fadeFrom = gainStart;
                fadeFramesLeft = fadeFramesTotal;
                applyFadeSlice(frames);
                gainEnd = outputGain;
            }
        }
        if (t.egressLeadFrames > 0 && readable <= 0 && underrunStreak >= kUnderrunStreak &&
            (t.usbPassthrough || !gapFading || !std::isfinite(outputGain) || outputGain <= 0.0005f)) {
            underrunRecovering = true;
            preRollMet = 0;
            underrunStreak = 0;
        }
        int hold = 1;
        if (!t.usbPassthrough && fullSlice && !packedSilent && t.egressAccepting && gapFading && gapFullFrames >= hold) {
            startGapFadeIn();
        }
    }
    int gotFrames = bpf > 0 ? got / bpf : 0;
    if (gotFrames > 0 && gateFadeIn && !t.usbPassthrough) {
        if (beginGateFadeIn(2 * quantap::pcm::spliceRampFrames(t.sampleRate))) {
            spliceResume = false;
            spliced = false;
            gainStart = outputGain;
            applyFadeSlice(frames);
            gainEnd = outputGain;
        }
    }
    const uint8_t* fillSrc = packed;
    int fillFrames = gotFrames;
    if (place == 0) {
        quantap::pcm::SpliceFormat sf{};
        const bool canSplice = !t.usbPassthrough && spliceFormatOf(t, sf);
        const bool needsSpliceWrite =
            canSplice && (gotFrames < frames || ((spliced || spliceResume) && !gateFadeIn));
        if (got > 0 && claimGuard.spans.secondBytes == 0 && !needsSpliceWrite) {
            fillSrc = claimGuard.spans.first;
            if (canSplice) {
                quantap::pcm::spliceCaptureLast(fillSrc, gotFrames, sf, spliceLast);
                spliceResume = false;
            }
        } else {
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
            fillFrames = spliceRead(t, frames, gotFrames, spliced, packed);
        }
    } else {
        fillFrames = spliceRead(t, frames, gotFrames, spliced, packed);
    }
    Peaks peaks = fillOut(abl, frames, fillFrames, t, gainStart, gainEnd, fillSrc);
    claimGuard.release();
    notePeaks(peaks.l, peaks.r);
    publishSnap();
    int why = !preRollMet           ? quantapDACStatusPreroll
              : gotFrames >= frames ? quantapDACStatusPlayed
                                    : quantapDACStatusShort;
    noteStatus(t, why, frames, gotFrames, openLead);
    return noErr;
}

Peaks QuantapDACDeadline::fillOut(
    AudioBufferList* abl,
    int frames,
    int fillFrames,
    const Transport& t,
    float gainStart,
    float gainEnd,
    const uint8_t* packed) QUANTAP_RT {
    const int pipeBPS = std::max(t.bytesPerFrame, 1) / std::max(t.channels, 1);
    if (!t.clientIsFloat) {
        return fillInteger(
            abl, packed, frames, fillFrames, pipeBPS, t.channels,
            t.containerBytes, t.bits, t.alignedHigh,
            gainStart, gainEnd, dither);
    }
    return fillFloat(abl, packed, frames, fillFrames, pipeBPS, t.channels, gainStart, gainEnd);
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
    quantap::pcm::spliceDecay(scratch.get(), frames, f, spliceLast, 2 * quantap::pcm::spliceRampFrames(t.sampleRate));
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
        if ((spliced || spliceResume) && !gateFadeIn) {
            quantap::pcm::spliceDeclickHead(packed, gotFrames, f, spliceLast, ramp);
        }
        quantap::pcm::spliceCaptureLast(packed, gotFrames, f, spliceLast);
        spliceResume = false;
    }
    if (gotFrames >= frames) return gotFrames;
    spliceResume = true;
    if (spliceLast[0] == 0.0 && spliceLast[1] == 0.0) return gotFrames;
    uint8_t* tail = packed + (size_t)gotFrames * (size_t)(2 * f.bytes);
    quantap::pcm::spliceDecay(tail, frames - gotFrames, f, spliceLast, ramp);
    spliceLast[0] = spliceLast[1] = 0;
    return frames;
}
