#pragma once

#include "DACDeadline.h"
#include "AudioDeadlineShared.h"
#include "EgressRateBridge.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "QuantapAtomic.h"
#include "QuantapHeap.hpp"
#include "RTHandoff.hpp"
#include "UnfairLock.hpp"
#include "DACDeadlineGain.hpp"
#include "QuantapDither.hpp"
#include "AudioTimingAcc.hpp"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sched.h>
#include <algorithm>
#include <vector>
#include <AudioToolbox/AudioToolbox.h>

struct Transport {
    LockFreePCMRingBuffer* ring = nullptr;
    double sampleRate = kPCMRate48000;
    int channels = 2;
    int bytesPerFrame = 8;
    int clientIsFloat = 1;
    int containerBytes = 4;
    int bits = 32;
    int alignedHigh = 0;
    int live = 0;
    int egressAccepting = 1;
    /// 1 = FU owns level (TAP-gap fade must not scale PCM).
    int usbPassthrough = 0;
    /// Unread frames: -1 = TAP-egress pre-roll, 0 = upstream already holds it.
    int egressLeadFrames = -1;
    int prerollPlayableBytes = 0;
};

struct GainSnap {
    float gain = 0;
    float fadeTo = 0;
    int egressAccepting = 1;
    int fadeFramesLeft = 0;
};

struct Dither : quantap::HPTPDF {
    double sampleRate = 0.0;
    double panL = 1.0;
    double panR = 1.0;
    double psychoErrL[9]{};
    double psychoErrR[9]{};
    int psychoRegime = 0;

    constexpr Dither() : HPTPDF(0x5EEDA11Du) {}

    void resetPsycho() QUANTAP_RT {
        for (int k = 0; k < 9; ++k) {
            psychoErrL[k] = 0.0;
            psychoErrR[k] = 0.0;
        }
    }

    int32_t stepPsycho16(double scaled, int ch, double minV, double maxV, int shift) QUANTAP_RT {
        const int regime = sampleRate <= 46000.0 ? 1 : (sampleRate <= 48000.0 ? 2 : 3);
        if (regime != psychoRegime) {
            resetPsycho();
            psychoRegime = regime;
        }
        double* e = ch == 0 ? psychoErrL : psychoErrR;
        double fb = 0.0;
        int order = 9;
        if (regime <= 2) {
            static constexpr double kW9At44k[9] = {
                2.412, -3.370, 3.937, -4.174, 3.353, -2.205, 1.281, -0.569, 0.0847};
            static constexpr double kW9At48k[9] = {
                2.2374, -2.9301, 3.3105, -3.4188, 2.6810, -1.7204, 0.9712, -0.4150, 0.0598};
            const double* w = regime == 1 ? kW9At44k : kW9At48k;
            for (int k = 0; k < 9; ++k) {
                fb += w[k] * e[k];
            }
        } else {
            order = 3;
            static constexpr double kW3HighRate[3] = {1.623, -0.982, 0.109};
            for (int k = 0; k < 3; ++k) {
                fb += kW3HighRate[k] * e[k];
            }
        }
        const double ditherVal = quantap::ditherUniform(state) - quantap::ditherUniform(state);
        const double ideal = scaled - fb;
        const double rounded = std::round(ideal + ditherVal);
        const double clamped = std::min(maxV, std::max(minV, rounded));
        const double err = std::min(1.0, std::max(-1.0, clamped - ideal));
        for (int k = order - 1; k > 0; --k) {
            e[k] = e[k - 1];
        }
        e[0] = err;
        return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(clamped)) << shift);
    }
};

struct Grid {
    int bits;
    int shift;
    double maxV;
    double minV;
};

struct Peaks {
    float l;
    float r;
};

struct FillBounds {
    int frames;
    int got;
    int pipeBPS;
};

inline FillBounds fillBounds(int frames, int gotFrames, int pipeBPS) {
    int n = std::max(frames, 0);
    int got = std::min(std::max(gotFrames, 0), n);
    if (pipeBPS <= 2)
        pipeBPS = 2;
    else if (pipeBPS >= 4)
        pipeBPS = 4;
    else
        pipeBPS = 3;
    return {n, got, pipeBPS};
}

inline std::pair<double, double> fillGainSpan(float gain, float gainEnd) {
    const double from = std::isfinite(gain) ? std::max((double)gain, 0.0) : 0;
    const double to = std::isfinite(gainEnd) ? std::max((double)gainEnd, 0.0) : 0;
    return {from, to};
}

int dacPrerollFrames(double sampleRate, int ioFrames);
/// Unread play lead (see `quantap_play_hold_samples`).
int playDelayLeadFrames(double sampleRate, int ioFrames);
int dacReadLeadFrames(int egressLeadFrames, double sampleRate, int ioFrames);
int32_t magnitude(int32_t v);
int32_t sampleWord(const uint8_t* packed, int frame, int channel, int pipeBPS);
int32_t narrowedToInt16(int32_t sample, int pipeBPS);
int32_t narrowedToInt24(int32_t sample);
void writeWordBytes(int32_t word, uint8_t* p, int containerBytes);
void writeUnity(int32_t sample, uint8_t* dest, int containerBytes, int bits, int alignedHigh, int pipeBPS);
Grid gridOf(int containerBytes, int bits, int alignedHigh);
double gainAt(double from, double to, int frames, int i);
bool unityByteCopy(int pipeBPS, int containerBytes, int bits);
double softwareVolumeScale(double gain, int pipeBPS, int gridBits);
int32_t softwareVolumeWord(int32_t sample, double scale, int bits, int shift, double dither);
float peakScale(int32_t mag, int pipeBPS);
void silenceABL(AudioBufferList* abl);
int renderBound(int requested, AudioBufferList* abl, int bytesPerSample);
bool packedSilence(const uint8_t* p, int count);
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
    Dither& dither);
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
    Dither& dither);
Peaks fillFloat(
    AudioBufferList* abl,
    const uint8_t* packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int channels,
    float gain,
    float gainEnd);

void silenceBuffersFrom(AudioBufferList* abl, UInt32 first);
void scanPackedPeaks(const uint8_t* packed, int got, int pipeBPS, int channels, int32_t& peakL, int32_t& peakR);
void deinterleavePlanarInt16RT(const uint8_t* packed, uint8_t* left, uint8_t* right, int got, int32_t& peakL, int32_t& peakR) QUANTAP_RT;
void deinterleavePlanarInt32RT(const uint8_t* packed, uint8_t* left, uint8_t* right, int got, int32_t& peakL, int32_t& peakR) QUANTAP_RT;
void deinterleavePlanarInt24RT(const uint8_t* packed, uint8_t* left, uint8_t* right, int got, int32_t& peakL, int32_t& peakR) QUANTAP_RT;

inline Peaks fillMutePeaks(AudioBufferList* abl, int /*frames*/, const uint8_t* packed, int got, int pipeBPS, int channels) {
    silenceABL(abl);
    int32_t peakL = 0;
    int32_t peakR = 0;
    scanPackedPeaks(packed, got, pipeBPS, channels, peakL, peakR);
    return {peakScale(peakL, pipeBPS), peakScale(peakR, pipeBPS)};
}

struct QuantapDACDeadline : DACGainState {
    QuantapHeapPtr<uint8_t> scratch;
    int scratchBytes = 0;

    QuantapDACDeadline() : scratch(quantapHeapCalloc<uint8_t>((size_t)kScratchBytes)) {
        scratchBytes = scratch != nullptr ? kScratchBytes : 0;
        prefaultBytes(scratch.get(), scratchBytes);
    }

    ~QuantapDACDeadline() {
        quantap_dac_deadline_unbind_timing(this);
    }

    QuantapDACDeadline(const QuantapDACDeadline&) = delete;
    QuantapDACDeadline& operator=(const QuantapDACDeadline&) = delete;

    std::atomic<int> refCount{1};

    /// Render's last whole transport (kept when a bounded read loses a race).
    Transport transport{};
    uint64_t seenTransportVersion = 0;
    Seqlock<Transport> transportPub;

    Seqlock<GainSnap> snap;
    bool snapPublished = false;

    alignas(kQuantapCacheLineBytes) std::atomic<float> peakL{0};
    std::atomic<float> peakR{0};
    std::atomic<float> latchL{0};
    std::atomic<float> latchR{0};
    std::atomic<int> halLive{0};
    Seqlock<QuantapDACStatus> status;
    QuantapTimingAcc timingDAC;
    uint32_t timingDev = 0;
    long long callbacks = 0;
    long long silentCallbacks = 0;
    long long readFramesTotal = 0;
    long long halFramesTotal = 0;

    alignas(kQuantapCacheLineBytes) std::atomic<int> prerollEpoch{0};
    int seenPrerollEpoch = 0;
    Dither dither;

    struct IOPhaseSnap {
        int phase = quantapDACIOPhaseReady;
        double targetHz = 0.0;
    };

    /// Multi-writer phase snapshot; readers use lock-free seqlock reads.
    quantap::support::UnfairLock ioPhaseMu;
    Seqlock<IOPhaseSnap> ioPhasePub;

    /// Serializes control-thread seqlock writers; never taken on render.
    mutable quantap::support::UnfairLock writerGate;
    void lockWriters() const { writerGate.lock(); }
    void unlockWriters() const { writerGate.unlock(); }

    template <typename Edit>
    void editTransport(Edit&& edit) {
        lockWriters();
        Transport next = transportPub.writerView();
        edit(next);
        transportPub.write(next);
        unlockWriters();
    }

    const Transport& loadTransport() QUANTAP_RT {
        const uint64_t ver = transportPub.version();
        if (ver != seenTransportVersion && transportPub.tryRead(transport)) {
            seenTransportVersion = ver;
        }
        return transport;
    }

    void publishSnap() QUANTAP_RT {
        GainSnap next;
        next.gain = outputGain;
        next.fadeTo = fadeTo;
        next.egressAccepting = transport.egressAccepting;
        next.fadeFramesLeft = fadeFramesLeft;
        const GainSnap& prev = snap.writerView();
        if (snapPublished &&
            prev.gain == next.gain &&
            prev.fadeTo == next.fadeTo &&
            prev.egressAccepting == next.egressAccepting &&
            prev.fadeFramesLeft == next.fadeFramesLeft) {
            return;
        }
        snap.write(next);
        snapPublished = true;
    }

    void noteStatus(const Transport& t, int reason, int frames, int gotFrames, int leadFrames) {
        callbacks += 1;
        if (gotFrames <= 0) silentCallbacks += 1;
        readFramesTotal += std::max(gotFrames, 0);
        halFramesTotal += std::max(frames, 0);
        QuantapDACStatus next{};
        next.live = t.live;
        next.egressAccepting = t.egressAccepting;
        next.huntGated = reason == quantapDACStatusHuntGated ? 1 : 0;
        next.preRollMet = preRollMet;
        next.reason = reason;
        int bpf = std::max(t.bytesPerFrame, 1);
        next.availFrames = t.ring ? (int)(t.ring->availableBytes() / (size_t)bpf) : -1;
        next.leadFrames = leadFrames;
        next.wantFrames = frames;
        next.gotFrames = gotFrames;
        next.underrunStreak = underrunStreak;
        next.outputGain = outputGain;
        next.sampleRate = t.sampleRate;
        next.callbacks = callbacks;
        next.silentCallbacks = silentCallbacks;
        next.bytesPerFrame = t.bytesPerFrame;
        next.channels = t.channels;
        next.readFrames = readFramesTotal;
        next.halFrames = halFramesTotal;
        status.write(next);
    }

    OSStatus silentOut(AudioBufferList* abl, int frames, const Transport& t, int reason) {
        silenceABL(abl);
        notePeaks(0, 0);
        publishSnap();
        noteStatus(t, reason, frames, 0, -1);
        return noErr;
    }

    void notePeaks(float l, float r) QUANTAP_RT {
        peakL.store(l, std::memory_order_relaxed);
        peakR.store(r, std::memory_order_relaxed);
        float ll = latchL.load(std::memory_order_relaxed);
        float rr = latchR.load(std::memory_order_relaxed);
        if (l > ll) latchL.store(l, std::memory_order_relaxed);
        if (r > rr) latchR.store(r, std::memory_order_relaxed);
        if (halLive.load(std::memory_order_relaxed) == 0) {
            halLive.store(1, std::memory_order_release);
        }
    }

    void consumePrerollReset() {
        int epoch = prerollEpoch.load(std::memory_order_acquire);
        if (epoch == seenPrerollEpoch) return;
        seenPrerollEpoch = epoch;
        preRollMet = 0;
        underrunRecovering = false;
        underrunStreak = 0;
        // Pause reopen resets preroll after gap fade reached 0; keep gapRestoreGain so DAC isn't silent.
        if (gapRestoreGain > kGainSilent) {
            outputGain = gapRestoreGain;
            fadeFrom = gapRestoreGain;
            fadeTo = gapRestoreGain;
            fadeFramesTotal = 0;
            fadeFramesLeft = 0;
        }
        clearGap();
        spliceResume = false;
    }
    OSStatus gateOut(AudioBufferList* abl, int frames, const Transport& t, int reason, float gainStart, float gainEnd) QUANTAP_RT;
    int spliceRead(const Transport& t, int frames, int gotFrames, bool spliced, uint8_t* packed) QUANTAP_RT;
    Peaks fillOut(
        AudioBufferList* abl,
        int frames,
        int fillFrames,
        const Transport& t,
        float gainStart,
        float gainEnd,
        const uint8_t* packed) QUANTAP_RT;
    OSStatus render(AudioBufferList* abl, UInt32 inFrames, uint64_t outNs = 0) QUANTAP_RT;
};

namespace quantap::dac {
bool isDoPPassthrough(const QuantapDACDeadline* deadline);
void setUSBPassthrough(QuantapDACDeadline* deadline, int usbPassthrough);
} // namespace quantap::dac
