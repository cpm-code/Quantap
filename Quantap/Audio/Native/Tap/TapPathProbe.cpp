#include "AudioDeadline.h"
#include "TapPathInternal.hpp"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapInt24HasSample.hpp"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"

static void classifyProbeFloatSlot(
    QuantapTapPath* path,
    const ProbeSlot* slot,
    const uint8_t* dst,
    QuantapTapProbeView* view,
    QuantapGridVerdict& verdict) QUANTAP_RT {
    const int frames = slot->frames;
    const int channels = slot->channels > 0 ? slot->channels : 1;
    if (slot->planar) {
        const int planes = view->numberBuffers < channels ? view->numberBuffers : channels;
        float peakL = 0;
        float peakR = 0;
        QuantapGridVerdict combined{};
        combined.kind = quantapGridSilence;
        combined.tapBitDepth = 24;
        if (frames >= 16) {
            for (int b = 0; b < planes; b++) {
                if (view->bytes[b] <= 0) continue;
                const auto* ptr = reinterpret_cast<const float*>(dst + view->offset[b]);
                const int count = view->bytes[b] / (int)sizeof(float);
                const int n = count < frames ? count : frames;
                const float planePeak = probeMaxMag(ptr, 1, n);
                if (b == 0)
                    peakL = planePeak;
                else if (b == 1)
                    peakR = planePeak;
                QuantapGridVerdict part{};
                probeOneFloat(path, ptr, n, 1, planePeak, &part);
                foldProbeLSB(path, &part, view);
                quantap_grid_merge(&combined, &part);
            }
            verdict = combined;
        } else if (planes > 0 && view->bytes[0] > 0) {
            const auto* ptr = reinterpret_cast<const float*>(dst + view->offset[0]);
            peakL = probeMaxMag(ptr, 1, frames);
            if (planes > 1 && view->bytes[1] > 0) {
                peakR = probeMaxMag(reinterpret_cast<const float*>(dst + view->offset[1]), 1, frames);
            }
        }
        // Grid vote sees raw CATap; VU peaks are grid k/scale.
        const int peakBits = verdict.tapBitDepth <= 16 ? 16 : 24;
        verdict.peakL = gridSnapMag(peakL, peakBits);
        verdict.peakR = gridSnapMag(channels > 1 ? peakR : peakL, peakBits);
        verdict.frames = frames;
    } else if (view->bytes[0] > 0) {
        const auto* ptr = reinterpret_cast<const float*>(dst + view->offset[0]);
        const float peakL = probeMaxMag(ptr, channels, frames);
        const float peakR = channels > 1 ? probeMaxMag(ptr + 1, channels, frames) : peakL;
        if (frames >= 16) {
            const int n = frames * channels;
            const float known = peakL > peakR ? peakL : peakR;
            probeOneFloat(path, ptr, n, 1, known, &verdict);
            foldProbeLSB(path, &verdict, view);
        }
        const int peakBits = verdict.tapBitDepth <= 16 ? 16 : 24;
        verdict.peakL = gridSnapMag(peakL, peakBits);
        verdict.peakR = gridSnapMag(peakR, peakBits);
        verdict.frames = frames;
    }
    if (frames >= 16) {
        const int window = quantap_grid_thresholds().windowFrames;
        if (verdict.kind == quantapGridSilence) {
            verdict.silentWindow = quantap_silence_fold(&path->silenceAcc, 1, verdict.samples, window);
        } else if (verdict.kind == quantapGridTooQuiet || verdict.kind == quantapGridOn || verdict.kind == quantapGridOff) {
            verdict.silentWindow = quantap_silence_fold(&path->silenceAcc, 0, 0, window);
        }
    }
}

static void classifyProbeIntegerSlot(
    const ProbeSlot* slot,
    const uint8_t* dst,
    const QuantapTapProbeView* view,
    QuantapGridVerdict& verdict) QUANTAP_RT {
    const int frames = slot->frames;
    const int channels = slot->channels > 0 ? slot->channels : 1;
    const int container = slot->containerBytes > 0 ? slot->containerBytes : 1;
    const uint8_t* base = dst + view->offset[0];
    const int probes = frames < 32 ? frames : 32;
    float peakL = 0;
    float peakR = 0;
    for (int probe = 0; probe < probes; probe++) {
        int frameIndex = frames - 1;
        if (probes > 1) frameIndex = (probe * frames) / probes;
        if (frameIndex >= frames) frameIndex = frames - 1;
        if (slot->planar) {
            const uint8_t* left = base + frameIndex * container;
            const uint8_t* right = left;
            if (channels > 1 && view->numberBuffers > 1 && view->bytes[1] > 0) {
                right = dst + view->offset[1] + frameIndex * container;
            }
            considerWord(loadPCMWord(left, container, slot->bits, slot->alignedHigh), &peakL);
            considerWord(loadPCMWord(right, container, slot->bits, slot->alignedHigh), &peakR);
        } else {
            const uint8_t* frame = base + frameIndex * container * channels;
            considerWord(loadPCMWord(frame, container, slot->bits, slot->alignedHigh), &peakL);
            const int32_t wr = channels > 1
                                   ? loadPCMWord(frame + container, container, slot->bits, slot->alignedHigh)
                                   : loadPCMWord(frame, container, slot->bits, slot->alignedHigh);
            considerWord(wr, &peakR);
        }
    }
    verdict.peakL = peakL;
    verdict.peakR = channels > 1 ? peakR : peakL;
    verdict.frames = frames;
    if (frames >= 16) {
        verdict.kind = quantapGridInteger;
        verdict.containerBits = slot->bits >= 24 ? 24 : 16;
    }
}

static void classifyProbeSlot(
    QuantapTapPath* path,
    const ProbeSlot* slot,
    const uint8_t* dst,
    QuantapTapProbeView* view) QUANTAP_RT {
    QuantapGridVerdict verdict{};
    verdict.kind = quantapGridEmpty;
    verdict.tapBitDepth = 24;
    verdict.frames = slot->frames;
    if (slot->isFloat && slot->containerBytes >= 4 && slot->frames > 0 && view->numberBuffers > 0) {
        classifyProbeFloatSlot(path, slot, dst, view, verdict);
    } else if (!slot->isFloat && slot->frames > 0 && view->numberBuffers > 0 && view->bytes[0] > 0) {
        classifyProbeIntegerSlot(slot, dst, view, verdict);
    }
    view->verdict = verdict;
}

extern "C" int quantap_tap_path_take_probe(QuantapTapPath* path, uint8_t* dst, int dstBytes, QuantapTapProbeView* view) {
    if (path == nullptr || view == nullptr) return 0;
    const bool wantCopy = dst != nullptr && dstBytes > 0;
    for (int i = 0; i < 2; i++) {
        int expected = 2;
        if (!path->probe[i].state.compare_exchange_strong(expected, 3, std::memory_order_acq_rel)) continue;
        ProbeSlot* slot = &path->probe[i];
        int used = 0;
        QuantapTapProbeView out{};
        out.numberBuffers = (int)slot->numberBuffers;
        if (out.numberBuffers > 8) out.numberBuffers = 8;
        bool overflow = false;
        const uint8_t* liveBase = slot->classifyBase != nullptr ? slot->classifyBase : slot->storage.get();
        for (int b = 0; b < out.numberBuffers; b++) {
            int size = (int)slot->buffers[b].mDataByteSize;
            if (size < 0) {
                overflow = true;
                break;
            }
            if (wantCopy && used > dstBytes - size) {
                overflow = true;
                break;
            }
            if (wantCopy && size > 0 && slot->buffers[b].mData != nullptr) {
                std::memcpy(dst + used, slot->buffers[b].mData, (size_t)size);
            }
            out.channels[b] = (int)slot->buffers[b].mNumberChannels;
            out.bytes[b] = size;
            // Classify from slot storage in place; dst offsets only for PCM-trace.
            if (slot->buffers[b].mData != nullptr && liveBase != nullptr) {
                out.offset[b] = (int)((const uint8_t*)slot->buffers[b].mData - liveBase);
            } else {
                out.offset[b] = used;
            }
            used += size > 0 ? size : 0;
        }
        if (!overflow) {
            const uint8_t* base = wantCopy ? dst : liveBase;
            if (wantCopy) {
                // Retarget offsets into the caller buffer for classify + dump.
                int off = 0;
                for (int b = 0; b < out.numberBuffers; b++) {
                    out.offset[b] = off;
                    off += out.bytes[b] > 0 ? out.bytes[b] : 0;
                }
            }
            classifyProbeSlot(path, slot, base, &out);
        }
        slot->classifyBase = nullptr;
        slot->state.store(0, std::memory_order_release);
        if (overflow) return 0;
        *view = out;
        return 1;
    }
    return 0;
}

int32_t loadPCMWord(const uint8_t* p, int container, int bits, int alignedHigh);

/// Contiguous float any-nonzero. NEON 4-wide; NaN ≠ 0 matches scalar.
static int floatHasSample(const float* s, int n) {
    if (s == nullptr || n <= 0) return 0;
    int i = 0;
    const int n4 = n & ~3;
    const float32x4_t zero = vdupq_n_f32(0.f);
    for (; i < n4; i += 4) {
        const float32x4_t v = vld1q_f32(s + i);
        // Lane mask is all-ones when ≠ 0 (NaN compares unequal → nonzero).
        const uint32x4_t nz = vmvnq_u32(vceqq_f32(v, zero));
        if (vmaxvq_u32(nz) != 0) return 1;
    }
    for (; i < n; i++) {
        if (s[i] != 0.f) return 1;
    }
    return 0;
}

/// Raw int32 words any-nonzero (bits≥32 or alignedHigh int32 containers).
static int int32HasSample(const int32_t* s, int n) {
    if (s == nullptr || n <= 0) return 0;
    int i = 0;
    const int n4 = n & ~3;
    const int32x4_t zero = vdupq_n_s32(0);
    for (; i < n4; i += 4) {
        const int32x4_t v = vld1q_s32(s + i);
        const uint32x4_t nz = vmvnq_u32(vceqq_s32(v, zero));
        if (vmaxvq_u32(nz) != 0) return 1;
    }
    for (; i < n; i++) {
        if (s[i] != 0) return 1;
    }
    return 0;
}

/// Contiguous int16 samples any-nonzero (container==2 → loadPCMWord ≠ 0 iff s≠0).
static int int16HasSample(const int16_t* s, int n) {
    if (s == nullptr || n <= 0) return 0;
    int i = 0;
    const int n8 = n & ~7;
    const int16x8_t zero = vdupq_n_s16(0);
    for (; i < n8; i += 8) {
        const int16x8_t v = vld1q_s16(s + i);
        const uint16x8_t nz = vmvnq_u16(vceqq_s16(v, zero));
        if (vmaxvq_u16(nz) != 0) return 1;
    }
    for (; i < n; i++) {
        if (s[i] != 0) return 1;
    }
    return 0;
}

int bufferHasSample(const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames) {
    if (abl == nullptr || plan == nullptr || frames <= 0) return 0;
    int channels = std::max((int)plan->channels, 1);
    if (plan->isFloat && plan->containerBytes >= 4) {
        if (plan->planar) {
            int buffers = std::min((int)abl->mNumberBuffers, channels);
            for (int b = 0; b < buffers; b++) {
                const auto* s = (const float*)abl->mBuffers[b].mData;
                if (floatHasSample(s, frames)) return 1;
            }
            return 0;
        }
        const auto* s = (const float*)abl->mBuffers[0].mData;
        return floatHasSample(s, frames * channels);
    }
    int container = std::max((int)plan->containerBytes, 1);
    // Fast NEON paths for word-aligned containers where nonzero word == sounded.
    const int rawInt32 = container >= 4 && (plan->bits >= 32 || plan->alignedHigh);
    const int rawInt16 = container == 2;
    if (rawInt32 || rawInt16) {
        if (plan->planar) {
            int buffers = std::min((int)abl->mNumberBuffers, channels);
            for (int b = 0; b < buffers; b++) {
                const void* data = abl->mBuffers[b].mData;
                if (data == nullptr) continue;
                if (rawInt32) {
                    if (int32HasSample((const int32_t*)data, frames)) return 1;
                } else if (int16HasSample((const int16_t*)data, frames)) {
                    return 1;
                }
            }
            return 0;
        }
        const void* data = abl->mBuffers[0].mData;
        if (data == nullptr) return 0;
        const int n = frames * channels;
        if (rawInt32) return int32HasSample((const int32_t*)data, n);
        return int16HasSample((const int16_t*)data, n);
    }
    const int packed24 = container == 3;
    const int low24 = container == 4 && plan->bits > 16 && plan->bits < 32 && !plan->alignedHigh;
    if (packed24 || low24) {
        if (plan->planar) {
            int buffers = std::min((int)abl->mNumberBuffers, channels);
            for (int b = 0; b < buffers; b++) {
                const void* data = abl->mBuffers[b].mData;
                if (data == nullptr) continue;
                if (packed24) {
                    if (tap_int24_sample::packedHasSample((const uint8_t*)data, frames)) return 1;
                } else if (tap_int24_sample::low24In32HasSample((const int32_t*)data, frames)) {
                    return 1;
                }
            }
            return 0;
        }
        const void* data = abl->mBuffers[0].mData;
        if (data == nullptr) return 0;
        const int n = frames * channels;
        if (packed24) return tap_int24_sample::packedHasSample((const uint8_t*)data, n);
        return tap_int24_sample::low24In32HasSample((const int32_t*)data, n);
    }
    if (plan->planar) {
        int buffers = std::min((int)abl->mNumberBuffers, channels);
        for (int b = 0; b < buffers; b++) {
            const auto* s = (const uint8_t*)abl->mBuffers[b].mData;
            if (s == nullptr) continue;
            for (int i = 0; i < frames; i++) {
                if (loadPCMWord(s + i * container, container, plan->bits, plan->alignedHigh) != 0) {
                    return 1;
                }
            }
        }
        return 0;
    }
    const auto* src = (const uint8_t*)abl->mBuffers[0].mData;
    if (src == nullptr) return 0;
    int stride = container * channels;
    for (int i = 0; i < frames; i++) {
        const uint8_t* frame = src + i * stride;
        for (int c = 0; c < channels; c++) {
            if (loadPCMWord(frame + c * container, container, plan->bits, plan->alignedHigh) != 0) {
                return 1;
            }
        }
    }
    return 0;
}

/// Publish `next` only when the packed word is still `expect`. Returns the
/// word that won (next on success, the concurrent publish on failure).
int publishEgressHold(QuantapTapPath* path, int expect, int next) {
    int seen = expect;
    if (path->egressHold.compare_exchange_strong(
            seen, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return next;
    }
    return seen;
}
