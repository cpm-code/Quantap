#include "AudioDeadline.h"
#include "TapPathInternal.hpp"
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
#include "QuantapStereoInt24.hpp"
#include "QuantapPCMWord.hpp"
#include "TapIntegerIngressPlanar.hpp"

void tapPathBindPack(QuantapTapHandoff* handoff, int slotIndex) {
    if (handoff == nullptr || handoff->fn != quantapTapPathConsume) return;
    auto* path = static_cast<QuantapTapPath*>(handoff->ctx);
    if (path == nullptr) return;
    path->packHandoff = slotIndex >= 0 ? handoff : nullptr;
    path->packHandoffSlot = slotIndex;
}

/// The pack thread is joined. A probe still parked (2) is dropped here; one the
/// meter is classifying (3) reads handoff storage, so wait for it to finish.
void tapPathDetachProbeBorrows(QuantapTapHandoff* handoff) {
    if (handoff == nullptr || handoff->fn != quantapTapPathConsume) return;
    auto* path = static_cast<QuantapTapPath*>(handoff->ctx);
    if (path == nullptr) return;
    for (int i = 0; i < 2; i++) {
        ProbeSlot* slot = &path->probe[i];
        for (;;) {
            const int s = slot->state.load(std::memory_order_acquire);
            if (s == 0) break;
            if (s == 2) {
                int parked = 2;
                if (slot->state.compare_exchange_strong(parked, 1, std::memory_order_acq_rel)) {
                    if (slot->borrowHandoff == handoff) {
                        releaseProbeBorrow(slot);
                        slot->state.store(0, std::memory_order_release);
                    } else {
                        slot->state.store(2, std::memory_order_release);
                    }
                    break;
                }
                continue;
            }
            // The borrower holds the slot only while copying/releasing; yield until it settles.
            sched_yield();
        }
    }
}

int32_t loadPCMWord(const uint8_t* p, int container, int bits, int alignedHigh);

bool widenTapIntegerABLToPlanarFloatNeon(
    const AudioBufferList* abl,
    const QuantapTapPathPlan& plan,
    int frames,
    float* dstL,
    float* dstR) QUANTAP_RT {
    if (abl == nullptr || abl->mNumberBuffers < 1 || abl->mBuffers[0].mData == nullptr ||
        dstL == nullptr || dstR == nullptr || frames <= 0) {
        return false;
    }
    const int channels = std::max((int)plan.channels, 1);
    const int container = std::max((int)plan.containerBytes, 1);
    const int shift = quantap::pcm::lowAlignShift32(plan.bits, plan.alignedHigh);
    if (plan.planar) {
        const auto* left = (const uint8_t*)abl->mBuffers[0].mData;
        const auto* right = left;
        if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = (const uint8_t*)abl->mBuffers[1].mData;
        }
        int i = 0;
        if (container == 2) {
            const auto* l16 = reinterpret_cast<const int16_t*>(left);
            const auto* r16 = reinterpret_cast<const int16_t*>(right);
            for (; i + 4 <= frames; i += 4) {
                const int32x4_t wl = vmovl_s16(vld1_s16(l16 + i));
                const int32x4_t wr = vmovl_s16(vld1_s16(r16 + i));
                vst1q_f32(dstL + i, vcvtq_n_f32_s32(wl, 15));
                vst1q_f32(dstR + i, vcvtq_n_f32_s32(wr, 15));
            }
        } else if (container == 3) {
            for (; i + 4 <= frames; i += 4) {
                const int32x4_t wl = loadPlanarInt24x4(left + i * 3);
                const int32x4_t wr = loadPlanarInt24x4(right + i * 3);
                vst1q_f32(dstL + i, vcvtq_n_f32_s32(wl, 23));
                vst1q_f32(dstR + i, vcvtq_n_f32_s32(wr, 23));
            }
        } else if (container >= 4) {
            const auto* l32 = reinterpret_cast<const int32_t*>(left);
            const auto* r32 = reinterpret_cast<const int32_t*>(right);
            for (; i + 4 <= frames; i += 4) {
                int32x4_t wl = vld1q_s32(l32 + i);
                int32x4_t wr = vld1q_s32(r32 + i);
                alignLow32StereoToLJ4(wl, wr, shift);
                vst1q_f32(dstL + i, vcvtq_n_f32_s32(wl, 31));
                vst1q_f32(dstR + i, vcvtq_n_f32_s32(wr, 31));
            }
        }
        for (; i < frames; ++i) {
            const int32_t wl = loadPCMWord(left + i * container, container, plan.bits, plan.alignedHigh);
            const int32_t wr = loadPCMWord(right + i * container, container, plan.bits, plan.alignedHigh);
            dstL[i] = (float)wl / quantap::pcm::kInt32FullScaleF;
            dstR[i] = (float)wr / quantap::pcm::kInt32FullScaleF;
        }
        return true;
    }
    const auto* src = (const uint8_t*)abl->mBuffers[0].mData;
    const int stride = container * channels;
    int i = 0;
    if (channels == 2 && container == 2) {
        const auto* s16 = reinterpret_cast<const int16_t*>(src);
        for (; i + 8 <= frames; i += 8) {
            const int16x8x2_t z = vld2q_s16(s16 + i * 2);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(z.val[0])), 15));
            vst1q_f32(dstL + i + 4, vcvtq_n_f32_s32(vmovl_s16(vget_high_s16(z.val[0])), 15));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(z.val[1])), 15));
            vst1q_f32(dstR + i + 4, vcvtq_n_f32_s32(vmovl_s16(vget_high_s16(z.val[1])), 15));
        }
    } else if (channels == 2 && container == 3) {
        for (; i + 4 <= frames; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(src + i * 6);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(z.left, 23));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(z.right, 23));
        }
    } else if (channels == 2 && container == 4) {
        const auto* s32 = reinterpret_cast<const int32_t*>(src);
        for (; i + 4 <= frames; i += 4) {
            int32x4x2_t z = vld2q_s32(s32 + i * 2);
            alignLow32StereoToLJ4(z.val[0], z.val[1], shift);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(z.val[0], 31));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(z.val[1], 31));
        }
    }
    for (; i < frames; ++i) {
        const uint8_t* frame = src + i * stride;
        const int32_t wl = loadPCMWord(frame, container, plan.bits, plan.alignedHigh);
        const int32_t wr = channels > 1 ? loadPCMWord(frame + container, container, plan.bits, plan.alignedHigh) : wl;
        dstL[i] = (float)wl / quantap::pcm::kInt32FullScaleF;
        dstR[i] = (float)wr / quantap::pcm::kInt32FullScaleF;
    }
    return true;
}
