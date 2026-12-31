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
