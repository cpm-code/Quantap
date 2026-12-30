#include "DACDeadlineInternal.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include "QuantapPCMWord.hpp"
#include "QuantapTestHooks.h"
#include "SpectrumFFT.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapWake.hpp"
#include "QuantapStereoInt24.hpp"
#include <arm_neon.h>
#include <cstdlib>
#include <cstdio>
#include <utility>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "QuantapAtomic.h"
#include "ControlHALPort.hpp"
#include "AudioTimingAcc.hpp"
#include "HALPropertyBridge.h"

int dacPrerollFrames(double sampleRate, int ioFrames) {
    return quantap_clock_domain_dac_frames(sampleRate, ioFrames);
}

int playDelayLeadFrames(double sampleRate, int ioFrames) {
    return dacPrerollFrames(sampleRate, ioFrames);
}

int dacReadLeadFrames(int egressLeadFrames, double sampleRate, int ioFrames) {
    if (egressLeadFrames < 0) return playDelayLeadFrames(sampleRate, ioFrames);
    if (egressLeadFrames > 0) return egressLeadFrames;
    return quantap_dac_play_block_lead_frames(0, 1);
}

int32_t magnitude(int32_t v) {
    if (v == quantap::pcm::kInt32Min) return quantap::pcm::kInt32Max;
    return v < 0 ? -v : v;
}

int32_t sampleWord(const uint8_t* packed, int frame, int channel, int pipeBPS) {
    return quantap::pcm::loadNative(packed + (frame * 2 + channel) * pipeBPS, pipeBPS);
}

int32_t narrowedToInt16(int32_t sample, int pipeBPS) {
    return quantap::pcm::roundLJ(quantap::pcm::toLJ(sample, pipeBPS), 16);
}

int32_t narrowedToInt24(int32_t sample) {
    return quantap::pcm::roundLJ(sample, 24);
}

void writeWordBytes(int32_t word, uint8_t* p, int containerBytes) {
    quantap::pcm::storeBytes(p, word, containerBytes);
}

void writeUnity(int32_t sample, uint8_t* dest, int containerBytes, int bits, int alignedHigh, int pipeBPS) {
    quantap::pcm::storeFromLJ(
        dest, quantap::pcm::toLJ(sample, pipeBPS), quantap::pcm::gridFor(containerBytes, bits, alignedHigh), nullptr, 0);
}

Grid gridOf(int containerBytes, int bits, int alignedHigh) {
    const quantap::pcm::WordGrid g = quantap::pcm::gridFor(containerBytes, bits, alignedHigh);
    Grid l;
    l.bits = g.bits;
    l.shift = g.shift;
    l.maxV = (double)((int64_t)1 << (l.bits - 1)) - 1.0;
    l.minV = -((double)((int64_t)1 << (l.bits - 1)));
    return l;
}

double gainAt(double from, double to, int frames, int i) {
    if (from == to) return from;
    const int64_t n = std::max<int64_t>(frames, 1);
    const int64_t step = std::min<int64_t>(static_cast<int64_t>(std::max(i, 0)) + 1, n);
    double t = static_cast<double>(step) / static_cast<double>(n);
    return std::max(from + (to - from) * t, 0.0);
}

bool unityByteCopy(int pipeBPS, int containerBytes, int bits) {
    if (containerBytes == 2) return pipeBPS == 2;
    if (containerBytes == 3) return pipeBPS == 3;
    if (containerBytes == 4) return bits >= 32 && pipeBPS >= 4;
    return false;
}

double softwareVolumeScale(double gain, int pipeBPS, int gridBits) {
    int bps = pipeBPS;
    if (bps > 4) bps = 4;
    if (bps < 2) bps = 2;
    int pipeBits = 8 * bps;
    double g = (std::isfinite(gain) && gain > 0.0) ? gain : 0.0;
    const int64_t shift = std::clamp<int64_t>(
        static_cast<int64_t>(gridBits) - pipeBits, -2048, 2048);
    return std::ldexp(g, static_cast<int>(shift));
}

int32_t softwareVolumeWord(int32_t sample, double scale, int bits, int shift, double dither) {
    const double d = std::isfinite(dither) ? dither : 0.0;
    const int32_t native = quantap::pcm::quantizeGrid((double)sample * scale + d, bits);
    const int clampedShift = std::clamp(shift, 0, 31);
    return static_cast<int32_t>(static_cast<uint32_t>(native) << clampedShift);
}

float peakScale(int32_t mag, int pipeBPS) {
    int bits = 8 * std::max(std::min(pipeBPS, 4), 2);
    double fs = std::ldexp(1.0, bits - 1);
    return (float)((double)mag / fs);
}

void silenceABL(AudioBufferList* abl) {
    if (!abl) return;
    for (UInt32 i = 0; i < abl->mNumberBuffers; i++) {
        if (abl->mBuffers[i].mData) {
            memset(abl->mBuffers[i].mData, 0, abl->mBuffers[i].mDataByteSize);
        }
    }
}

void silenceBuffersFrom(AudioBufferList* abl, UInt32 first) {
    if (!abl) return;
    for (UInt32 i = first; i < abl->mNumberBuffers; i++) {
        if (abl->mBuffers[i].mData) {
            memset(abl->mBuffers[i].mData, 0, abl->mBuffers[i].mDataByteSize);
        }
    }
}

extern "C" int quantap_dac_render_bound_frames(
    int requested,
    AudioBufferList* abl,
    int bytesPerSample) {
    if (requested <= 0 || !abl) return 0;
    const uint64_t bps = static_cast<uint64_t>(std::max(bytesPerSample, 1));
    uint64_t limit = static_cast<uint64_t>(requested);
    for (UInt32 i = 0; i < abl->mNumberBuffers; i++) {
        const uint64_t channels = std::max<uint64_t>(abl->mBuffers[i].mNumberChannels, 1);
        const uint64_t frameBytes = channels * bps;
        const uint64_t capFrames = static_cast<uint64_t>(abl->mBuffers[i].mDataByteSize) / frameBytes;
        limit = std::min(limit, capFrames);
    }
    return static_cast<int>(limit);
}

int renderBound(int requested, AudioBufferList* abl, int bytesPerSample) {
    return quantap_dac_render_bound_frames(requested, abl, bytesPerSample);
}

bool packedSilence(const uint8_t* p, int count) {
    if (!p || count <= 0) return false;
    int i = 0;
    for (; i + 16 <= count; i += 16) {
        if (vmaxvq_u8(vld1q_u8(p + i)) != 0) return false;
    }
    if (((uintptr_t)(p + i) & 7) == 0) {
        for (; i + 8 <= count; i += 8) {
            if (*reinterpret_cast<const uint64_t*>(p + i) != 0) return false;
        }
    }
    for (; i < count; i++) {
        if (p[i] != 0) return false;
    }
    return true;
}

void scanPackedPeaks(const uint8_t* packed, int got, int pipeBPS, int channels, int32_t& peakL, int32_t& peakR) {
    if (packed == nullptr || got <= 0) {
        return;
    }
    const int ch = std::max(channels, 1);
    if (ch != 2) {
        for (int i = 0; i < got; i++) {
            const uint8_t* frame = packed + i * ch * pipeBPS;
            const int32_t l = sampleWord(frame, 0, 0, pipeBPS);
            const int32_t r = ch > 1 ? sampleWord(frame, 0, 1, pipeBPS) : l;
            peakL = std::max(peakL, magnitude(l));
            peakR = std::max(peakR, magnitude(r));
        }
        return;
    }
    if (pipeBPS == 2) {
        const auto* w = reinterpret_cast<const int16_t*>(packed);
        uint16x8_t accL = vdupq_n_u16(0);
        uint16x8_t accR = vdupq_n_u16(0);
        int i = 0;
        for (; i + 8 <= got; i += 8) {
            const int16x8x2_t z = vld2q_s16(w + i * 2);
            accL = quantap::pcm::accumulateAbsPeakS16x8(accL, z.val[0]);
            accR = quantap::pcm::accumulateAbsPeakS16x8(accR, z.val[1]);
        }
        if (i > 0) {
            peakL = std::max(peakL, quantap::pcm::horizontalPeakU16x8(accL));
            peakR = std::max(peakR, quantap::pcm::horizontalPeakU16x8(accR));
        }
        for (; i < got; i++) {
            peakL = std::max(peakL, magnitude((int32_t)w[i * 2]));
            peakR = std::max(peakR, magnitude((int32_t)w[i * 2 + 1]));
        }
    } else if (pipeBPS == 4) {
        const auto* w = reinterpret_cast<const int32_t*>(packed);
        int32x4_t accL = vdupq_n_s32(0);
        int32x4_t accR = vdupq_n_s32(0);
        int i = 0;
        for (; i + 4 <= got; i += 4) {
            int32x4x2_t z = vld2q_s32(w + i * 2);
            accL = vmaxq_s32(accL, vqabsq_s32(z.val[0]));
            accR = vmaxq_s32(accR, vqabsq_s32(z.val[1]));
        }
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
        for (; i < got; i++) {
            peakL = std::max(peakL, magnitude(w[i * 2]));
            peakR = std::max(peakR, magnitude(w[i * 2 + 1]));
        }
    } else {
        int32x4_t accL = vdupq_n_s32(0);
        int32x4_t accR = vdupq_n_s32(0);
        int i = 0;
        for (; i + 4 <= got; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
            accL = vmaxq_s32(accL, vqabsq_s32(z.left));
            accR = vmaxq_s32(accR, vqabsq_s32(z.right));
        }
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
        for (; i < got; i++) {
            const uint8_t* s = packed + i * 6;
            peakL = std::max(peakL, magnitude(sampleWord(s, 0, 0, 3)));
            peakR = std::max(peakR, magnitude(sampleWord(s, 0, 1, 3)));
        }
    }
}

extern "C" {

void quantap_dac_device_grid(
    int containerBytes,
    int bits,
    int alignedHigh,
    int* outBits,
    int* outShift) {
    Grid l = gridOf(containerBytes, bits, alignedHigh);
    if (outBits) *outBits = l.bits;
    if (outShift) *outShift = l.shift;
}

double quantap_software_volume_scale(double gain, int pipeBPS, int gridBits) {
    return softwareVolumeScale(gain, pipeBPS, gridBits);
}

int32_t quantap_software_volume_word(
    int32_t sample,
    double scale,
    int gridBits,
    int placementShift,
    double dither) {
    return softwareVolumeWord(sample, scale, gridBits, placementShift, dither);
}

int quantap_unity_copies_packed_bytes(int pipeBPS, int containerBytes, int bits) {
    return unityByteCopy(pipeBPS, containerBytes, bits) ? 1 : 0;
}

int quantap_dac_ring_places_in_device(
    int clientIsFloat,
    int channels,
    int bytesPerFrame,
    int containerBytes,
    float gainStart,
    float gainEnd,
    int deviceBuffers,
    int deviceChannels) {
    if (clientIsFloat != 0 || channels != 2 || deviceChannels != 2 || deviceBuffers != 1) return 0;
    if (containerBytes < 2 || containerBytes > 4 || bytesPerFrame != containerBytes * 2) return 0;
    const double from = std::isfinite(gainStart) ? std::max((double)gainStart, 0.0) : 0.0;
    const double to = std::isfinite(gainEnd) ? std::max((double)gainEnd, 0.0) : 0.0;
    const bool unity = from == to && std::fabs(from - 1.0) < 0.0000001;
    return unity ? 1 : 0;
}

int32_t quantap_narrowed_to_int16(int32_t sample, int pipeBPS) {
    return narrowedToInt16(sample, pipeBPS);
}

int32_t quantap_narrowed_to_int24(int32_t sample) {
    return narrowedToInt24(sample);
}

#if QUANTAP_TEST_HOOKS
void quantap_dac_write_word_bytes(int32_t word, uint8_t* p, int containerBytes) {
    writeWordBytes(word, p, containerBytes);
}
#endif // QUANTAP_TEST_HOOKS

#if QUANTAP_TEST_HOOKS
uint32_t quantap_dither_lcg_mul(void) {
    return quantap::kDitherLCGMul;
}
#endif // QUANTAP_TEST_HOOKS

#if QUANTAP_TEST_HOOKS
uint32_t quantap_dither_lcg_inc(void) {
    return quantap::kDitherLCGInc;
}
#endif // QUANTAP_TEST_HOOKS

#if QUANTAP_TEST_HOOKS
double quantap_dither_lcg_uniform(uint32_t* state) {
    if (state == nullptr) return 0;
    return quantap::ditherUniform(*state);
}
#endif // QUANTAP_TEST_HOOKS

double quantap_dither_hptpdf(uint32_t* state, double* prevL, double* prevR, int channel) {
    if (state == nullptr || prevL == nullptr || prevR == nullptr) return 0;
    Dither d;
    d.state = *state;
    d.prevL = *prevL;
    d.prevR = *prevR;
    double t = d.next(channel);
    *state = d.state;
    *prevL = d.prevL;
    *prevR = d.prevR;
    return t;
}

double quantap_dac_device_grid_max_value(int32_t bits) {
    if (bits <= 0 || bits >= 63) return 0;
    return double((int64_t(1) << (bits - 1)) - 1);
}

double quantap_dac_device_grid_min_value(int32_t bits) {
    if (bits <= 0 || bits >= 63) return 0;
    return -double(int64_t(1) << (bits - 1));
}

} // extern "C"

extern "C" {

QuantapDACDeadline* quantap_dac_deadline_create(void) {
    return std::make_unique<QuantapDACDeadline>().release();
}

void quantap_dac_deadline_retain(QuantapDACDeadline* deadline) {
    if (deadline == nullptr) return;
    deadline->refCount.fetch_add(1, std::memory_order_relaxed);
}

void quantap_dac_deadline_release(QuantapDACDeadline* deadline) {
    if (deadline == nullptr) return;
    if (deadline->refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        auto owned = std::unique_ptr<QuantapDACDeadline>(deadline);
    }
}

void quantap_dac_deadline_destroy(QuantapDACDeadline* deadline) {
    if (deadline == nullptr) return;
    quantap_dac_deadline_unbind_timing(deadline);
    quantap_dac_deadline_release(deadline);
}

void quantap_dac_deadline_bind_timing(QuantapDACDeadline* deadline, uint32_t device, double dacHz) {
    if (deadline == nullptr) return;
    if (quantap_timing_bound(kTThDAC) != &deadline->timingDAC) {
        deadline->timingDAC.reset();
        quantap_timing_bind(kTThDAC, &deadline->timingDAC);
    }
    if (deadline->timingDev != 0 && deadline->timingDev != device) {
        quantap_timing_health_detach(deadline->timingDev);
    }
    if (deadline->timingDev != device) {
        deadline->timingDev = device;
        quantap_timing_health_listen(device, 0);
    }
    uint32_t frames = 0;
    const int32_t st = quantap_hal_device_latency_frames(device, &frames);
    uint32_t safety = 0;
    uint32_t size = static_cast<uint32_t>(sizeof(safety));
    if (quantap_hal_get_property_data(device, kAudioDevicePropertySafetyOffset, kAudioDevicePropertyScopeOutput,
                                      kAudioObjectPropertyElementMain, &safety, &size) != noErr) {
        safety = 0;
    }
    quantap_timing_set_device_latency(st == 0 ? (int)frames : -1, (int)safety, dacHz);
}

void quantap_dac_deadline_unbind_timing(QuantapDACDeadline* deadline) {
    quantap::dac::unbindTiming(deadline, true);
}

void quantap_dac_deadline_set_transport(
    QuantapDACDeadline* deadline,
    void* ring,
    double sampleRate,
    int channels,
    int bytesPerFrame,
    int clientIsFloat,
    int containerBytes,
    int bits,
    int alignedHigh,
    int live,
    int egressAccepting,
    int usbPassthrough) {
    if (!deadline) return;
    auto* pcm = (LockFreePCMRingBuffer*)ring;
    deadline->editTransport([&](Transport& next) {
        next.ring = pcm;
        next.sampleRate = sampleRate;
        next.channels = channels;
        next.bytesPerFrame = bytesPerFrame;
        next.clientIsFloat = clientIsFloat;
        next.containerBytes = containerBytes;
        next.bits = bits;
        next.alignedHigh = alignedHigh;
        next.live = live;
        // Egress is owned solely by `quantap_dac_deadline_set_egress_accepting`.
        (void)egressAccepting;
        next.usbPassthrough = usbPassthrough;
    });
    if (usbPassthrough != 0) {
        deadline->softBalance.store(0, std::memory_order_release);
    }
}

void quantap_dac_deadline_set_live(QuantapDACDeadline* deadline, int live) {
    if (!deadline) return;
    deadline->editTransport([&](Transport& next) { next.live = live; });
    if (!live) deadline->halLive.store(0, std::memory_order_release);
}

void quantap_dac_deadline_set_egress_lead(QuantapDACDeadline* deadline, int frames, int playableBytes) {
    if (!deadline) return;
    const int playable = frames > 0 && playableBytes > 0 ? playableBytes : 0;
    deadline->editTransport([&](Transport& next) {
        next.egressLeadFrames = frames;
        next.prerollPlayableBytes = playable;
    });
}

void quantap_dac_deadline_set_egress_accepting(QuantapDACDeadline* deadline, int egressAccepting) {
    if (!deadline) return;
    deadline->editTransport([&](Transport& next) { next.egressAccepting = egressAccepting; });
}

int quantap_dac_deadline_egress_accepting(QuantapDACDeadline* deadline) {
    if (!deadline) return 0;
    deadline->lockWriters();
    const int accepting = deadline->transportPub.writerView().egressAccepting;
    deadline->unlockWriters();
    return accepting;
}

} // extern "C"

namespace quantap::dac {

bool isDoPPassthrough(const QuantapDACDeadline* deadline) {
    if (deadline == nullptr) return false;
    deadline->lockWriters();
    const bool dop = (deadline->transportPub.writerView().usbPassthrough & quantapDACTransportPassDoP) != 0;
    deadline->unlockWriters();
    return dop;
}

void setUSBPassthrough(QuantapDACDeadline* deadline, int usbPassthrough) {
    if (deadline == nullptr) return;
    deadline->editTransport([&](Transport& next) { next.usbPassthrough = usbPassthrough; });
    if (usbPassthrough != 0) {
        deadline->softBalance.store(0, std::memory_order_release);
    }
}

void unbindTiming(QuantapDACDeadline* deadline, bool resetAcc) {
    if (deadline == nullptr) return;
    quantap_timing_health_detach(deadline->timingDev);
    deadline->timingDev = 0;
    quantap_timing_set_device_latency(-1, 0, 0);
    quantap_timing_unbind(kTThDAC, &deadline->timingDAC);
    if (resetAcc) {
        deadline->timingDAC.reset();
    }
}

} // namespace quantap::dac

extern "C" {

double quantap_dac_deadline_transport_rate(QuantapDACDeadline* deadline) {
    if (!deadline) return 0;
    deadline->lockWriters();
    const double rate = deadline->transportPub.writerView().sampleRate;
    deadline->unlockWriters();
    return rate;
}

void quantap_dac_deadline_posted_output(QuantapDACDeadline* deadline, int* egressAccepting, float* gain) {
    int accepting = 0;
    float posted = 0;
    if (deadline) {
        deadline->lockWriters();
        accepting = deadline->transportPub.writerView().egressAccepting;
        posted = deadline->postedGain;
        deadline->unlockWriters();
    }
    if (egressAccepting) *egressAccepting = accepting;
    if (gain) *gain = posted;
}

static void postGain(QuantapDACDeadline* deadline, int kind, float gain, int frames) {
    deadline->lockWriters();
    uint32_t nextSeq = deadline->postedSeq.load(std::memory_order_relaxed) + 1;
    // Skip 0 (reserved as the "no command posted" sentinel) on UINT32_MAX wrap.
    if (nextSeq == 0) nextSeq = 1;
    deadline->postedSeq.store(nextSeq, std::memory_order_release);
    deadline->postGainLocked(kind, gain, frames, nextSeq);
    deadline->unlockWriters();
}

void quantap_dac_deadline_snap_gain(QuantapDACDeadline* deadline, float gain) {
    if (!deadline) return;
    postGain(deadline, kGainSnap, gain, 0);
}

void quantap_dac_deadline_fade(QuantapDACDeadline* deadline, float target, int frames) {
    if (!deadline) return;
    postGain(deadline, kGainFade, target, frames);
}

void quantap_dac_deadline_set_safety_ceiling(QuantapDACDeadline* deadline, float ceiling) {
    if (!deadline) return;
    const float clamped = std::isfinite(ceiling) ? std::min(1.f, std::max(0.f, ceiling)) : 0.f;
    deadline->safetyCeiling.store(clamped, std::memory_order_relaxed);
}

float quantap_dac_deadline_safety_ceiling(const QuantapDACDeadline* deadline) {
    if (!deadline) return 1.f;
    return deadline->safetyCeiling.load(std::memory_order_relaxed);
}

void quantap_dac_deadline_reset_preroll(QuantapDACDeadline* deadline) {
    if (!deadline) return;
    deadline->prerollEpoch.fetch_add(1, std::memory_order_release);
}

void quantap_dac_deadline_rendered_seq(
    QuantapDACDeadline* deadline, uint32_t* posted, uint32_t* rendered) {
    if (deadline == nullptr) {
        if (posted != nullptr) {
            *posted = 0;
        }
        if (rendered != nullptr) {
            *rendered = 0;
        }
        return;
    }
    if (posted != nullptr) {
        *posted = deadline->postedSeq.load(std::memory_order_acquire);
    }
    if (rendered != nullptr) {
        *rendered = deadline->renderedSeq.load(std::memory_order_acquire);
    }
}

int quantap_dac_render_busy(int statusReason, int preRollMet, int fadeFramesLeft) {
    if (fadeFramesLeft > 0) return 1;
    return statusReason == quantapDACStatusPreroll && preRollMet == 0 ? 1 : 0;
}

void quantap_dac_deadline_gain_snapshot(
    QuantapDACDeadline* deadline,
    float* gain,
    float* fadeTo,
    int* egressAccepting,
    int* silent,
    int* fadeFramesLeft) {
    if (!deadline) return;
    const GainSnap copy = deadline->snap.read();
    if (gain) *gain = copy.gain;
    if (fadeTo) *fadeTo = copy.fadeTo;
    if (egressAccepting) *egressAccepting = copy.egressAccepting;
    if (silent) {
        int quiet = copy.gain < 0.0005f && copy.fadeTo < 0.0005f;
        *silent = (!copy.egressAccepting || quiet) ? 1 : 0;
    }
    if (fadeFramesLeft) *fadeFramesLeft = copy.fadeFramesLeft;
}

void quantap_dac_deadline_take_peaks(QuantapDACDeadline* deadline, float* l, float* r) {
    if (!deadline) {
        if (l) *l = 0.f;
        if (r) *r = 0.f;
        return;
    }
    const float ll = QuantapDACDeadline::takePeakLatch(deadline->peakLatchL);
    const float rr = QuantapDACDeadline::takePeakLatch(deadline->peakLatchR);
    if (l) *l = ll;
    if (r) *r = rr;
}

void quantap_dac_deadline_peek_peaks(const QuantapDACDeadline* deadline, float* l, float* r) {
    if (!deadline) {
        if (l) *l = 0.f;
        if (r) *r = 0.f;
        return;
    }
    const float ll = QuantapDACDeadline::peekPeakLatch(deadline->peakLatchL);
    const float rr = QuantapDACDeadline::peekPeakLatch(deadline->peakLatchR);
    if (l) *l = ll;
    if (r) *r = rr;
}

int quantap_dac_deadline_hal_live(const QuantapDACDeadline* deadline) {
    if (!deadline) return 0;
    return deadline->halLive.load(std::memory_order_acquire);
}

int quantap_dac_deadline_status(const QuantapDACDeadline* deadline, QuantapDACStatus* out) {
    if (!deadline || !out) return 0;
    QuantapDACStatus copy = deadline->status.read();
    copy.halLive = deadline->halLive.load(std::memory_order_acquire);
    *out = copy;
    return copy.callbacks > 0 ? 1 : 0;
}

OSStatus quantapLocalDACAURender(
    void* inRefCon,
    AudioUnitRenderActionFlags*,
    const AudioTimeStamp* inTimeStamp,
    UInt32,
    UInt32 inNumberFrames,
    AudioBufferList* ioData) QUANTAP_RT {
    QuantapFTZScope ftz;
    if (!inRefCon) return noErr;
    return ((QuantapDACDeadline*)inRefCon)->render(ioData, inNumberFrames, quantap_timing_stamp_ns(inTimeStamp));
}

AURenderCallback quantapLocalDACRenderCallback(void) {
    return quantapLocalDACAURender;
}

} // extern "C"

extern "C" {

QuantapDACFillPeaks quantap_dac_fill_integer(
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
    uint32_t* ditherState,
    double* prevL,
    double* prevR) {
    Dither dither;
    if (ditherState != nullptr) {
        dither.state = *ditherState;
        if (prevL != nullptr) dither.prevL = *prevL;
        if (prevR != nullptr) dither.prevR = *prevR;
    }
    Peaks peaks = fillInteger(
        abl, packed, frames, gotFrames, pipeBPS,
        containerBytes, bits, alignedHigh,
        gain, gainEnd, dither);
    if (ditherState != nullptr) *ditherState = dither.state;
    if (prevL != nullptr) *prevL = dither.prevL;
    if (prevR != nullptr) *prevR = dither.prevR;
    QuantapDACFillPeaks out;
    out.peakL = peaks.l;
    out.peakR = peaks.r;
    return out;
}

double quantap_dac_gain_at(double from, double to, int frames, int index) {
    return gainAt(from, to, frames, index);
}

QuantapDACFillPeaks quantap_dac_fill_float(
    AudioBufferList* abl,
    const uint8_t* packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int pipeChannels,
    float gain,
    float gainEnd) {
    Peaks filled = fillFloat(abl, packed, frames, gotFrames, pipeBPS, pipeChannels, gain, gainEnd);
    QuantapDACFillPeaks out;
    out.peakL = filled.l;
    out.peakR = filled.r;
    return out;
}

#if QUANTAP_TEST_HOOKS
uint8_t* quantap_dac_deadline_test_scratch(QuantapDACDeadline* deadline, int* outBytes) {
    if (outBytes != nullptr) *outBytes = deadline != nullptr ? deadline->scratchBytes : 0;
    return deadline != nullptr ? deadline->scratch.get() : nullptr;
}
#endif

} // extern "C"
