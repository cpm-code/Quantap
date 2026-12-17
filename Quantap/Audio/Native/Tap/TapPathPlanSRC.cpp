#include "AudioDeadline.h"
#include "HuntPackEngineLive.h"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "PCMRateConverterInternal.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "TapPathSRCGather.hpp"
#include "QuantapRTLog.h"
#include "QuantapAtomic.h"
#include <sched.h>
#include <time.h>
#include "QuantapPCMWord.hpp"
#include <Accelerate/Accelerate.h>

extern "C" int quantap_tap_container_bytes(int planar, int isFloat, int bits, int bytesPerFrame, int channels) {
    const int fallback = bits > 0 ? (bits + 7) / 8 : (isFloat != 0 ? 4 : 2);
    if (planar != 0) {
        const int floor = isFloat != 0 ? 4 : 2;
        return fallback > floor ? fallback : floor;
    }
    if (bytesPerFrame > 0) {
        const int ch = channels > 1 ? channels : 1;
        const int per = bytesPerFrame / ch;
        return per > 1 ? per : 1;
    }
    return fallback > 1 ? fallback : 1;
}

namespace {

std::atomic<uint32_t> gNextRingGen{0};

int planHop(const QuantapTapPathPlan& p) { return p.processHop != 0 ? p.processHop : (p.dspOn ? 2 : 0); }

/// Everything that decides what bytes mean in the egress / ingress rings.
bool sameRingFormat(const QuantapTapPathPlan& a, const QuantapTapPathPlan& b) {
    return a.egressRing == b.egressRing && a.ingressRing == b.ingressRing && planHop(a) == planHop(b) &&
           a.outRate == b.outRate && a.outBytesPerSample == b.outBytesPerSample && a.outChannels == b.outChannels &&
           a.packedBytesPerFrame == b.packedBytesPerFrame && a.mixRate == b.mixRate && a.dspRate == b.dspRate;
}

/// Under planGate. Admits a fresh generation on the plan's rings (each waits out a write in flight, then wipes).
uint32_t admitNewGeneration(const QuantapTapPathPlan& plan, const char* why, int32_t* wiped) {
    uint32_t gen = gNextRingGen.fetch_add(1, std::memory_order_relaxed) + 1;
    if (gen == 0) gen = gNextRingGen.fetch_add(1, std::memory_order_relaxed) + 1;
    auto* egress = static_cast<LockFreePCMRingBuffer*>(plan.egressRing);
    auto* ingress = static_cast<LockFreePCMRingBuffer*>(plan.ingressRing);
    size_t dropped = 0;
    int late = 0;
    for (LockFreePCMRingBuffer* ring : {egress, ingress == egress ? nullptr : ingress}) {
        if (ring == nullptr) continue;
        dropped += ring->availableBytes();
        late |= ring->admitGeneration(gen) != 0 ? 1 : 0;
    }
    const int32_t n = dropped > 0x7fffffff ? 0x7fffffff : static_cast<int32_t>(dropped);
    if (wiped != nullptr) *wiped = n;
    if (egress != nullptr || ingress != nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentSource, "tap-egress-gen gen=%u why=%s wiped=%d%s", gen, why, n, late != 0 ? " drain-timeout" : "");
    }
    return gen;
}

void setPlanLocked(QuantapTapPath* path, const QuantapTapPathPlan& plan) {
    // A plan that changes what ring bytes mean starts a new generation, so no
    // pack that loaded an older plan can land a byte in the new stream.
    QuantapTapPathPlan next = plan;
    const QuantapTapPathPlan& cur = path->plan.writerView();
    next.gen = cur.gen != 0 && sameRingFormat(cur, next) ? cur.gen : admitNewGeneration(next, "plan", nullptr);
    path->plan.write(next);
    path->planGen.store(next.gen, std::memory_order_release);
    quantap_hunt_pack_engine_live_note_from_plan(path, &next);
    path->spectrumGridBits.store(next.sourceOutBits == 16 ? 16 : 24, std::memory_order_relaxed);
    // Bit tests Play: drop remaining Music TAP frames so drainTapSpectrumFeed cannot overwrite the synthetic Analyser write with paused zeros.
    if (next.muteMusicSpectrum && path->spectrumRing != nullptr) {
        path->spectrumRing->wipe();
        path->spectrumLastFeedPlanar = -1;
    }
}

} // namespace

extern "C" void quantap_tap_path_set_plan(QuantapTapPath* path, const QuantapTapPathPlan* plan) {
    if (!path || !plan) return;
    std::lock_guard<std::mutex> lock(path->planGate);
    setPlanLocked(path, *plan);
}

extern "C" uint32_t quantap_tap_path_new_generation(QuantapTapPath* path, const char* why, int32_t* wiped) {
    if (wiped != nullptr) *wiped = 0;
    if (path == nullptr) return 0;
    std::lock_guard<std::mutex> lock(path->planGate);
    QuantapTapPathPlan next = path->plan.writerView();
    next.gen = admitNewGeneration(next, why != nullptr ? why : "reset", wiped);
    path->plan.write(next);
    path->planGen.store(next.gen, std::memory_order_release);
    return next.gen;
}

extern "C" uint32_t quantap_tap_path_generation(const QuantapTapPath* path) {
    return path != nullptr ? path->planGen.load(std::memory_order_acquire) : 0;
}

extern "C" void quantap_tap_path_reset_src(QuantapTapPath* path) {
    if (!path || !path->src) return;
    quantap_src_converter_reset(path->src);
}

extern "C" void quantap_tap_path_wait_src(QuantapTapPath* path) {
    if (!path || !path->src) return;
    quantap_src_converter_wait(path->src);
}

bool resampleNonMusic(
    QuantapTapPath* path,
    const QuantapTapPathPlan& plan,
    const AudioBufferList* abl,
    int frames,
    double inRate,
    uint64_t* convertNs,
    uint64_t* writeNs) {
    if (path->src == nullptr || path->srcInterleaved == nullptr || path->srcPacked == nullptr) return false;
    if (abl->mBuffers[0].mData == nullptr) return false;
    const uint64_t convertStart = quantap_now_ns();
    int n = frames;
    if (n > kPathFrames) n = kPathFrames;
    if (!plan.isFloat || plan.containerBytes < 4) return false;
    const auto ch = resolveFloatChannels(abl, plan);
    tap_src_gather::gather(ch.left, ch.leftStride, ch.right, ch.rightStride, n, path->srcInterleaved.get());
    int32_t produced = 0;
    int code = quantap_src_converter_resample(path->src, path->srcInterleaved.get(), n, inRate, plan.outRate, &produced);
    if (code != quantapSRCResultFrames || produced <= 0) {
        if (convertNs != nullptr) {
            *convertNs += quantap_now_ns() - convertStart;
        }
        return true;
    }
    int outBPS = std::max((int)plan.outBytesPerSample, 2);
    QuantapSRCHPTPDF dither;
    dither.state = path->srcDitherState;
    dither.prevL = path->srcPrevL;
    dither.prevR = path->srcPrevR;
    quantap_src_pack(quantap_src_converter_output(path->src), produced, outBPS, &dither, path->srcPacked.get());
    path->srcDitherState = dither.state;
    path->srcPrevL = dither.prevL;
    path->srcPrevR = dither.prevR;
    if (convertNs != nullptr) {
        *convertNs += quantap_now_ns() - convertStart;
    }
    int bpf = std::max((int)plan.packedBytesPerFrame, outBPS * 2);
    const uint64_t writeStart = quantap_now_ns();
    const bool wrote = ringWrite((LockFreePCMRingBuffer*)plan.egressRing, path->srcPacked.get(),
                                 produced * 2 * outBPS, bpf, plan.packedCeiling, plan.gen);
    if (writeNs != nullptr) {
        *writeNs += quantap_now_ns() - writeStart;
    }
    return wrote;
}

void considerWord(int32_t w, float* peak);

float probeMaxMag(const float* p, int stride, int n) {
    float peak = 0;
    if (p == nullptr || n <= 0 || stride <= 0) return 0;
    vDSP_maxmgv(p, (vDSP_Stride)stride, &peak, (vDSP_Length)n);
    return peak;
}

/// Snap a magnitude to Source Out grid (`k/scale`) for VU chrome.
float gridSnapMag(float mag, int bits) {
    if (!(mag > 0) || !std::isfinite(mag)) return 0;
    const double scale = bits <= 16 ? quantap::pcm::kInt16FullScale : quantap::pcm::kInt24FullScale;
    double word = std::round((double)mag * scale);
    if (word > scale - 1.0) word = scale - 1.0;
    return (float)(word / scale);
}

void probeOneFloat(
    QuantapTapPath* path,
    const float* buffer,
    int count,
    int havePeak,
    float knownPeak,
    QuantapGridVerdict* out) {
    quantap_grid_probe(
        buffer,
        1,
        count,
        havePeak,
        knownPeak,
        1,
        path->probeScaled.get(),
        path->probeRounded.get(),
        path->probeResidual.get(),
        path->probeFixed.get(),
        path->probeLSB,
        kProbeScratch,
        out);
}

/// Add the probe's material LSByte bins into the view (only when pad stats are valid).
void foldProbeLSB(const QuantapTapPath* path, const QuantapGridVerdict* v, QuantapTapProbeView* view) {
    if (v->lsbValid == 0) return;
    for (int i = 0; i < 256; i++) view->lsbBins[i] += (int32_t)path->probeLSB[i];
}

extern "C" void quantap_tap_path_update_mix_pack(
    QuantapTapPath* path, double mixRate, double outRate, int outBits, int outChannels) {
    if (path == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(path->planGate);
    QuantapTapPathPlan plan = path->plan.writerView();
    plan.mixRate = mixRate;
    if (outRate > 0) {
        plan.outRate = outRate;
    }
    if (outBits > 0) {
        plan.outBytesPerSample = outBits / 8;
    }
    if (outChannels > 0) {
        plan.outChannels = outChannels;
    }
    if (outBits > 0 || outChannels > 0) {
        plan.packedBytesPerFrame = std::max(plan.outBytesPerSample, 2) * std::max(plan.outChannels, 1);
    }
    setPlanLocked(path, plan);
}
