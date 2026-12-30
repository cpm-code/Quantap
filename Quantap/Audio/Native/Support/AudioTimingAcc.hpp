#pragma once

#include "AudioTiming.h"
#include "QuantapAtomic.h"
#include "QuantapNow.h"
#include "HALPressureBridge.h"
#include "RTHandoff.hpp"

#include <atomic>
#include <cmath>
#include <stddef.h>
#include <stdint.h>

struct QuantapTimingPublished {
    uint64_t winStartNs = 0;
    uint64_t periodNs = 0;
    uint64_t publishedAtNs = 0;
    uint32_t calls = 0;
    uint32_t overBudget = 0;
    uint64_t sumNs[kTStCount] = {};
    uint64_t maxNs[kTStCount] = {};
    uint64_t sessMaxNs[kTStCount] = {};
    uint64_t threadSumNs = 0;
    uint64_t threadMaxNs = 0;
    uint64_t threadSessMaxNs = 0;
    int64_t qSum = 0;
    int64_t qMin = 0;
    int64_t qMax = 0;
    uint64_t starveDelta = 0;
    int xfeedPresent = 0;
    int loudnessPresent = 0;
    double peqLatMs = 0.0;
    int blockFrames = 0;
    int haveQ = 0;
    int live = 0;
};

/// Decimal digits with a comma every three from the right. 4096 → "4,096". 512 stays "512".
inline void quantap_timing_format_grouped(char* dst, int cap, long long value) {
    if (dst == nullptr || cap <= 0) return;
    const int neg = value < 0 ? 1 : 0;
    unsigned long long v = neg != 0 ? (0ULL - static_cast<unsigned long long>(value))
                                    : static_cast<unsigned long long>(value);
    char rev[48];
    int n = 0;
    int digits = 0;
    do {
        if (digits > 0 && (digits % 3) == 0 && n + 1 < (int)sizeof(rev)) rev[n++] = ',';
        if (n + 1 >= (int)sizeof(rev)) break;
        rev[n++] = static_cast<char>('0' + static_cast<int>(v % 10));
        v /= 10;
        digits += 1;
    } while (v > 0);
    int o = 0;
    if (neg != 0 && o + 1 < cap) dst[o++] = '-';
    while (n > 0 && o + 1 < cap) dst[o++] = rev[--n];
    dst[o] = '\0';
}

inline int quantap_timing_stage_thread(int stage) {
    if (stage <= kTStTapIOProc) return kTThTapIO;
    if (stage <= kTStTapRing) return kTThTapPack;
    if (stage <= kTStABWrite) return kTThDSP;
    return kTThDAC;
}

inline int quantap_timing_stage_is_cpu(int stage) {
    switch (stage) {
    case kTStTapIOProc:
    case kTStGrid:
    case kTStHunt:
    case kTStConvert:
    case kTStTapRing:
    case kTStLift:
    case kTStPEQ:
    case kTStLoudness:
    case kTStCrossfeed:
    case kTStFIR:
    case kTStLimiter:
    case kTStPack:
    case kTStABWrite:
    case kTStDACRender:
        return 1;
    default:
        return 0;
    }
}

inline int quantap_timing_stage_has_lat(int stage) {
    switch (stage) {
    case kTStTapIOProc:
    case kTStHandoff:
    case kTStDSPIn:
    case kTStPEQ:
    case kTStLoudness:
    case kTStCrossfeed:
    case kTStFIR:
    case kTStLimiter:
    case kTStPack:
    case kTStEgress:
    case kTStDACRender:
    case kTStDevice:
        return 1;
    default:
        return 0;
    }
}

inline int quantap_timing_thread_first_stage(int thread) {
    static const int first[kTThCount] = {kTStTapIOProc, kTStHandoff, kTStDSPIn, kTStEgress};
    return thread >= 0 && thread < kTThCount ? first[thread] : 0;
}

inline int quantap_timing_thread_last_stage(int thread) {
    static const int last[kTThCount] = {kTStTapIOProc, kTStTapRing, kTStABWrite, kTStDevice};
    return thread >= 0 && thread < kTThCount ? last[thread] : -1;
}

inline constexpr uint64_t kTimingWindowNs = 2'000'000'000ULL;

inline uint64_t quantap_timing_window_ns(void) QUANTAP_RT {
    return kTimingWindowNs;
}

inline uint64_t quantap_timing_period_ns(int frames, double hz) {
    if (frames <= 0 || !(hz > 0.0)) return 0;
    return static_cast<uint64_t>(std::llround(1e9 * (double)frames / hz));
}

/// Pack-thread display cache until slice 4. convert/stereo sums stay split
/// for the getter; the timing record folds stereo into kTStConvert.
struct QuantapTimingTapDisplay {
    uint64_t convertSumNs = 0;
    uint64_t stereoSumNs = 0;
    std::atomic<double> usage{0};
    std::atomic<double> peak{0};
    std::atomic<double> totalUs{0};
    std::atomic<double> gridUs{0};
    std::atomic<double> huntUs{0};
    std::atomic<double> packUs{0};
    std::atomic<double> convertUs{0};
    std::atomic<double> stereoUs{0};
    std::atomic<double> writeUs{0};
};

struct QuantapTimingAcc {
    uint64_t winStartNs = 0;
    uint64_t periodNs = 0;
    uint32_t calls = 0;
    uint32_t overBudget = 0;
    uint64_t sumNs[kTStCount] = {};
    uint64_t maxNs[kTStCount] = {};
    uint64_t sessMaxNs[kTStCount] = {};
    uint64_t threadSumNs = 0;
    uint64_t threadMaxNs = 0;
    uint64_t threadSessMaxNs = 0;
    int64_t qSum = 0;
    int64_t qMin = 0;
    int64_t qMax = 0;
    uint64_t starve0 = 0;
    uint64_t starveNow = 0;
    uint64_t lastBlockNs = 0;
    int xfeedPresent = 0;
    int loudnessPresent = 0;
    double peqLatMs = 0.0;
    int blockFrames = 0;
    int haveQ = 0;
    int armed = 0;
    uint32_t seenSessReset = 0;

    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> sessResetEpoch{0};

    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> seq{0};
    std::atomic<uint32_t> pSessResetEpoch{0};
    std::atomic<uint64_t> pWinStartNs{0};
    std::atomic<uint64_t> pPeriodNs{0};
    std::atomic<uint64_t> pPublishedAtNs{0};
    std::atomic<uint32_t> pCalls{0};
    std::atomic<uint32_t> pOverBudget{0};
    std::atomic<uint64_t> pSumNs[kTStCount] = {};
    std::atomic<uint64_t> pMaxNs[kTStCount] = {};
    std::atomic<uint64_t> pSessMaxNs[kTStCount] = {};
    std::atomic<uint64_t> pThreadSumNs{0};
    std::atomic<uint64_t> pThreadMaxNs{0};
    std::atomic<uint64_t> pThreadSessMaxNs{0};
    std::atomic<int64_t> pQSum{0};
    std::atomic<int64_t> pQMin{0};
    std::atomic<int64_t> pQMax{0};
    std::atomic<uint64_t> pStarveDelta{0};
    std::atomic<int> pXfeedPresent{0};
    std::atomic<int> pLoudnessPresent{0};
    std::atomic<double> pPEQLatMs{0.0};
    std::atomic<int> pBlockFrames{0};
    std::atomic<int> pHaveQ{0};
    std::atomic<int> pLive{0};

    void zeroWindow() QUANTAP_RT {
        calls = 0;
        overBudget = 0;
        threadSumNs = 0;
        threadMaxNs = 0;
        qSum = 0;
        qMin = 0;
        qMax = 0;
        haveQ = 0;
        for (int i = 0; i < kTStCount; ++i) {
            sumNs[i] = 0;
            maxNs[i] = 0;
        }
    }

    void publish(uint64_t nowNs) QUANTAP_RT {
        const uint64_t starveDelta = starveNow >= starve0 ? starveNow - starve0 : 0;
        const uint32_t s = seq.load(std::memory_order_relaxed);
        seq.store(s + 1u, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        pWinStartNs.store(winStartNs, std::memory_order_relaxed);
        pPeriodNs.store(periodNs, std::memory_order_relaxed);
        pPublishedAtNs.store(nowNs, std::memory_order_relaxed);
        pCalls.store(calls, std::memory_order_relaxed);
        pOverBudget.store(overBudget, std::memory_order_relaxed);
        for (int i = 0; i < kTStCount; ++i) {
            pSumNs[i].store(sumNs[i], std::memory_order_relaxed);
            pMaxNs[i].store(maxNs[i], std::memory_order_relaxed);
            pSessMaxNs[i].store(sessMaxNs[i], std::memory_order_relaxed);
        }
        pThreadSumNs.store(threadSumNs, std::memory_order_relaxed);
        pThreadMaxNs.store(threadMaxNs, std::memory_order_relaxed);
        pThreadSessMaxNs.store(threadSessMaxNs, std::memory_order_relaxed);
        pQSum.store(qSum, std::memory_order_relaxed);
        pQMin.store(qMin, std::memory_order_relaxed);
        pQMax.store(qMax, std::memory_order_relaxed);
        pStarveDelta.store(starveDelta, std::memory_order_relaxed);
        pXfeedPresent.store(xfeedPresent, std::memory_order_relaxed);
        pLoudnessPresent.store(loudnessPresent, std::memory_order_relaxed);
        pPEQLatMs.store(peqLatMs, std::memory_order_relaxed);
        pBlockFrames.store(blockFrames, std::memory_order_relaxed);
        pHaveQ.store(haveQ, std::memory_order_relaxed);
        pSessResetEpoch.store(seenSessReset, std::memory_order_relaxed);
        pLive.store(1, std::memory_order_relaxed);
        seq.store(s + 2u, std::memory_order_release);
    }

    void resetPeaks() {
        sessResetEpoch.fetch_add(1, std::memory_order_release);
    }

    void reset() QUANTAP_RT;

    void closeIfDue(uint64_t nowNs) QUANTAP_RT {
        const uint64_t win = quantap_timing_window_ns();
        if (!armed) return;
        if (nowNs < winStartNs) return;
        if (nowNs - winStartNs < win) return;
        const uint64_t starveDelta = starveNow >= starve0 ? starveNow - starve0 : 0;
        if (calls == 0 && starveDelta == 0) return;
        publish(nowNs);
        zeroWindow();
        winStartNs = nowNs;
        starve0 = starveNow;
    }

    void addCall(const uint64_t* stageNs, int64_t inFrames, int sampledQ, uint64_t threadNsHint = 0) QUANTAP_RT {
        const uint32_t resetEpoch = sessResetEpoch.load(std::memory_order_relaxed);
        if (seenSessReset != resetEpoch) {
            seenSessReset = resetEpoch;
            for (int i = 0; i < kTStCount; ++i) sessMaxNs[i] = maxNs[i];
            threadSessMaxNs = threadMaxNs;
        }
        uint64_t threadNs = 0;
        for (int i = 0; i < kTStCount; ++i) {
            const uint64_t ns = stageNs != nullptr ? stageNs[i] : 0;
            if (quantap_timing_stage_is_cpu(i) == 0) continue;
            sumNs[i] += ns;
            if (ns > maxNs[i]) maxNs[i] = ns;
            if (ns > sessMaxNs[i]) sessMaxNs[i] = ns;
            threadNs += ns;
        }
        if (threadNsHint > threadNs) threadNs = threadNsHint;
        threadSumNs += threadNs;
        if (threadNs > threadMaxNs) threadMaxNs = threadNs;
        if (threadNs > threadSessMaxNs) threadSessMaxNs = threadNs;
        if (periodNs > 0 && threadNs > periodNs) overBudget += 1;
        if (sampledQ != 0) {
            if (haveQ == 0) {
                qSum = inFrames;
                qMin = inFrames;
                qMax = inFrames;
                haveQ = 1;
            } else {
                qSum += inFrames;
                if (inFrames < qMin) qMin = inFrames;
                if (inFrames > qMax) qMax = inFrames;
            }
        }
        calls += 1;
    }

    void addSingleStageCall(int stage, uint64_t ns, int64_t inFrames, int sampledQ) QUANTAP_RT {
        const uint32_t resetEpoch = sessResetEpoch.load(std::memory_order_relaxed);
        if (seenSessReset != resetEpoch) {
            seenSessReset = resetEpoch;
            for (int i = 0; i < kTStCount; ++i) sessMaxNs[i] = maxNs[i];
            threadSessMaxNs = threadMaxNs;
        }
        uint64_t threadNs = 0;
        if (stage >= 0 && stage < kTStCount && quantap_timing_stage_is_cpu(stage) != 0) {
            sumNs[stage] += ns;
            if (ns > maxNs[stage]) maxNs[stage] = ns;
            if (ns > sessMaxNs[stage]) sessMaxNs[stage] = ns;
            threadNs = ns;
        }
        threadSumNs += threadNs;
        if (threadNs > threadMaxNs) threadMaxNs = threadNs;
        if (threadNs > threadSessMaxNs) threadSessMaxNs = threadNs;
        if (periodNs > 0 && threadNs > periodNs) overBudget += 1;
        if (sampledQ != 0) {
            if (haveQ == 0) {
                qSum = inFrames;
                qMin = inFrames;
                qMax = inFrames;
                haveQ = 1;
            } else {
                qSum += inFrames;
                if (inFrames < qMin) qMin = inFrames;
                if (inFrames > qMax) qMax = inFrames;
            }
        }
        calls += 1;
    }

    int tryRead(QuantapTimingPublished* out) const {
        if (out == nullptr) return 0;
        for (int attempt = 0; attempt < 64; ++attempt) {
            const uint32_t s1 = seq.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0) continue;
            QuantapTimingPublished snap;
            snap.winStartNs = pWinStartNs.load(std::memory_order_relaxed);
            snap.periodNs = pPeriodNs.load(std::memory_order_relaxed);
            snap.publishedAtNs = pPublishedAtNs.load(std::memory_order_relaxed);
            snap.calls = pCalls.load(std::memory_order_relaxed);
            snap.overBudget = pOverBudget.load(std::memory_order_relaxed);
            const uint32_t wantReset = sessResetEpoch.load(std::memory_order_acquire);
            const uint32_t pubReset = pSessResetEpoch.load(std::memory_order_relaxed);
            const bool resetPending = pubReset != wantReset;
            for (int i = 0; i < kTStCount; ++i) {
                snap.sumNs[i] = pSumNs[i].load(std::memory_order_relaxed);
                snap.maxNs[i] = pMaxNs[i].load(std::memory_order_relaxed);
                snap.sessMaxNs[i] = resetPending ? snap.maxNs[i] : pSessMaxNs[i].load(std::memory_order_relaxed);
            }
            snap.threadSumNs = pThreadSumNs.load(std::memory_order_relaxed);
            snap.threadMaxNs = pThreadMaxNs.load(std::memory_order_relaxed);
            snap.threadSessMaxNs =
                resetPending ? snap.threadMaxNs : pThreadSessMaxNs.load(std::memory_order_relaxed);
            snap.qSum = pQSum.load(std::memory_order_relaxed);
            snap.qMin = pQMin.load(std::memory_order_relaxed);
            snap.qMax = pQMax.load(std::memory_order_relaxed);
            snap.starveDelta = pStarveDelta.load(std::memory_order_relaxed);
            snap.xfeedPresent = pXfeedPresent.load(std::memory_order_relaxed);
            snap.loudnessPresent = pLoudnessPresent.load(std::memory_order_relaxed);
            snap.peqLatMs = pPEQLatMs.load(std::memory_order_relaxed);
            snap.blockFrames = pBlockFrames.load(std::memory_order_relaxed);
            snap.haveQ = pHaveQ.load(std::memory_order_relaxed);
            snap.live = pLive.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t s2 = seq.load(std::memory_order_relaxed);
            if (s1 == s2 && (s2 & 1u) == 0) {
                *out = snap;
                return 1;
            }
        }
        return 0;
    }
};

void quantap_timing_bind(int thread, QuantapTimingAcc* acc);
void quantap_timing_unbind(int thread, QuantapTimingAcc* acc);
QuantapTimingAcc* quantap_timing_bound(int thread);
void quantap_timing_reset_composer(void);
void quantap_timing_reset_side(void);
void quantap_timing_reset_health_peaks(void);
void quantap_timing_bind_handoff(const struct QuantapTapHandoff* handoff);
void quantap_timing_fill_fixed_latency(QuantapTimingTable* out);
void quantap_timing_apply_health(QuantapTimingTable* out);
void quantap_timing_set_dsp_graph(const struct QuantapDSPLiveGraph* graph);
/// `frames` is device + safety offset + stream latency (-1 = unknown); `safetyFrames` is the safety-offset part.
void quantap_timing_set_device_latency(int frames, int safetyFrames, double dacHz);
/// Safety-offset part of the device row; AUHAL's output time stamp already sits that far ahead.
double quantap_timing_device_safety_ms(double dacHz);
/// HAL processor overload on the TAP aggregate (`tap` 1) or the DAC device (`tap` 0).
void quantap_timing_note_skip(int tap) QUANTAP_RT;
void quantap_timing_note_underrun(void) QUANTAP_RT;
extern const bool gQuantapAudioSignpostsOptIn;
bool quantap_audio_signposts_enabled(void) QUANTAP_RT;
void quantap_signpost_tap_begin(void) QUANTAP_RT;
void quantap_signpost_tap_end(void) QUANTAP_RT;
void quantap_signpost_dsp_begin(void) QUANTAP_RT;
void quantap_signpost_dsp_end(void) QUANTAP_RT;
void quantap_signpost_dac_begin(void) QUANTAP_RT;
void quantap_signpost_dac_end(void) QUANTAP_RT;
void quantap_signpost_event_underrun(void) QUANTAP_RT;
void quantap_signpost_event_overload(int tap) QUANTAP_RT;
void quantap_timing_health_listen(uint32_t id, int tap);
void quantap_timing_health_detach(uint32_t id);
void quantap_timing_health_detach_all(void);
void quantap_timing_health_event(uint32_t selector, int tap);

void quantap_timing_note(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    const uint64_t* stageNs,
    int64_t qSample,
    int sampledQ,
    uint64_t threadNs) QUANTAP_RT;

void quantap_timing_note_single_stage(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    int stage,
    uint64_t stageNs,
    int64_t qSample,
    int sampledQ) QUANTAP_RT;

void quantap_timing_dsp_note(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    const uint64_t* stageNs,
    int64_t inFrames,
    int xfeedPresent,
    int loudnessPresent = 0,
    double peqLatMs = 0.0) QUANTAP_RT;

void quantap_timing_dsp_tick(QuantapTimingAcc* acc, uint64_t nowNs) QUANTAP_RT;

void quantap_timing_format_table(QuantapTimingTable* table);
int quantap_timing_format_log(const QuantapTimingTable* table, char* dst, int cap);
int quantap_timing_format_warn(const QuantapTimingTable* table, char* dst, int cap);
int quantap_timing_line_display_width(const char* line);
const char* quantap_timing_stage_name(int stage);
const char* quantap_timing_thread_title(int thread);
const char* quantap_timing_thread_total(int thread);
/// Rows whose latency is a measured depth with a window min-max (DSP-in, Handoff, Egress ring).
int quantap_timing_stage_has_range(int stage);
struct QuantapTimingGrid;
void quantap_timing_build_grid(const QuantapTimingTable* table, struct QuantapTimingGrid* out);

// End-to-end (AudioTimingE2E.cpp): TAP capture host time carried as one sparse
// stamp per ring and turned back into time at the DAC render.
class LockFreePCMRingBuffer;
struct AudioTimeStamp;
uint64_t quantap_timing_stamp_ns(const AudioTimeStamp* ts) QUANTAP_RT;
void quantap_timing_e2e_offer(LockFreePCMRingBuffer* ring, uint64_t writtenBefore, uint64_t originNs) QUANTAP_RT;
int64_t quantap_timing_e2e_take(LockFreePCMRingBuffer* ring, size_t got, int bpf, uint64_t* originNs) QUANTAP_RT;
void quantap_timing_e2e_forward(LockFreePCMRingBuffer* ring, uint64_t writtenBefore, int written, int64_t inFrame, double ratio, int bpf, uint64_t originNs) QUANTAP_RT;
void quantap_timing_e2e_dac_read(LockFreePCMRingBuffer* ring, size_t got, int bpf, double dacHz, uint64_t outNs) QUANTAP_RT;
int64_t quantap_timing_e2e_ns(uint64_t originNs, uint64_t outNs, int64_t frame, double dacHz) QUANTAP_RT;
void quantap_timing_e2e_note(uint64_t nowNs, int64_t e2eNs) QUANTAP_RT;
void quantap_timing_e2e_reset(void);
void quantap_timing_e2e_fill(QuantapTimingTable* out, uint64_t nowNs);
bool quantap_timing_try_read_bound(int thread, QuantapTimingPublished* out);
void quantap_timing_reset_bound_peaks(int thread);
