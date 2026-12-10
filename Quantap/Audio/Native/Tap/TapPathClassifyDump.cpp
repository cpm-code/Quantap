#include "TapPathInternal.hpp"
#include "QuantapRTLog.h"
#include "TapSlidingGrid.h"
#include "TapSlidingGridInternal.hpp"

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

bool classifyOffLogChanged(const ClassifyOffLog& last, const ClassifyOffLog& now) {
    return last.good != now.good || last.shape != now.shape || last.hard != now.hard ||
           last.unk != now.unk || last.n != now.n || last.c16 != now.c16 || last.c24 != now.c24 ||
           last.info != now.info || last.on != now.on || last.off != now.off ||
           last.maxRes != now.maxRes || last.meanBad != now.meanBad || last.fail0 != now.fail0 ||
           last.fail1 != now.fail1 || last.fail2 != now.fail2;
}

} // namespace

void logTapClassifyDump(
    QuantapTapPath* path,
    const AudioBufferList* abl,
    const QuantapTapPathPlan& prePlan,
    const QuantapTapPathPlan& feedPlan,
    int frames) {
    static uint64_t s_lastClassifyDumpNs = 0;
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (s_lastClassifyDumpNs == 0 || nowNs - s_lastClassifyDumpNs >= 5000000000ull) {
        s_lastClassifyDumpNs = nowNs;
        const UInt32 nBuf = abl->mNumberBuffers;
        const int b0null = nBuf > 0 && abl->mBuffers[0].mData == nullptr ? 1 : 0;
        float l0 = 0, l1 = 0, r0 = 0, r1 = 0;
        uint32_t l0x = 0;
        if (feedPlan.isFloat && feedPlan.containerBytes >= 4 && b0null == 0) {
            if (feedPlan.planar) {
                const auto* L = (const float*)abl->mBuffers[0].mData;
                const float* R = L;
                if (feedPlan.channels > 1 && nBuf > 1 && abl->mBuffers[1].mData != nullptr) {
                    R = (const float*)abl->mBuffers[1].mData;
                }
                l0 = L[0];
                r0 = R[0];
                if (frames > 1) {
                    l1 = L[1];
                    r1 = R[1];
                }
            } else {
                const auto* I = (const float*)abl->mBuffers[0].mData;
                const int stride = std::max(feedPlan.channels, 1);
                l0 = I[0];
                r0 = stride > 1 ? I[1] : l0;
                if (frames > 1) {
                    l1 = I[(ptrdiff_t)1 * (ptrdiff_t)stride];
                    r1 = stride > 1 ? I[(ptrdiff_t)1 * (ptrdiff_t)stride + 1] : l1;
                }
            }
            std::memcpy(&l0x, &l0, sizeof(l0x));
        }
        const int healed =
            (prePlan.isFloat != feedPlan.isFloat || prePlan.planar != feedPlan.planar ||
             prePlan.bits != feedPlan.bits || prePlan.containerBytes != feedPlan.containerBytes ||
             prePlan.alignedHigh != feedPlan.alignedHigh)
                ? 1
                : 0;
        // Rate-kind + BadShape residual stats over head of this IOProc.
        int nGood = 0, nShape = 0, nHard = 0, nUnk = 0;
        float maxRes = 0.f, sumBadRes = 0.f, peakAbs = 0.f;
        float fail0 = 0.f, fail1 = 0.f, fail2 = 0.f;
        int nFail = 0;
        const int tallyN = frames < 256 ? frames : 256;
        if (feedPlan.isFloat && feedPlan.containerBytes >= 4 && b0null == 0 && tallyN > 0) {
            const int stride = feedPlan.planar ? 1 : std::max(feedPlan.channels, 1);
            const float* L = nullptr;
            const float* R = nullptr;
            if (feedPlan.planar) {
                L = (const float*)abl->mBuffers[0].mData;
                R = L;
                if (feedPlan.channels > 1 && nBuf > 1 && abl->mBuffers[1].mData != nullptr) {
                    R = (const float*)abl->mBuffers[1].mData;
                }
            } else {
                L = (const float*)abl->mBuffers[0].mData;
                R = feedPlan.channels > 1 ? L + 1 : L;
            }
            for (int i = 0; i < tallyN; ++i) {
                for (int pass = 0; pass < 2; ++pass) {
                    const float* base = pass == 0 ? L : R;
                    const float s = base[(ptrdiff_t)i * (ptrdiff_t)stride];
                    const float a = std::fabs(s);
                    if (a > peakAbs) peakAbs = a;
                    const float res = sampleResidualOnly(s);
                    const RateKind kind = classifyFloatRateWithResidual(s, res);
                    if (kind == kRateGood) {
                        nGood += 1;
                    } else if (kind == kRateBadShape) {
                        nShape += 1;
                        sumBadRes += res;
                        if (res > maxRes) maxRes = res;
                        if (nFail == 0)
                            fail0 = res;
                        else if (nFail == 1)
                            fail1 = res;
                        else if (nFail == 2)
                            fail2 = res;
                        if (nFail < 1000000000) nFail += 1;
                    } else if (kind == kRateBadHard) {
                        nHard += 1;
                        sumBadRes += res;
                        if (res > maxRes) maxRes = res;
                        if (nFail == 0)
                            fail0 = res;
                        else if (nFail == 1)
                            fail1 = res;
                        else if (nFail == 2)
                            fail2 = res;
                        if (nFail < 1000000000) nFail += 1;
                    } else {
                        nUnk += 1;
                    }
                }
            }
        }
        const float meanBad = nFail > 0 ? sumBadRes / (float)nFail : 0.f;
        const int cWin = quantap_sliding_grid_confirm_windows(path->slidingGrid);
        const int cBits = quantap_sliding_grid_confirm_bits(path->slidingGrid);
        const int c16 = cBits == 16 ? cWin : 0;
        const int c24 = cBits == 24 ? cWin : 0;
        const int informative = quantap_sliding_grid_last_window_informative(path->slidingGrid);
        const int slideOn = quantap_sliding_grid_is_on(path->slidingGrid);
        const int slideOff = quantap_sliding_grid_is_off(path->slidingGrid);
        // Line 1: layout + peeks (short — RT render caps ~192).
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
            (double)peakAbs);
        // Line 2: why off-grid / no c16 — BadShape vs clean lane counts.
        const ClassifyOffLog offNow{
            nGood,
            nShape,
            nHard,
            nUnk,
            tallyN * 2,
            c16,
            c24,
            informative,
            slideOn,
            slideOff,
            maxRes,
            meanBad,
            fail0,
            fail1,
            fail2,
        };
        static int s_haveClassifyOff = 0;
        static ClassifyOffLog s_lastClassifyOff{};
        if (!s_haveClassifyOff || classifyOffLogChanged(s_lastClassifyOff, offNow)) {
            s_haveClassifyOff = 1;
            s_lastClassifyOff = offNow;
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
}
