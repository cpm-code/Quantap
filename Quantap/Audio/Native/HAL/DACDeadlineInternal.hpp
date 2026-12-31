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

struct Dither : quantap::HPTPDF, quantap::Psycho16Shaper {
    double sampleRate = 0.0;
    double panL = 1.0;
    double panR = 1.0;
    double panStartL = 1.0;
    double panStartR = 1.0;
    bool panRamping = false;
    bool bypassDither = false;

    constexpr Dither() : HPTPDF(0x5EEDA11Du) {}

    void resetPsycho() QUANTAP_RT {
        Psycho16Shaper::resetPsycho16();
    }

    bool shouldDitherUnityNarrowing(
        const uint8_t* packed, int got, int inCh, int pipeBPS, int gridBits) const QUANTAP_RT {
        if ((8 * pipeBPS <= gridBits) || bypassDither || sampleRate <= 0.0) {
            return false;
        }
        return quantap::pcm::hasPrecisionBelowBits(
            packed, static_cast<size_t>(got) * static_cast<size_t>(inCh), pipeBPS, gridBits);
    }

    int32_t stepPsycho16(double scaled, int ch, double minV, double maxV, int shift) QUANTAP_RT {
        return Psycho16Shaper::step(scaled, ch, sampleRate, state, minV, maxV, shift);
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
    double panEndR);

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
    float gainEnd,
    double panStartL = 1.0,
    double panEndL = 1.0,
    double panStartR = 1.0,
    double panEndR = 1.0);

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

namespace quantap::dac {
bool isDoPPassthrough(const QuantapDACDeadline* deadline);
void setUSBPassthrough(QuantapDACDeadline* deadline, int usbPassthrough);
void unbindTiming(QuantapDACDeadline* deadline, bool resetAcc);
} // namespace quantap::dac

inline uint64_t quantapPackPeakLatch(float peak, float latch) QUANTAP_RT {
    uint32_t lo = 0;
    uint32_t hi = 0;
    std::memcpy(&lo, &peak, sizeof(lo));
    std::memcpy(&hi, &latch, sizeof(hi));
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32u);
}

inline void quantapUnpackPeakLatch(uint64_t packed, float& peak, float& latch) QUANTAP_RT {
    const uint32_t lo = static_cast<uint32_t>(packed & 0xffffffffu);
    const uint32_t hi = static_cast<uint32_t>(packed >> 32u);
    std::memcpy(&peak, &lo, sizeof(peak));
    std::memcpy(&latch, &hi, sizeof(latch));
}

struct QuantapDACDeadline : DACGainState {
    // Isolate lifetime/allocation metadata off DACGainState's RT-hot spliceLast/gateFadeIn tail.
    alignas(kQuantapCacheLineBytes) QuantapHeapPtr<uint8_t> scratch;
    int scratchBytes = 0;
    alignas(kQuantapCacheLineBytes) std::atomic<int> refCount{1};

    QuantapDACDeadline() : scratch(quantapHeapCalloc<uint8_t>((size_t)kScratchBytes)) {
        scratchBytes = scratch != nullptr ? kScratchBytes : 0;
        prefaultBytes(scratch.get(), static_cast<size_t>(scratchBytes));
    }

    ~QuantapDACDeadline() {
        quantap::dac::unbindTiming(this, false);
    }

    QuantapDACDeadline(const QuantapDACDeadline&) = delete;
    QuantapDACDeadline& operator=(const QuantapDACDeadline&) = delete;

    /// Render's last whole transport (kept when a bounded read loses a race).
    alignas(kQuantapCacheLineBytes) std::atomic<int> prerollEpoch{0};
    Seqlock<Transport> transportPub;
    alignas(kQuantapCacheLineBytes) Transport transport{};
    uint64_t seenTransportVersion = 0;

    // Packed (peak, latch) words eliminate peak-loss races and stay off halLive/RT lines.
    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> peakLatchL{0};
    std::atomic<uint64_t> peakLatchR{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> halLive{0};

    alignas(kQuantapCacheLineBytes) Seqlock<QuantapDACStatus> status;
    Seqlock<GainSnap> snap;
    bool snapPublished = false;

    alignas(kQuantapCacheLineBytes) QuantapTimingAcc timingDAC;
    alignas(kQuantapCacheLineBytes) uint32_t timingDev = 0;
    alignas(kQuantapCacheLineBytes) long long callbacks = 0;
    long long silentCallbacks = 0;
    long long readFramesTotal = 0;
    long long halFramesTotal = 0;
    uint64_t lastStatusPublishNs = 0;
    bool statusPublished = false;
    int seenPrerollEpoch = 0;
    double renderedPanL = 1.0;
    double renderedPanR = 1.0;
    bool panPrimed = false;
    Dither dither;

    struct IOPhaseSnap {
        int phase = quantapDACIOPhaseReady;
        double targetHz = 0.0;
    };

    /// Multi-writer phase snapshot; readers use lock-free seqlock reads (isolated off dither tail).
    alignas(kQuantapCacheLineBytes) quantap::support::UnfairLock ioPhaseMu;
    Seqlock<IOPhaseSnap> ioPhasePub;

    /// Serializes control-thread seqlock writers; never taken on render.
    alignas(kQuantapCacheLineBytes) mutable quantap::support::UnfairLock writerGate;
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

    void noteStatus(
        const Transport& t,
        int reason,
        int frames,
        int gotFrames,
        int leadFrames,
        uint64_t nowNs = 0,
        int availFramesOverride = -2) {
        callbacks += 1;
        if (gotFrames <= 0) silentCallbacks += 1;
        readFramesTotal += std::max(gotFrames, 0);
        halFramesTotal += std::max(frames, 0);
        const int huntGated = reason == quantapDACStatusHuntGated ? 1 : 0;
        const QuantapDACStatus& prev = status.writerView();
        if (statusPublished && nowNs != 0 && (nowNs - lastStatusPublishNs) < 8'000'000ULL &&
            prev.live == t.live &&
            prev.egressAccepting == t.egressAccepting &&
            prev.huntGated == huntGated &&
            prev.preRollMet == preRollMet &&
            prev.reason == reason &&
            prev.underrunStreak == underrunStreak &&
            prev.outputGain == outputGain &&
            prev.sampleRate == t.sampleRate &&
            prev.bytesPerFrame == t.bytesPerFrame &&
            prev.channels == t.channels &&
            prev.wantFrames == frames &&
            gotFrames >= frames) {
            return;
        }
        QuantapDACStatus next{};
        next.live = t.live;
        next.egressAccepting = t.egressAccepting;
        next.huntGated = huntGated;
        next.preRollMet = preRollMet;
        next.reason = reason;
        if (availFramesOverride >= -1) {
            next.availFrames = availFramesOverride;
        } else {
            const int bpf = std::max(t.bytesPerFrame, 1);
            next.availFrames = t.ring ? (int)(t.ring->availableBytes() / (size_t)bpf) : -1;
        }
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
        statusPublished = true;
        if (nowNs != 0) lastStatusPublishNs = nowNs;
    }

    OSStatus silentOut(AudioBufferList* abl, int frames, const Transport& t, int reason) {
        dither.resetPsycho();
        silenceABL(abl);
        notePeaks(0, 0);
        publishSnap();
        noteStatus(t, reason, frames, 0, -1);
        return noErr;
    }

    static void updatePeakLatch(std::atomic<uint64_t>& slot, float v) QUANTAP_RT {
        uint64_t cur = slot.load(std::memory_order_relaxed);
        // RT-BOUND: CAS retry; only 60-120 Hz take_peaks can contend.
        for (;;) {
            float curPeak = 0.f;
            float curLatch = 0.f;
            quantapUnpackPeakLatch(cur, curPeak, curLatch);
            const float nextLatch = v > curLatch ? v : curLatch;
            const uint64_t next = quantapPackPeakLatch(v, nextLatch);
            if (cur == next || slot.compare_exchange_weak(cur, next, std::memory_order_relaxed)) {
                return;
            }
        }
    }

    static float takePeakLatch(std::atomic<uint64_t>& slot) {
        uint64_t cur = slot.load(std::memory_order_relaxed);
        for (;;) {
            float curPeak = 0.f;
            float curLatch = 0.f;
            quantapUnpackPeakLatch(cur, curPeak, curLatch);
            const uint64_t next = quantapPackPeakLatch(curPeak, curPeak);
            if (cur == next || slot.compare_exchange_weak(cur, next, std::memory_order_relaxed)) {
                return curLatch;
            }
        }
    }

    static float peekPeakLatch(const std::atomic<uint64_t>& slot) {
        float curPeak = 0.f;
        float curLatch = 0.f;
        quantapUnpackPeakLatch(slot.load(std::memory_order_relaxed), curPeak, curLatch);
        return curLatch > curPeak ? curLatch : curPeak;
    }

    void notePeaks(float l, float r) QUANTAP_RT {
        updatePeakLatch(peakLatchL, l);
        updatePeakLatch(peakLatchR, r);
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
        panPrimed = false;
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
        const uint8_t* packed,
        int32_t softBal) QUANTAP_RT;
    Peaks fillOut(
        AudioBufferList* abl,
        int frames,
        int fillFrames,
        const Transport& t,
        float gainStart,
        float gainEnd,
        const uint8_t* packed) QUANTAP_RT {
        return fillOut(abl, frames, fillFrames, t, gainStart, gainEnd, packed, softBalance.load(std::memory_order_acquire));
    }
    OSStatus render(AudioBufferList* abl, UInt32 inFrames, uint64_t outNs = 0) QUANTAP_RT;
};
