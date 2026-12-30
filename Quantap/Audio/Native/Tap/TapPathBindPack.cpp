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
        size_t availBytes = static_cast<size_t>(abl->mBuffers[0].mDataByteSize);
        if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = (const uint8_t*)abl->mBuffers[1].mData;
            availBytes = std::min(availBytes, static_cast<size_t>(abl->mBuffers[1].mDataByteSize));
        }
        const size_t maxFrames = availBytes / static_cast<size_t>(container);
        if (static_cast<size_t>(frames) > maxFrames) {
            frames = static_cast<int>(maxFrames);
        }
        if (frames <= 0) return false;
        int i = 0;
        if (container == 2) {
            for (; i + 4 <= frames; i += 4) {
                const int32x4_t wl = vmovl_s16(vreinterpret_s16_u8(vld1_u8(left + i * 2)));
                const int32x4_t wr = vmovl_s16(vreinterpret_s16_u8(vld1_u8(right + i * 2)));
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
            for (; i + 4 <= frames; i += 4) {
                int32x4_t wl = vreinterpretq_s32_u8(vld1q_u8(left + i * 4));
                int32x4_t wr = vreinterpretq_s32_u8(vld1q_u8(right + i * 4));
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
    const size_t maxFrames = static_cast<size_t>(abl->mBuffers[0].mDataByteSize) / static_cast<size_t>(stride);
    if (static_cast<size_t>(frames) > maxFrames) {
        frames = static_cast<int>(maxFrames);
    }
    if (frames <= 0) return false;
    int i = 0;
    if (channels == 2 && container == 2) {
        for (; i + 8 <= frames; i += 8) {
            const int16x8_t raw0 = vreinterpretq_s16_u8(vld1q_u8(src + i * 4));
            const int16x8_t raw1 = vreinterpretq_s16_u8(vld1q_u8(src + i * 4 + 16));
            const int16x8_t l16 = vuzp1q_s16(raw0, raw1);
            const int16x8_t r16 = vuzp2q_s16(raw0, raw1);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(l16)), 15));
            vst1q_f32(dstL + i + 4, vcvtq_n_f32_s32(vmovl_high_s16(l16), 15));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(r16)), 15));
            vst1q_f32(dstR + i + 4, vcvtq_n_f32_s32(vmovl_high_s16(r16), 15));
        }
    } else if (channels == 2 && container == 3) {
        for (; i + 4 <= frames; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(src + i * 6);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(z.left, 23));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(z.right, 23));
        }
    } else if (channels == 2 && container == 4) {
        for (; i + 4 <= frames; i += 4) {
            const int32x4_t raw0 = vreinterpretq_s32_u8(vld1q_u8(src + i * 8));
            const int32x4_t raw1 = vreinterpretq_s32_u8(vld1q_u8(src + i * 8 + 16));
            int32x4_t wl = vuzp1q_s32(raw0, raw1);
            int32x4_t wr = vuzp2q_s32(raw0, raw1);
            alignLow32StereoToLJ4(wl, wr, shift);
            vst1q_f32(dstL + i, vcvtq_n_f32_s32(wl, 31));
            vst1q_f32(dstR + i, vcvtq_n_f32_s32(wr, 31));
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
