#include "TapPathInternal.hpp"
#include "QuantapRTLog.h"
#include "TapSlidingGrid.h"
#include "TapSlidingGridInternal.hpp"
#include <atomic>
#include <bit>

// classify-dump / classify-off RT log lines for the sliding-grid feed, throttled to one per 5 s.

namespace {

struct ClassifyOffLog {
    int good = 0;
    int shape = 0;
    int hard = 0;
    int unk = 0;
    int n = 0;
    int c16 = 0;
    int c24 = 0;
    int info = 0;
    int on = 0;
    int off = 0;
    float maxRes = 0.f;
    float meanBad = 0.f;
    float fail0 = 0.f;
    float fail1 = 0.f;
    float fail2 = 0.f;
};
static_assert(sizeof(ClassifyOffLog) == 10 * sizeof(int) + 5 * sizeof(float));

struct TapClassifyTally {
    int nGood = 0;
    int nShape = 0;
    int nHard = 0;
    int nUnk = 0;
    int tallyN = 0;
    float maxRes = 0.f;
    float meanBad = 0.f;
    float peakAbs = 0.f;
    float fail0 = 0.f;
    float fail1 = 0.f;
    float fail2 = 0.f;
};

void resolveTapFloatChannels(
    const AudioBufferList* abl,
    const QuantapTapPathPlan& feedPlan,
    const float** outL,
    const float** outR,
    int* outStride) noexcept {
    const UInt32 nBuf = abl->mNumberBuffers;
    const auto* base0 = (const float*)abl->mBuffers[0].mData;
    *outL = base0;
    if (feedPlan.planar) {
        *outStride = 1;
        *outR = (feedPlan.channels > 1 && nBuf > 1 && abl->mBuffers[1].mData != nullptr)
                    ? (const float*)abl->mBuffers[1].mData
                    : base0;
    } else {
        const int stride = std::max(feedPlan.channels, 1);
        *outStride = stride;
        *outR = stride > 1 ? base0 + 1 : base0;
    }
}

void recordBadResidual(
    float res,
    float& sumBadRes,
    float& maxRes,
    float& fail0,
    float& fail1,
    float& fail2,
    int& nFail) noexcept {
    sumBadRes += res;
    if (res > maxRes) maxRes = res;
    if (nFail == 0)
        fail0 = res;
    else if (nFail == 1)
        fail1 = res;
    else if (nFail == 2)
        fail2 = res;
    if (nFail < 1000000000) nFail += 1;
}

void tallyTapClassifyResiduals(
    const AudioBufferList* abl,
    const QuantapTapPathPlan& feedPlan,
    int frames,
    TapClassifyTally& out) noexcept {
    out.tallyN = frames < 256 ? frames : 256;
    const UInt32 nBuf = abl->mNumberBuffers;
    const int b0null = nBuf > 0 && abl->mBuffers[0].mData == nullptr ? 1 : 0;
    if (!feedPlan.isFloat || feedPlan.containerBytes < 4 || b0null != 0 || out.tallyN <= 0) {
        return;
    }
    const float* L = nullptr;
    const float* R = nullptr;
    int stride = 1;
    resolveTapFloatChannels(abl, feedPlan, &L, &R, &stride);
    float sumBadRes = 0.f;
    int nFail = 0;
    for (int i = 0; i < out.tallyN; ++i) {
        for (int pass = 0; pass < 2; ++pass) {
            const float* base = pass == 0 ? L : R;
            const float s = base[(ptrdiff_t)i * (ptrdiff_t)stride];
            const float a = std::fabs(s);
            if (a > out.peakAbs) out.peakAbs = a;
            const float res = sampleResidualOnly(s);
            const RateKind kind = classifyFloatRateWithResidual(s, res);
            if (kind == kRateGood) {
                out.nGood += 1;
            } else if (kind == kRateBadShape) {
                out.nShape += 1;
                recordBadResidual(res, sumBadRes, out.maxRes, out.fail0, out.fail1, out.fail2, nFail);
            } else if (kind == kRateBadHard) {
                out.nHard += 1;
                recordBadResidual(res, sumBadRes, out.maxRes, out.fail0, out.fail1, out.fail2, nFail);
            } else {
                out.nUnk += 1;
            }
        }
    }
    out.meanBad = nFail > 0 ? sumBadRes / (float)nFail : 0.f;
}

void logTapClassifyOffIfChanged(QuantapTapPath* path, const TapClassifyTally& tally) noexcept {
    const int cWin = quantap_sliding_grid_confirm_windows(path->slidingGrid);
    const int cBits = quantap_sliding_grid_confirm_bits(path->slidingGrid);
    const ClassifyOffLog offNow{
        tally.nGood,
        tally.nShape,
        tally.nHard,
        tally.nUnk,
        tally.tallyN * 2,
        cBits == 16 ? cWin : 0,
        cBits == 24 ? cWin : 0,
        quantap_sliding_grid_last_window_informative(path->slidingGrid),
        quantap_sliding_grid_is_on(path->slidingGrid),
        quantap_sliding_grid_is_off(path->slidingGrid),
        tally.maxRes,
        tally.meanBad,
        tally.fail0,
        tally.fail1,
        tally.fail2,
    };
    static std::atomic<int> s_haveClassifyOff{0};
    static std::atomic<uint64_t> s_lastClassifyHash{0};
    uint64_t h = 14695981039346656037ull;
    const auto mix = [&h](uint32_t v) noexcept {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint32_t>(offNow.good));
    mix(static_cast<uint32_t>(offNow.shape));
    mix(static_cast<uint32_t>(offNow.hard));
    mix(static_cast<uint32_t>(offNow.unk));
    mix(static_cast<uint32_t>(offNow.n));
    mix(static_cast<uint32_t>(offNow.c16));
    mix(static_cast<uint32_t>(offNow.c24));
    mix(static_cast<uint32_t>(offNow.info));
    mix(static_cast<uint32_t>(offNow.on));
    mix(static_cast<uint32_t>(offNow.off));
    mix(std::bit_cast<uint32_t>(offNow.maxRes));
    mix(std::bit_cast<uint32_t>(offNow.meanBad));
    mix(std::bit_cast<uint32_t>(offNow.fail0));
    mix(std::bit_cast<uint32_t>(offNow.fail1));
    mix(std::bit_cast<uint32_t>(offNow.fail2));
    const bool had = s_haveClassifyOff.load(std::memory_order_relaxed) != 0;
    const uint64_t prevHash = s_lastClassifyHash.load(std::memory_order_relaxed);
    if (!had || prevHash != h) {
        s_lastClassifyHash.store(h, std::memory_order_relaxed);
        s_haveClassifyOff.store(1, std::memory_order_relaxed);
        quantap_rt_log_notef_at(
            quantapLogAmountDebug,
            quantapLogComponentSource,
            "classify-off good=%d shape=%d hard=%d unk=%d n=%d "
            "maxRes=%.4g meanBad=%.4g fail=%.4g,%.4g,%.4g "
            "c16=%d c24=%d info=%d on=%d off=%d",
            offNow.good,
            offNow.shape,
            offNow.hard,
            offNow.unk,
            offNow.n,
            (double)offNow.maxRes,
            (double)offNow.meanBad,
            (double)offNow.fail0,
            (double)offNow.fail1,
            (double)offNow.fail2,
            offNow.c16,
            offNow.c24,
            offNow.info,
            offNow.on,
            offNow.off);
    }
}

} // namespace

void logTapClassifyDump(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& prePlan,
    const QuantapTapPathPlan& feedPlan,
    int frames) {
    static std::atomic<uint64_t> s_lastClassifyDumpNs{0};
    const uint64_t nowNs = quantap_now_ns();
    const uint64_t prevNs = s_lastClassifyDumpNs.load(std::memory_order_relaxed);
    if (prevNs != 0 && nowNs - prevNs < 5000000000ull) {
        return;
    }
    s_lastClassifyDumpNs.store(nowNs, std::memory_order_relaxed);
    const UInt32 nBuf = abl->mNumberBuffers;
    const int b0null = nBuf > 0 && abl->mBuffers[0].mData == nullptr ? 1 : 0;
    float l0 = 0, l1 = 0, r0 = 0, r1 = 0;
    uint32_t l0x = 0;
    if (feedPlan.isFloat && feedPlan.containerBytes >= 4 && b0null == 0) {
        const float* L = nullptr;
        const float* R = nullptr;
        int stride = 1;
        resolveTapFloatChannels(abl, feedPlan, &L, &R, &stride);
        l0 = L[0];
        r0 = R[0];
        if (frames > 1) {
            l1 = L[stride];
            r1 = R[stride];
        }
        std::memcpy(&l0x, &l0, sizeof(l0x));
    }
    const int healed =
        (prePlan.isFloat != feedPlan.isFloat || prePlan.planar != feedPlan.planar ||
         prePlan.bits != feedPlan.bits || prePlan.containerBytes != feedPlan.containerBytes ||
         prePlan.alignedHigh != feedPlan.alignedHigh)
            ? 1
            : 0;
    TapClassifyTally tally;
    tallyTapClassifyResiduals(abl, feedPlan, frames, tally);
    quantap_rt_log_notef_at(
        quantapLogAmountDebug,
        quantapLogComponentSource,
        "classify-dump f=%d p=%d bits=%d ctn=%d ch=%d fr=%d heal=%d "
        "L=%.5g,%.5g R=%.5g,%.5g x%08x peak=%.4g",
        feedPlan.isFloat,
        feedPlan.planar,
        feedPlan.bits,
        feedPlan.containerBytes,
        feedPlan.channels,
        frames,
        healed,
        (double)l0,
        (double)l1,
        (double)r0,
        (double)r1,
        (unsigned)l0x,
        (double)tally.peakAbs);
    logTapClassifyOffIfChanged(path, tally);
}
