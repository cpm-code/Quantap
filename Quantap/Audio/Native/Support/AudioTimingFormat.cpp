#include "AudioTimingAcc.hpp"
#include "AudioTimingBridge.h"

#include <cmath>
#include <stdio.h>
#include <string.h>

namespace {

constexpr char kDash0 = '\xE2';
constexpr char kDash1 = '\x80';
constexpr char kDash2 = '\x94';

int putDash(char* dst, int cap, int width) {
    if (dst == nullptr || cap <= 0) return 0;
    int n = 0;
    const int spaces = width > 1 ? width - 1 : 0;
    for (int i = 0; i < spaces && n + 1 < cap; ++i) dst[n++] = ' ';
    if (n + 3 < cap) {
        dst[n++] = kDash0;
        dst[n++] = kDash1;
        dst[n++] = kDash2;
    }
    dst[n] = '\0';
    return n;
}

int fmtUs(char* dst, int cap, int on, double us) {
    if (dst == nullptr || cap <= 0) return 0;
    if (on == 0) return putDash(dst, cap, 7);
    char grouped[24];
    quantap_timing_format_grouped(grouped, (int)sizeof(grouped), (long long)std::llround(us));
    return snprintf(dst, (size_t)cap, "%7s", grouped);
}

int fmtPct(char* dst, int cap, int on, double pct) {
    if (dst == nullptr || cap <= 0) return 0;
    if (on == 0) return putDash(dst, cap, 5);
    return snprintf(dst, (size_t)cap, "%5.1f", pct);
}

int fmtLat(char* dst, int cap, int on, double ms) {
    if (dst == nullptr || cap <= 0) return 0;
    if (on == 0) return putDash(dst, cap, 7);
    return snprintf(dst, (size_t)cap, "%7.1f", ms);
}

int fmtKHz(char* dst, int cap, double hz) {
    if (dst == nullptr || cap <= 0) return 0;
    if (hz <= 0) return snprintf(dst, (size_t)cap, "-");
    return snprintf(dst, (size_t)cap, "%.1fk", hz / 1000.0);
}

int rowHasCPU(int stage) { return quantap_timing_stage_is_cpu(stage); }

int rowHasLat(int stage) { return quantap_timing_stage_has_lat(stage); }

} // namespace

int quantap_timing_stage_has_range(int stage) { return stage == kTStDSPIn || stage == kTStHandoff || stage == kTStEgress; }

const char* quantap_timing_stage_name(int stage) {
    switch (stage) {
    case kTStTapIOProc:
        return "TAP IOProc";
    case kTStHandoff:
        return "Handoff";
    case kTStGrid:
        return "Grid + vote";
    case kTStHunt:
        return "Hunt";
    case kTStConvert:
        return "Convert";
    case kTStTapRing:
        return "Ring write";
    case kTStDSPIn:
        return "DSP-in";
    case kTStLift:
        return "Lift";
    case kTStPEQ:
        return "PEQ";
    case kTStLoudness:
        return "Loudness";
    case kTStCrossfeed:
        return "Crossfeed";
    case kTStFIR:
        return "FIR";
    case kTStLimiter:
        return "Limiter";
    case kTStPack:
        return "Pack";
    case kTStABWrite:
        return "A/B + write";
    case kTStEgress:
        return "Egress ring";
    case kTStDACRender:
        return "DAC render";
    case kTStDevice:
        return "Device";
    default:
        return "";
    }
}

const char* quantap_timing_thread_title(int thread) {
    switch (thread) {
    case kTThTapIO:
        return "Source IO";
    case kTThTapPack:
        return "Source";
    case kTThDSP:
        return "DSP";
    case kTThDAC:
        return "DAC";
    default:
        return "";
    }
}

const char* quantap_timing_thread_total(int thread) {
    switch (thread) {
    case kTThTapIO:
        return "IO thread";
    case kTThTapPack:
        return "pack thread";
    case kTThDSP:
        return "DSP thread";
    case kTThDAC:
        return "DAC thread";
    default:
        return "";
    }
}

namespace {

void formatRow(char* dst, int cap, const QuantapTimingRow* row, int stale) {
    if (dst == nullptr || cap <= 0) return;
    char avg[16], mx[16], sess[16], ap[12], mp[12], sp[12], lat[16];
    const int on = stale == 0 && row->present != 0;
    const int cpu = on && rowHasCPU(row->stage);
    const int latOn = on && rowHasLat(row->stage);
    fmtUs(avg, (int)sizeof(avg), cpu, row->avgUs);
    fmtUs(mx, (int)sizeof(mx), cpu, row->maxUs);
    fmtUs(sess, (int)sizeof(sess), cpu, row->sessMaxUs);
    fmtPct(ap, (int)sizeof(ap), cpu, row->avgPct);
    fmtPct(mp, (int)sizeof(mp), cpu, row->maxPct);
    fmtPct(sp, (int)sizeof(sp), cpu, row->sessMaxPct);
    fmtLat(lat, (int)sizeof(lat), latOn, row->latMs);
    const char mark = (on && row->warn != 0) ? '!' : ' ';
    int n = snprintf(dst, (size_t)cap, "%c %-12s %s %s %s %s %s %s %s", mark, quantap_timing_stage_name(row->stage), avg, mx, sess, ap, mp, sp, lat);
    if (n < 0) n = 0;
    if (latOn && quantap_timing_stage_has_range(row->stage) && n < cap) {
        n += snprintf(dst + n, (size_t)(cap - n), " (%.0f-%.0f)", row->latMinMs, row->latMaxMs);
    }
    if (n >= cap) dst[cap - 1] = '\0';
}

void formatThread(char* dst, int cap, const QuantapTimingTable* t, int thread, int stale) {
    if (dst == nullptr || cap <= 0) return;
    const int on = stale == 0 && t->threadPresent[thread] != 0;
    char avg[16], mx[16], sess[16], ap[12], mp[12], sp[12];
    fmtUs(avg, (int)sizeof(avg), on, t->threadAvgUs[thread]);
    fmtUs(mx, (int)sizeof(mx), on, t->threadMaxUs[thread]);
    fmtUs(sess, (int)sizeof(sess), on, t->threadSessMaxUs[thread]);
    fmtPct(ap, (int)sizeof(ap), on, t->threadAvgPct[thread]);
    fmtPct(mp, (int)sizeof(mp), on, t->threadMaxPct[thread]);
    fmtPct(sp, (int)sizeof(sp), on, t->threadSessMaxPct[thread]);
    int n = snprintf(dst, (size_t)cap, "  = %-10s %s %s %s %s %s %s", quantap_timing_thread_total(thread), avg, mx, sess, ap, mp, sp);
    if (on && n < cap) n += snprintf(dst + n, (size_t)(cap - n), "   headroom %0.0f%%", t->headroomPct[thread]);
    if (n >= cap) dst[cap - 1] = '\0';
}

void formatOther(char* dst, int cap, const QuantapTimingTable* t, int thread, int stale) {
    if (dst == nullptr || cap <= 0) return;
    const int on = stale == 0 && t->threadPresent[thread] != 0;
    int usOn = 0;
    double us[3], pct[3];
    quantap_timing_other_of_thread(t, thread, &usOn, us, pct);
    char avg[16], mx[16], sess[16], ap[12], mp[12], sp[12];
    fmtUs(avg, (int)sizeof(avg), on && usOn, us[0]);
    fmtUs(mx, (int)sizeof(mx), on && usOn, us[1]);
    fmtUs(sess, (int)sizeof(sess), on && usOn, us[2]);
    fmtPct(ap, (int)sizeof(ap), on, pct[0]);
    fmtPct(mp, (int)sizeof(mp), on, pct[1]);
    fmtPct(sp, (int)sizeof(sp), on, pct[2]);
    snprintf(dst, (size_t)cap, "  %-14s %s %s %s %s %s %s", "Other", avg, mx, sess, ap, mp, sp);
}

int addLine(QuantapTimingTable* t, const char* s) {
    if (t->lineCount >= 40) return 0;
    snprintf(t->lines[t->lineCount], 100, "%s", s);
    t->lineCount += 1;
    return 1;
}

void padLines(QuantapTimingTable* t) {
    int width = 0;
    for (int i = 0; i < t->lineCount; ++i) {
        const int w = quantap_timing_line_display_width(t->lines[i]);
        if (w > width) width = w;
    }
    for (int i = 0; i < t->lineCount; ++i) {
        const int w = quantap_timing_line_display_width(t->lines[i]);
        if (w >= width) continue;
        const size_t n = strlen(t->lines[i]);
        const int extra = width - w;
        if (n + (size_t)extra < 99) {
            memset(t->lines[i] + n, ' ', (size_t)extra);
            t->lines[i][n + (size_t)extra] = '\0';
        }
    }
}

} // namespace

int quantap_timing_line_display_width(const char* line) {
    if (line == nullptr) return 0;
    int w = 0;
    const auto* p = reinterpret_cast<const unsigned char*>(line);
    while (*p != 0) {
        int step = 1;
        if ((*p & 0xE0) == 0xC0 && p[1] != 0)
            step = 2;
        else if ((*p & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0)
            step = 3;
        else if ((*p & 0xF8) == 0xF0 && p[1] != 0 && p[2] != 0 && p[3] != 0)
            step = 4;
        w += 1;
        p += step;
    }
    return w;
}

void quantap_timing_format_table(QuantapTimingTable* table) {
    if (table == nullptr) return;
    table->lineCount = 0;
    char line[100];
    snprintf(line, sizeof(line), "Timing · 2 s window");
    if (table->tapHz > 0) {
        char hz[16];
        fmtKHz(hz, (int)sizeof(hz), table->tapHz);
        snprintf(line, sizeof(line), "Timing · 2 s window · %s", hz);
    }
    addLine(table, line);
    // Right under the title: this is the headline figure.
    const int stale = (table->warn & kTWnStale) != 0 ? 1 : 0;
    if (table->e2ePresent != 0 && stale == 0) {
        snprintf(line, sizeof(line), "== End-to-end %.1f ms (%.1f-%.1f) · sess max %.1f ms", table->e2eMs, table->e2eMinMs,
                 table->e2eMaxMs, table->e2eSessMaxMs);
        addLine(table, line);
    }
    addLine(table, "% is of that thread's allowed block time, shown on each group.");
    addLine(table, "Other is unused allowance. Delay is audio wait, not compute.");
    addLine(table, "  Stage          avg us   max us  sess us   avg%   max%  sess%  delay ms");
    for (int th = 0; th < kTThCount; ++th) {
        int any = table->threadPresent[th];
        const int first = quantap_timing_thread_first_stage(th);
        const int last = quantap_timing_thread_last_stage(th);
        if (any == 0) {
            for (int s = first; s <= last; ++s) {
                if (table->rows[s].present != 0) any = 1;
            }
        }
        if (any == 0) continue;
        if (table->threadBlockFrames[th] > 0 && table->threadPeriodMs[th] > 0) {
            char frames[24];
            quantap_timing_format_grouped(frames, (int)sizeof(frames), table->threadBlockFrames[th]);
            snprintf(line, sizeof(line), "-- %s  block %s fr / %.1f ms --", quantap_timing_thread_title(th), frames,
                     table->threadPeriodMs[th]);
        } else if (table->threadPeriodMs[th] > 0) {
            snprintf(line, sizeof(line), "-- %s  allowance %.1f ms --", quantap_timing_thread_title(th),
                     table->threadPeriodMs[th]);
        } else {
            snprintf(line, sizeof(line), "-- %s --", quantap_timing_thread_title(th));
        }
        addLine(table, line);
        for (int s = first; s <= last; ++s) {
            if (table->rows[s].present == 0 && stale == 0) continue;
            formatRow(line, (int)sizeof(line), &table->rows[s], stale);
            addLine(table, line);
        }
        formatOther(line, (int)sizeof(line), table, th, stale);
        addLine(table, line);
        formatThread(line, (int)sizeof(line), table, th, stale);
        addLine(table, line);
    }
    snprintf(line, sizeof(line), "CPU load %.1f%% of one core, not of the block-time %% above", table->totalCorePct);
    addLine(table, line);
    snprintf(line, sizeof(line), "Delay %.1f ms (%.0f-%.0f)", table->totalLatMs, table->totalLatMinMs,
             table->totalLatMaxMs);
    addLine(table, line);
    snprintf(line, sizeof(line), "   skips %llu · underruns %llu · over budget %llu · drops %llu · starve %llu",
             (unsigned long long)table->skips, (unsigned long long)table->underruns, (unsigned long long)table->overBudget,
             (unsigned long long)table->tapDrops, (unsigned long long)table->dspInStarve);
    addLine(table, line);
    padLines(table);
}

int quantap_timing_format_log(const QuantapTimingTable* table, char* dst, int cap) {
    if (dst == nullptr || cap <= 0) return 0;
    dst[0] = '\0';
    if (table == nullptr) return 0;
    const QuantapTimingRow* r = table->rows;
    auto us = [](const QuantapTimingRow& row) { return row.present ? row.avgUs : 0.0; };
    auto mx = [](const QuantapTimingRow& row) { return row.present ? row.maxUs : 0.0; };
    auto lat = [](const QuantapTimingRow& row) { return row.present ? row.latMs : 0.0; };
    char src[16], dac[16];
    fmtKHz(src, (int)sizeof(src), table->tapHz);
    fmtKHz(dac, (int)sizeof(dac), table->dacHz);
    const int x = table->multiplier > 0 ? table->multiplier : 0;
    // Compact vs design 3.3 so 5-digit us plus 4-digit counts still fit in 416.
    int n = snprintf(dst, (size_t)cap,
                     "timing %s>%s x%d src=%.1f/%.1f dsp=%.1f/%.1f dac=%.1f/%.1f c=%.1f|"
                     "io=%.0f/%.0f grid=%.0f/%.0f hunt=%.0f/%.0f cvt=%.0f/%.0f ring=%.0f/%.0f "
                     "lift=%.0f/%.0f peq=%.0f/%.0f xf=%.0f/%.0f fir=%.0f/%.0f lim=%.0f/%.0f pack=%.0f/%.0f abw=%.0f/%.0f dac=%.0f/%.0f|"
                     "%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%.1f,%.1f tot=%.0f(%.0f-%.0f)|"
                     "skip=%llu under=%llu over=%llu drop=%llu starve=%llu",
                     src, dac, x, table->threadAvgPct[kTThTapPack], table->threadMaxPct[kTThTapPack], table->threadAvgPct[kTThDSP],
                     table->threadMaxPct[kTThDSP], table->threadAvgPct[kTThDAC], table->threadMaxPct[kTThDAC], table->totalCorePct,
                     us(r[kTStTapIOProc]), mx(r[kTStTapIOProc]), us(r[kTStGrid]), mx(r[kTStGrid]), us(r[kTStHunt]), mx(r[kTStHunt]),
                     us(r[kTStConvert]), mx(r[kTStConvert]), us(r[kTStTapRing]), mx(r[kTStTapRing]), us(r[kTStLift]), mx(r[kTStLift]),
                     us(r[kTStPEQ]), mx(r[kTStPEQ]), us(r[kTStCrossfeed]), mx(r[kTStCrossfeed]), us(r[kTStFIR]), mx(r[kTStFIR]),
                     us(r[kTStLimiter]), mx(r[kTStLimiter]), us(r[kTStPack]), mx(r[kTStPack]), us(r[kTStABWrite]), mx(r[kTStABWrite]),
                     us(r[kTStDACRender]), mx(r[kTStDACRender]), lat(r[kTStTapIOProc]), lat(r[kTStHandoff]), lat(r[kTStDSPIn]),
                     lat(r[kTStFIR]), lat(r[kTStLimiter]), lat(r[kTStEgress]), lat(r[kTStDACRender]), lat(r[kTStDevice]),
                     table->totalLatMs, table->totalLatMinMs, table->totalLatMaxMs, (unsigned long long)table->skips,
                     (unsigned long long)table->underruns, (unsigned long long)table->overBudget, (unsigned long long)table->tapDrops,
                     (unsigned long long)table->dspInStarve);
    if (n >= 0 && n < cap && table->e2ePresent != 0) {
        n += snprintf(dst + n, (size_t)(cap - n), "|e2e=%.1f(%.1f-%.1f)/%.1f", table->e2eMs, table->e2eMinMs, table->e2eMaxMs,
                      table->e2eSessMaxMs);
    }
    return n;
}

int quantap_timing_format_warn(const QuantapTimingTable* table, char* dst, int cap) {
    if (dst == nullptr || cap <= 0) return 0;
    dst[0] = '\0';
    if (table == nullptr || table->warn == 0) return 0;
    return snprintf(dst, (size_t)cap, "timing-warn mask=%d headroom=%.0f%% over=%llu starve=%llu age=%.1fs", table->warn,
                    table->headroomPct[kTThDSP], (unsigned long long)table->overBudget, (unsigned long long)table->dspInStarve,
                    table->windowAgeS);
}

static int joinLines(const QuantapTimingTable& table, char* dst, int cap) {
    int n = 0;
    for (int i = 0; i < table.lineCount && n < cap - 1; ++i) {
        const int w = snprintf(dst + n, (size_t)(cap - n), i == 0 ? "%s" : "\n%s", table.lines[i]);
        if (w < 0) break;
        n += w;
    }
    return n < cap ? n : cap - 1;
}

int quantap_timing_copy_text(char* dst, int cap) {
    if (dst == nullptr || cap <= 0) return 0;
    dst[0] = '\0';
    QuantapTimingTable table;
    quantap_timing_copy_table(&table);
    return joinLines(table, dst, cap);
}

void quantap_timing_other_of_thread(
    const QuantapTimingTable* t, int thread, int* usOn, double us[3], double pct[3]) {
    if (usOn != nullptr) *usOn = 0;
    if (us != nullptr) us[0] = us[1] = us[2] = 0;
    if (pct != nullptr) pct[0] = pct[1] = pct[2] = 0;
    if (t == nullptr || thread < 0 || thread >= kTThCount) return;
    const double usedPct[3] = {
        t->threadAvgPct[thread], t->threadMaxPct[thread], t->threadSessMaxPct[thread]};
    const double usedUs[3] = {
        t->threadAvgUs[thread], t->threadMaxUs[thread], t->threadSessMaxUs[thread]};
    for (int i = 0; i < 3; ++i) {
        if (pct != nullptr) pct[i] = usedPct[i] < 100.0 ? 100.0 - usedPct[i] : 0.0;
    }
    double periodUs = 0;
    if (t->threadPeriodMs[thread] > 0) {
        periodUs = t->threadPeriodMs[thread] * 1000.0;
    } else {
        for (int i = 0; i < 3; ++i) {
            if (usedPct[i] > 0) {
                periodUs = usedUs[i] * 100.0 / usedPct[i];
                break;
            }
        }
    }
    if (periodUs <= 0) return;
    if (usOn != nullptr) *usOn = 1;
    if (us != nullptr) {
        for (int i = 0; i < 3; ++i) {
            us[i] = periodUs - usedUs[i];
            if (us[i] < 0) us[i] = 0;
        }
    }
}
