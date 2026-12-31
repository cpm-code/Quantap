#include "AudioDeadline.h"
#include "TapPathInternal.hpp"
#include "TapPackRatePolicy.hpp"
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
#include "QuantapPCMWord.hpp"
#include "TapABLInt24Peaks.hpp"
#include "TapIntegerIngressPlanar.hpp"
#include "TapIntegerIngressInterleaved.hpp"
#include "MixPlaybackBridge.h"

#include <sched.h>
#include <time.h>

/// `egressHold` low 8 bits: 0 open, 1->2 wait zero then sample, 3->4 seek scrub splice.
int egressHoldAllowsWrite(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan* plan,
    int frames) {
    int word = path->egressHold.load(std::memory_order_acquire);
    int hold = word & kEgressHoldMask;
    if (hold == 0) return 1;
    const int off = path->slidingGrid != nullptr && quantap_sliding_grid_ioproc_votes_step(path->slidingGrid) != 0;
    if (hold == 3) {
        if ((word & kEgressScrubBit) == 0) return 0;
        if (off) {
            publishEgressHold(path, word, 4);
            return 0;
        }
        if (!bufferHasSample(abl, plan, frames)) {
            publishEgressHold(path, word, 2);
        }
        return 0;
    }
    if (hold == 4) {
        if (off) return 0;
        if (!plan->ingestOn) return 0;
        return (publishEgressHold(path, word, 0) & kEgressHoldMask) == 0;
    }
    int sounded = bufferHasSample(abl, plan, frames);
    if (!sounded) {
        if (hold == 1) publishEgressHold(path, word, 2);
        return 0;
    }
    if (hold == 1) return 0;
    if (!plan->ingestOn) return 0;
    return (publishEgressHold(path, word, 0) & kEgressHoldMask) == 0;
}

int gaplessKeepMatches(double packHz) {
    const double locked = quantap_audio_locked_hz();
    return quantap::tap_pack::mayGaplessKeep(
        packHz, locked, kPCMMinRate, quantap_hal_rate_matches(packHz, locked) != 0);
}

extern "C" void quantap_tap_path_arm_egress_on_first_sample(QuantapTapPath* path) {
    if (path != nullptr) path->egressHold.store(1, std::memory_order_release);
}

extern "C" void quantap_tap_path_arm_egress_for_seek(QuantapTapPath* path) {
    if (path == nullptr) return;
    path->egressHold.store(3, std::memory_order_release);
}

extern "C" void quantap_tap_path_note_seek_scrub_issued(QuantapTapPath* path) {
    if (path != nullptr) path->egressHold.fetch_or(kEgressScrubBit, std::memory_order_release);
}

extern "C" void quantap_tap_path_disarm_egress_hold(QuantapTapPath* path) {
    if (path == nullptr) return;
    path->egressHold.store(0, std::memory_order_release);
}

extern "C" int32_t quantap_tap_path_wait_pack_idle(QuantapTapPath* path, uint64_t timeoutNs) {
    if (path == nullptr) return 0;
    const uint64_t deadlineNs = quantap_now_ns() + timeoutNs;
    while (path->musicInFlight.load(std::memory_order_seq_cst) != 0) {
        if (quantap_now_ns() >= deadlineNs) return -1;
        sched_yield();
    }
    return 0;
}

extern "C" int quantap_tap_path_egress_hold_state(const QuantapTapPath* path) {
    return path == nullptr ? 0 : path->egressHold.load(std::memory_order_acquire) & kEgressHoldMask;
}

void noteIngress(QuantapTapPath* path, float l, float r) {
    float cur = path->ingressL.load(std::memory_order_relaxed);
    while (l > cur && !path->ingressL.compare_exchange_weak(cur, l, std::memory_order_relaxed)) {
    }
    cur = path->ingressR.load(std::memory_order_relaxed);
    while (r > cur && !path->ingressR.compare_exchange_weak(cur, r, std::memory_order_relaxed)) {
    }
    const float peak = (l > r ? l : r);
    path->huntTapPeak.store(
        std::isfinite(peak) && peak > 0.f ? peak : 0.f, std::memory_order_relaxed);
}

void noteZeroRun(QuantapTapPath* path, float l, float r, int frames) QUANTAP_RT {
    if (l != 0.f || r != 0.f) {
        path->ingressZeroRunFrames.store(0, std::memory_order_relaxed);
        return;
    }
    const uint32_t run = path->ingressZeroRunFrames.load(std::memory_order_relaxed);
    const auto add = static_cast<uint32_t>(frames);
    path->ingressZeroRunFrames.store(run > UINT32_MAX - add ? UINT32_MAX : run + add, std::memory_order_relaxed);
}

int32_t loadPCMWord(const uint8_t* p, int container, int bits, int alignedHigh) {
    return quantap::pcm::loadLJ(p, container, bits, alignedHigh);
}

void considerWord(int32_t w, float* peak) {
    float a = std::fabs((float)w / quantap::pcm::kInt32FullScaleF);
    if (a > *peak) *peak = a;
}

void ablPeaks(const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, float* peakL, float* peakR) {
    float pl = 0, pr = 0;
    const int channels = std::max((int)plan.channels, 1);
    const bool split = plan.planar && channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr;
    const auto* base = (const uint8_t*)abl->mBuffers[0].mData;
    const auto* right = split ? (const uint8_t*)abl->mBuffers[1].mData : base;
    const int step = plan.planar ? 1 : channels;
    const int rOff = !plan.planar && channels > 1 ? 1 : 0;
    if (base != nullptr && frames > 0 && plan.isFloat && plan.containerBytes >= 4) {
        if (!plan.planar && channels == 2) {
            const auto* f = reinterpret_cast<const float*>(base);
            float32x4_t maxL = vdupq_n_f32(0.0f);
            float32x4_t maxR = vdupq_n_f32(0.0f);
            int i = 0;
            for (; i + 4 <= frames; i += 4) {
                const float32x4x2_t s = vld2q_f32(f + static_cast<size_t>(i) * 2);
                maxL = vmaxq_f32(maxL, vabsq_f32(s.val[0]));
                maxR = vmaxq_f32(maxR, vabsq_f32(s.val[1]));
            }
            pl = vmaxvq_f32(maxL);
            pr = vmaxvq_f32(maxR);
            for (; i < frames; ++i) {
                const float al = std::fabs(f[i * 2]);
                const float ar = std::fabs(f[i * 2 + 1]);
                if (al > pl) pl = al;
                if (ar > pr) pr = ar;
            }
        } else {
            const auto n = (vDSP_Length)frames;
            vDSP_maxmgv(reinterpret_cast<const float*>(base), step, &pl, n);
            vDSP_maxmgv(reinterpret_cast<const float*>(right) + rOff, step, &pr, n);
        }
    } else if (base != nullptr && frames > 0 && !plan.isFloat) {
        const int c = std::max((int)plan.containerBytes, 1);
        uint32_t maxL = 0;
        uint32_t maxR = 0;
        int i = 0;
        if (!plan.planar && channels == 2 && c == 2) {
            const auto* s16 = reinterpret_cast<const int16_t*>(base);
            uint16x8_t accL = vdupq_n_u16(0);
            uint16x8_t accR = vdupq_n_u16(0);
            for (; i + 8 <= frames; i += 8) {
                const int16x8x2_t z = vld2q_s16(s16 + i * 2);
                accL = quantap::pcm::accumulateAbsPeakS16x8(accL, z.val[0]);
                accR = quantap::pcm::accumulateAbsPeakS16x8(accR, z.val[1]);
            }
            if (i > 0) {
                maxL = std::max(maxL, static_cast<uint32_t>(quantap::pcm::horizontalPeakU16x8(accL)) << 16);
                maxR = std::max(maxR, static_cast<uint32_t>(quantap::pcm::horizontalPeakU16x8(accR)) << 16);
            }
        } else if (!plan.planar && channels == 2 && c == 4) {
            const auto* s32 = reinterpret_cast<const int32_t*>(base);
            const int shift = quantap::pcm::lowAlignShift32(plan.bits, plan.alignedHigh);
            int32x4_t accL = vdupq_n_s32(0);
            int32x4_t accR = vdupq_n_s32(0);
            for (; i + 4 <= frames; i += 4) {
                int32x4x2_t z = vld2q_s32(s32 + i * 2);
                alignLow32StereoToLJ4(z.val[0], z.val[1], shift);
                accL = vmaxq_s32(accL, vqabsq_s32(z.val[0]));
                accR = vmaxq_s32(accR, vqabsq_s32(z.val[1]));
            }
            maxL = std::max(maxL, static_cast<uint32_t>(vmaxvq_s32(accL)));
            maxR = std::max(maxR, static_cast<uint32_t>(vmaxvq_s32(accR)));
        } else if (plan.planar && c == 2) {
            const auto* l16 = reinterpret_cast<const int16_t*>(base);
            const auto* r16 = reinterpret_cast<const int16_t*>(right);
            uint16x8_t accL = vdupq_n_u16(0);
            uint16x8_t accR = vdupq_n_u16(0);
            for (; i + 8 <= frames; i += 8) {
                accL = quantap::pcm::accumulateAbsPeakS16x8(accL, vld1q_s16(l16 + i));
                accR = quantap::pcm::accumulateAbsPeakS16x8(accR, vld1q_s16(r16 + i));
            }
            if (i > 0) {
                maxL = std::max(maxL, static_cast<uint32_t>(quantap::pcm::horizontalPeakU16x8(accL)) << 16);
                maxR = std::max(maxR, static_cast<uint32_t>(quantap::pcm::horizontalPeakU16x8(accR)) << 16);
            }
        } else if (plan.planar && c == 4) {
            const auto* l32 = reinterpret_cast<const int32_t*>(base);
            const auto* r32 = reinterpret_cast<const int32_t*>(right);
            const int shift = quantap::pcm::lowAlignShift32(plan.bits, plan.alignedHigh);
            int32x4_t accL = vdupq_n_s32(0);
            int32x4_t accR = vdupq_n_s32(0);
            for (; i + 4 <= frames; i += 4) {
                int32x4_t vl = vld1q_s32(l32 + i);
                int32x4_t vr = vld1q_s32(r32 + i);
                alignLow32StereoToLJ4(vl, vr, shift);
                accL = vmaxq_s32(accL, vqabsq_s32(vl));
                accR = vmaxq_s32(accR, vqabsq_s32(vr));
            }
            maxL = std::max(maxL, static_cast<uint32_t>(vmaxvq_s32(accL)));
            maxR = std::max(maxR, static_cast<uint32_t>(vmaxvq_s32(accR)));
        }
        pl = static_cast<float>(maxL) / quantap::pcm::kInt32FullScaleF;
        pr = static_cast<float>(maxR) / quantap::pcm::kInt32FullScaleF;
        if (c == 3 && (plan.planar || channels <= 2)) {
            if (plan.planar || channels <= 1)
                i = tap_abl_int24::planarBody(base, right, frames, pl, pr);
            else
                i = tap_abl_int24::interleavedStereoBody(base, frames, pl, pr);
        }
        for (; i < frames; i++) {
            considerWord(loadPCMWord(base + i * step * c, c, plan.bits, plan.alignedHigh), &pl);
            considerWord(loadPCMWord(right + (i * step + rOff) * c, c, plan.bits, plan.alignedHigh), &pr);
        }
    }
    *peakL = pl;
    *peakR = pr;
}

bool packIntegerIngress(
    const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames,
    uint8_t* out, float* peakL, float* peakR) {
    if (abl == nullptr || plan == nullptr || out == nullptr || frames <= 0) return false;
    int container = std::max((int)plan->containerBytes, 1);
    int channels = std::max((int)plan->channels, 1);
    auto* dst = reinterpret_cast<int32_t*>(out);
    float pl = 0, pr = 0;
    if (plan->planar) {
        if (abl->mNumberBuffers < 1 || abl->mBuffers[0].mData == nullptr) return false;
        const auto* left = (const uint8_t*)abl->mBuffers[0].mData;
        const uint8_t* right = left;
        if (channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = (const uint8_t*)abl->mBuffers[1].mData;
        }
        packPlanarIntegerIngress(
            left, right, container, plan->bits, plan->alignedHigh, frames, dst, &pl, &pr);
    } else {
        if (abl->mBuffers[0].mData == nullptr) return false;
        const auto* src = (const uint8_t*)abl->mBuffers[0].mData;
        packInterleavedIntegerIngress(
            src, container, channels, plan->bits, plan->alignedHigh, frames, dst, &pl, &pr);
    }
    if (peakL) *peakL = pl;
    if (peakR) *peakR = pr;
    return true;
}

extern "C" void quantap_tap_path_take_ingress_peaks(QuantapTapPath* path, float* l, float* r) {
    float ll = 0, rr = 0;
    if (path != nullptr) {
        ll = path->ingressL.exchange(0, std::memory_order_relaxed);
        rr = path->ingressR.exchange(0, std::memory_order_relaxed);
    }
    if (l) *l = ll;
    if (r) *r = rr;
}

extern "C" void quantap_tap_path_set_spectrum(
    QuantapTapPath* path,
    QuantapSpectrumTapFn,
    void*,
    uint32_t* armed) {
    if (path == nullptr) return;
    path->spectrumArmed.store(armed, std::memory_order_release);
}

extern "C" void quantap_tap_path_set_grid_hunt(
    QuantapTapPath* path,
    QuantapGridHunt* hunt,
    uint64_t* cadenceWindowSeq,
    QuantapGridHuntWakeFn wake,
    void* wakeCtx) {
    if (path == nullptr) return;
    QuantapGridHunt* prev = path->gridHunt.load(std::memory_order_acquire);
    if (prev != nullptr && prev != hunt &&
        path->gridHuntLeaseHeld.exchange(0, std::memory_order_acq_rel) == 1) {
        quantap_grid_hunt_lease(prev, 0);
    }
    path->cadenceWindowSeq.store(cadenceWindowSeq, std::memory_order_release);
    path->gridHunt.store(hunt, std::memory_order_release);
    path->huntWakeCtx.store(wakeCtx, std::memory_order_relaxed);
    path->huntWake.store(wake, std::memory_order_release);
    if (hunt != nullptr &&
        (path->sideThreadLive.load(std::memory_order_acquire) != 0 ||
         path->packThreadsLive.load(std::memory_order_acquire) > 0) &&
        path->gridHuntLeaseHeld.exchange(1, std::memory_order_acq_rel) == 0) {
        quantap_grid_hunt_lease(hunt, 1);
    }
}

extern "C" void quantap_tap_path_set_hunt_sensors(
    QuantapTapPath* path,
    int modified24,
    int silent,
    float messyRate,
    float meanBest,
    int musicIO,
    int prove, int softFeed) {
    if (path == nullptr) return;
    path->huntModified24.store(modified24 ? 1 : 0, std::memory_order_relaxed);
    path->huntSilent.store(silent ? 1 : 0, std::memory_order_relaxed);
    float m = std::isfinite(messyRate) ? messyRate : 0.f;
    if (m < 0.f) m = 0.f;
    path->huntMessyRate.store(m, std::memory_order_relaxed);
    float mean = std::isfinite(meanBest) ? meanBest : 0.f;
    if (mean < 0.f) mean = 0.f;
    path->huntMeanBest.store(mean, std::memory_order_relaxed);
    path->huntMusicIO.store(musicIO ? 1 : 0, std::memory_order_relaxed);
    path->huntProve.store(prove ? 1 : 0, std::memory_order_relaxed);
    path->huntSoftFeed.store(softFeed ? 1 : 0, std::memory_order_relaxed);
}

extern "C" void quantap_tap_path_set_hunt_music_io(QuantapTapPath* path, int musicIO) {
    if (path == nullptr) return;
    path->huntMusicIO.store(musicIO ? 1 : 0, std::memory_order_relaxed);
}

extern "C" void quantap_tap_path_set_hunt_tap_native_hz(QuantapTapPath* path, double tapHz) {
    if (path == nullptr) return;
    double hz = 0;
    if (std::isfinite(tapHz) && tapHz >= kPCMMinRate) hz = tapHz;
    path->huntTapNativeHz.store(hz, std::memory_order_relaxed);
}

extern "C" int32_t quantap_tap_path_set_input_source(QuantapTapPath* path, int32_t synthetic) {
    if (path == nullptr) return -1;
    if (synthetic != 0 && synthetic != 1) return -1;
    // Publish first, then drain: a Music entry that read the old source is counted in musicInFlight.
    path->inputSource.store(synthetic, std::memory_order_seq_cst);
    if (synthetic == 0) return 0;
    if (quantap_tap_path_wait_pack_idle(path, 50'000'000) == 0) return 0;
    path->inputSource.store(0, std::memory_order_seq_cst);
    static std::atomic_flag logged = ATOMIC_FLAG_INIT;
    if (!logged.test_and_set(std::memory_order_relaxed)) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "tap-path synthetic-block reason=music-in-flight");
    }
    return -1;
}
#if QUANTAP_TEST_HOOKS
extern "C" void quantap_tap_path_test_set_music_in_flight(QuantapTapPath* path, int32_t value) {
    if (path == nullptr) return;
    path->musicInFlight.store(value, std::memory_order_seq_cst);
}

namespace {
std::atomic<bool> gUsePlanArmed{false};
QuantapTapPathPlan gUsePlan{};
} // namespace

extern "C" void quantap_tap_path_test_use_plan_once(const QuantapTapPathPlan* plan) {
    if (plan == nullptr) return;
    gUsePlan = *plan;
    gUsePlanArmed.store(true, std::memory_order_release);
}

extern "C" void quantap_tap_path_test_swap_plan(QuantapTapPathPlan* plan) {
    if (gUsePlanArmed.exchange(false, std::memory_order_acquire)) *plan = gUsePlan;
}
#endif
