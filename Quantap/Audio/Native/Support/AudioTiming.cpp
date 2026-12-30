#include "AudioTimingAcc.hpp"
#include "QuantapRTLog.h"
#include "QuiescedGlobal.hpp"

#include <algorithm>
#include "UnfairLock.hpp"

#include <stdio.h>
#include <string.h>

namespace {

quantap::support::QuiescedGlobal<QuantapTimingAcc> gAcc[kTThCount];
quantap::support::UnfairLock gComposerMu;
constexpr uint64_t kTickNs = 500000000ull;

struct LastLog {
    uint64_t ns = 0;
    uint64_t nextTickNs = 0;
    int warn = 0;
    char summary[160] = {};
};

LastLog& lastLog() {
    static LastLog log;
    return log;
}

void clearTable(QuantapTimingTable* out) {
    memset(out, 0, sizeof(QuantapTimingTable));
    for (int i = 0; i < kTThCount; ++i) out->headroomPct[i] = 100.0;
}

double pctOf(uint64_t ns, uint64_t periodNs) {
    if (periodNs == 0) return 0;
    return (100.0 * (double)ns) / (double)periodNs;
}

void fillCPURow(QuantapTimingRow* row, const QuantapTimingPublished& snap, int stage, int stale) {
    row->stage = stage;
    row->thread = quantap_timing_stage_thread(stage);
    if (stale != 0 || snap.calls == 0) return;
    row->present = 1;
    const double inv = 1.0 / (double)snap.calls;
    row->avgUs = (double)snap.sumNs[stage] * inv / 1000.0;
    row->maxUs = (double)snap.maxNs[stage] / 1000.0;
    row->sessMaxUs = (double)snap.sessMaxNs[stage] / 1000.0;
    row->avgPct = pctOf(snap.sumNs[stage] / snap.calls, snap.periodNs);
    row->maxPct = pctOf(snap.maxNs[stage], snap.periodNs);
    row->sessMaxPct = pctOf(snap.sessMaxNs[stage], snap.periodNs);
    if (row->maxPct > 20.0) row->warn = 1;
}

void fillDSPIn(QuantapTimingRow* row, const QuantapTimingPublished& snap, int stale) {
    row->stage = kTStDSPIn;
    row->thread = kTThDSP;
    if (stale != 0 || snap.haveQ == 0 || snap.calls == 0 || snap.periodNs == 0 || snap.blockFrames <= 0) return;
    const double tapHz = (double)snap.blockFrames * 1e9 / (double)snap.periodNs;
    if (tapHz <= 0) return;
    row->present = 1;
    // Depth is sampled just before a block is read, at the top of the fill sawtooth. A frame in
    // that block waited from depth down to depth - block, so the average wait is half a block less.
    const double half = (double)snap.blockFrames / 2.0;
    const double inv = 1.0 / (double)snap.calls;
    row->latMs = (std::max(0.0, (double)snap.qSum * inv - half) / tapHz) * 1000.0;
    row->latMinMs = (std::max(0.0, (double)snap.qMin - half) / tapHz) * 1000.0;
    row->latMaxMs = (std::max(0.0, (double)snap.qMax - half) / tapHz) * 1000.0;
}

void applyFixedLat(QuantapTimingRow* row, double ms) {
    if (row->present == 0) return;
    row->latMs = ms;
    row->latMinMs = ms;
    row->latMaxMs = ms;
}

void fillEgress(QuantapTimingRow* row, const QuantapTimingPublished& snap, int stale) {
    // Ring depth after the read, same q-sample path as DSP-in: frames / dacHz.
    row->stage = kTStEgress;
    row->thread = kTThDAC;
    if (stale != 0 || snap.haveQ == 0 || snap.calls == 0 || snap.periodNs == 0 || snap.blockFrames <= 0) return;
    const double dacHz = (double)snap.blockFrames * 1e9 / (double)snap.periodNs;
    if (dacHz <= 0) return;
    row->present = 1;
    const double inv = 1.0 / (double)snap.calls;
    row->latMs = ((double)snap.qSum * inv / dacHz) * 1000.0;
    row->latMinMs = ((double)snap.qMin / dacHz) * 1000.0;
    row->latMaxMs = ((double)snap.qMax / dacHz) * 1000.0;
}

void fillHandoff(QuantapTimingRow* row, const QuantapTimingPublished& snap, int stale) {
    row->stage = kTStHandoff;
    row->thread = kTThTapPack;
    if (stale != 0 || snap.haveQ == 0 || snap.calls == 0) return;
    row->present = 1;
    const double inv = 1.0 / (double)snap.calls;
    row->latMs = ((double)snap.qSum * inv) / 1e6;
    row->latMinMs = (double)snap.qMin / 1e6;
    row->latMaxMs = (double)snap.qMax / 1e6;
}

void fillThread(QuantapTimingTable* out, const QuantapTimingPublished& snap, int stale, int thread) {
    if (stale != 0 || snap.calls == 0) return;
    out->threadPresent[thread] = 1;
    const uint64_t avgNs = snap.threadSumNs / snap.calls;
    out->threadAvgUs[thread] = (double)snap.threadSumNs / (double)snap.calls / 1000.0;
    out->threadMaxUs[thread] = (double)snap.threadMaxNs / 1000.0;
    out->threadSessMaxUs[thread] = (double)snap.threadSessMaxNs / 1000.0;
    out->threadAvgPct[thread] = pctOf(avgNs, snap.periodNs);
    out->threadMaxPct[thread] = pctOf(snap.threadMaxNs, snap.periodNs);
    out->threadSessMaxPct[thread] = pctOf(snap.threadSessMaxNs, snap.periodNs);
    if (snap.periodNs > 0) out->threadPeriodMs[thread] = (double)snap.periodNs / 1e6;
    if (snap.blockFrames > 0) out->threadBlockFrames[thread] = snap.blockFrames;
    double head = 100.0 - out->threadMaxPct[thread];
    if (head < 0) head = 0;
    out->headroomPct[thread] = head;
}

void applySnapMeta(QuantapTimingTable* out, const QuantapTimingPublished& snap) {
    if (out->tapHz <= 0 && snap.periodNs > 0 && snap.blockFrames > 0) {
        out->tapHz = (double)snap.blockFrames * 1e9 / (double)snap.periodNs;
    }
    out->overBudget += snap.overBudget;
}

void composeTapIO(QuantapTimingTable* out, const QuantapTimingPublished& snap, int stale) {
    if (snap.live == 0) return;
    applySnapMeta(out, snap);
    fillCPURow(&out->rows[kTStTapIOProc], snap, kTStTapIOProc, stale);
    fillThread(out, snap, stale, kTThTapIO);
}

void composeTapPack(QuantapTimingTable* out, const QuantapTimingPublished& snap, int stale) {
    if (snap.live == 0) return;
    applySnapMeta(out, snap);
    fillHandoff(&out->rows[kTStHandoff], snap, stale);
    const int cpu[] = {kTStGrid, kTStHunt, kTStConvert, kTStTapRing};
    for (int i = 0; i < 4; ++i) fillCPURow(&out->rows[cpu[i]], snap, cpu[i], stale);
    fillThread(out, snap, stale, kTThTapPack);
}

void composeDSP(QuantapTimingTable* out, const QuantapTimingPublished& snap, int stale) {
    if (snap.live == 0) return;
    applySnapMeta(out, snap);
    out->blockFrames = snap.blockFrames;
    out->dspInStarve = snap.starveDelta;
    fillDSPIn(&out->rows[kTStDSPIn], snap, stale);
    const int cpu[] = {kTStLift, kTStPEQ, kTStLoudness, kTStCrossfeed, kTStFIR, kTStLimiter, kTStPack, kTStABWrite};
    for (int i = 0; i < 8; ++i) fillCPURow(&out->rows[cpu[i]], snap, cpu[i], stale);
    if (stale == 0 && snap.loudnessPresent == 0) out->rows[kTStLoudness].present = 0;
    if (stale == 0 && snap.xfeedPresent == 0) out->rows[kTStCrossfeed].present = 0;
    applyFixedLat(&out->rows[kTStPEQ], snap.peqLatMs);
    applyFixedLat(&out->rows[kTStLoudness], 0);
    applyFixedLat(&out->rows[kTStCrossfeed], 0);
    applyFixedLat(&out->rows[kTStPack], 0);
    fillThread(out, snap, stale, kTThDSP);
}

void composeDAC(QuantapTimingTable* out, const QuantapTimingPublished& snap, int stale) {
    if (snap.live == 0) return;
    out->overBudget += snap.overBudget;
    if (snap.blockFrames > 0) out->dacFrames = snap.blockFrames;
    if (out->dacHz <= 0 && snap.periodNs > 0 && snap.blockFrames > 0) {
        out->dacHz = (double)snap.blockFrames * 1e9 / (double)snap.periodNs;
    }
    fillCPURow(&out->rows[kTStDACRender], snap, kTStDACRender, stale);
    fillEgress(&out->rows[kTStEgress], snap, stale);
    fillThread(out, snap, stale, kTThDAC);
}

void addLatency(QuantapTimingTable* out) {
    double sum = 0, mn = 0, mx = 0;
    for (int i = 0; i < kTStCount; ++i) {
        const QuantapTimingRow& r = out->rows[i];
        if (r.present == 0 || quantap_timing_stage_has_lat(i) == 0) continue;
        sum += r.latMs;
        mn += r.latMinMs;
        mx += r.latMaxMs;
    }
    // A frame also waits while its DSP block is processed before it reaches the egress ring.
    if (out->threadPresent[kTThDSP] != 0) {
        sum += out->threadAvgUs[kTThDSP] / 1000.0;
        mn += out->threadAvgUs[kTThDSP] / 1000.0;
        mx += out->threadMaxUs[kTThDSP] / 1000.0;
    }
    out->totalLatMs = sum;
    out->totalLatMinMs = mn;
    out->totalLatMaxMs = mx;
}

void sumCore(QuantapTimingTable* out) {
    double sum = 0;
    for (int t = 0; t < kTThCount; ++t) {
        if (out->threadPresent[t] != 0) sum += out->threadAvgPct[t];
    }
    out->totalCorePct = sum;
}

void applyWarn(QuantapTimingTable* out, int stale) {
    int warn = 0;
    if (stale != 0) warn |= kTWnStale;
    for (int t = 0; t < kTThCount; ++t) {
        if (out->threadPresent[t] == 0) continue;
        if (out->threadMaxPct[t] > 100.0) warn |= kTWnOverBudget;
        if (out->headroomPct[t] < 20.0) warn |= kTWnHeadroom;
    }
    if (out->overBudget > 0) warn |= kTWnOverBudget;
    if (out->skips > 0) warn |= kTWnSkip;
    if (out->underruns > 0) warn |= kTWnUnderrun;
    if (out->dspInStarve > 0) warn |= kTWnStarve;
    out->warn = warn;
}

void buildSummary(const QuantapTimingTable* t, char* dst, int cap) {
    if (dst == nullptr || cap <= 0) return;
    snprintf(dst, (size_t)cap, "%d %llu %llu %llu %llu %llu %.0f %.0f %d", t->warn, (unsigned long long)t->skips,
             (unsigned long long)t->underruns, (unsigned long long)t->overBudget, (unsigned long long)t->tapDrops,
             (unsigned long long)t->dspInStarve, t->tapHz, t->dacHz, t->multiplier);
}

void emitLogs(QuantapTimingTable* t, uint64_t nowNs, int live) {
    LastLog& logged = lastLog();
    if (live == 0 && t->warn == 0 && logged.summary[0] == '\0') return;
    t->warnLine[0] = '\0';
    t->logLine[0] = '\0';
    quantap_timing_format_log(t, t->logLine, (int)sizeof(t->logLine));
    const int newWarn = t->warn & ~logged.warn;
    if (newWarn != 0) {
        quantap_timing_format_warn(t, t->warnLine, (int)sizeof(t->warnLine));
        if (t->warnLine[0] != '\0' && quantap_rt_log_allows(quantapLogAmountGeneral)) {
            QuantapRTLogRecord rec = quantap_rt_log_record_zero();
            rec.amount = (uint8_t)quantapLogAmountGeneral;
            rec.kind = (uint8_t)quantapRTLogKindNote;
            rec.component = (uint32_t)quantapLogComponentMixClock;
            quantap_rt_log_record_set_text(&rec, t->warnLine);
            quantap_rt_log_push(&rec);
        }
    }
    char summary[160];
    buildSummary(t, summary, (int)sizeof(summary));
    const int changed = strcmp(summary, logged.summary) != 0;
    const int heartbeat = live != 0 && (logged.ns == 0 || (nowNs >= logged.ns && nowNs - logged.ns >= 30000000000ull));
    if (changed || heartbeat) {
        if (t->logLine[0] != '\0' &&
            quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentMixClock)) {
            QuantapRTLogRecord rec = quantap_rt_log_record_zero();
            rec.amount = (uint8_t)quantapLogAmountDebug;
            rec.kind = (uint8_t)quantapRTLogKindNote;
            rec.component = (uint32_t)quantapLogComponentMixClock;
            quantap_rt_log_record_set_text(&rec, t->logLine);
            quantap_rt_log_push(&rec);
        }
        memcpy(logged.summary, summary, sizeof(logged.summary));
        logged.summary[sizeof(logged.summary) - 1] = '\0';
        logged.ns = nowNs;
    }
    logged.warn = t->warn;
}

} // namespace

void quantap_timing_bind(int thread, QuantapTimingAcc* acc) {
    if (thread < 0 || thread >= kTThCount) return;
    gAcc[thread].publish(acc);
}

void quantap_timing_unbind(int thread, QuantapTimingAcc* acc) {
    if (thread < 0 || thread >= kTThCount) return;
    const bool removed = gAcc[thread].unpublishAndWait(acc);
    if (removed && (thread == kTThDAC || thread == kTThTapIO)) quantap_timing_e2e_reset();
}

QuantapTimingAcc* quantap_timing_bound(int thread) {
    if (thread < 0 || thread >= kTThCount) return nullptr;
    return gAcc[thread].peek();
}

bool quantap_timing_try_read_bound(int thread, QuantapTimingPublished* out) {
    if (thread < 0 || thread >= kTThCount || out == nullptr) return false;
    bool ok = false;
    gAcc[thread].withBorrowed([&](QuantapTimingAcc* acc) {
        ok = acc->tryRead(out) != 0;
    });
    return ok;
}

void quantap_timing_reset_bound_peaks(int thread) {
    if (thread < 0 || thread >= kTThCount) return;
    gAcc[thread].withBorrowed([](QuantapTimingAcc* acc) {
        acc->resetPeaks();
    });
}

void quantap_timing_reset_composer(void) {
    {
        quantap::support::UnfairLockGuard lock(gComposerMu);
        lastLog() = LastLog{};
    }
    quantap_timing_reset_side();
    quantap_timing_e2e_reset();
}

void quantap_timing_note(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    const uint64_t* stageNs,
    int64_t qSample,
    int sampledQ,
    uint64_t threadNs) QUANTAP_RT {
    if (acc == nullptr) return;
    acc->periodNs = periodNs;
    acc->blockFrames = blockFrames;
    if (acc->armed == 0) {
        acc->winStartNs = nowNs;
        acc->starve0 = acc->starveNow;
        acc->armed = 1;
    } else {
        acc->closeIfDue(nowNs);
    }
    acc->addCall(stageNs, qSample, sampledQ, threadNs);
}

void quantap_timing_note_single_stage(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    int stage,
    uint64_t stageNs,
    int64_t qSample,
    int sampledQ) QUANTAP_RT {
    if (acc == nullptr) return;
    acc->periodNs = periodNs;
    acc->blockFrames = blockFrames;
    if (acc->armed == 0) {
        acc->winStartNs = nowNs;
        acc->starve0 = acc->starveNow;
        acc->armed = 1;
    } else {
        acc->closeIfDue(nowNs);
    }
    acc->addSingleStageCall(stage, stageNs, qSample, sampledQ);
}

void quantap_timing_dsp_note(
    QuantapTimingAcc* acc,
    uint64_t nowNs,
    uint64_t periodNs,
    int blockFrames,
    const uint64_t* stageNs,
    int64_t inFrames,
    int xfeedPresent,
    int loudnessPresent,
    double peqLatMs) QUANTAP_RT {
    if (acc == nullptr) return;
    acc->xfeedPresent = xfeedPresent != 0 ? 1 : 0;
    acc->loudnessPresent = loudnessPresent != 0 ? 1 : 0;
    acc->peqLatMs = (peqLatMs > 0.0 && std::isfinite(peqLatMs)) ? peqLatMs : 0.0;
    // One starve per input gap (a block more than 1.5 periods late), not per empty poll: the DSP
    // waits for input before every block.
    const uint64_t last = acc->lastBlockNs;
    if (last != 0 && periodNs > 0 && nowNs > last && (double)(nowNs - last) > 1.5 * (double)periodNs) {
        acc->starveNow += 1;
    }
    acc->lastBlockNs = nowNs;
    quantap_timing_note(acc, nowNs, periodNs, blockFrames, stageNs, inFrames, 1, 0);
}

void quantap_timing_dsp_tick(QuantapTimingAcc* acc, uint64_t nowNs) QUANTAP_RT {
    if (acc == nullptr) return;
    if (acc->armed == 0) {
        acc->winStartNs = nowNs;
        acc->starve0 = acc->starveNow;
        acc->armed = 1;
        return;
    }
    acc->closeIfDue(nowNs);
}

namespace {

// Returns 1 when some thread is live and fresh (heartbeat allowed).
int copyTable(QuantapTimingTable* out, uint64_t now) {
    clearTable(out);
    int live = 0;
    int fresh = 0;
    double newestAge = 0;
    int haveAge = 0;

    auto take = [&](int thread, void (*compose)(QuantapTimingTable*, const QuantapTimingPublished&, int)) {
        QuantapTimingPublished snap;
        if (!quantap_timing_try_read_bound(thread, &snap) || snap.live == 0) return;
        live = 1;
        double age = 0;
        if (snap.publishedAtNs != 0 && now >= snap.publishedAtNs) {
            age = (double)(now - snap.publishedAtNs) / 1e9;
        }
        if (haveAge == 0 || age < newestAge) newestAge = age;
        haveAge = 1;
        const int stale = age > 4.0 ? 1 : 0;
        if (stale == 0) fresh = 1;
        compose(out, snap, stale);
    };

    take(kTThTapIO, composeTapIO);
    take(kTThTapPack, composeTapPack);
    take(kTThDSP, composeDSP);
    take(kTThDAC, composeDAC);
    if (haveAge != 0) out->windowAgeS = newestAge;
    quantap_timing_fill_fixed_latency(out);
    quantap_timing_e2e_fill(out, now);
    quantap_timing_apply_health(out);
    sumCore(out);
    addLatency(out);
    applyWarn(out, live != 0 && fresh == 0 ? 1 : 0);
    quantap_timing_format_table(out);
    return live != 0 && fresh != 0 ? 1 : 0;
}

} // namespace

void quantap_timing_copy_table(QuantapTimingTable* out) {
    if (out == nullptr) return;
    (void)copyTable(out, quantap_now_ns());
}

void quantap_timing_log_tick(void) {
    const uint64_t now = quantap_now_ns();
    quantap::support::UnfairLockGuard lock(gComposerMu);
    if (now < lastLog().nextTickNs) return;
    lastLog().nextTickNs = now + kTickNs;
    QuantapTimingTable table{};
    const int live = copyTable(&table, now);
    emitLogs(&table, now, live);
}
