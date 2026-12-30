#include "AudioTimingAcc.hpp"
#include "AudioTimingBridge.h"

#include <stdio.h>
#include <string.h>

// The timing table as grid cells. One precision rule per column, the same for every row:
// CPU time in whole µs, CPU share in % with one decimal, delay in ms with one decimal.
// Ranges go in the note column so they never widen a number column.
// % is of that thread's allowed block time; delay is audio wait, not compute.

namespace {

constexpr const char* kNone = "\xE2\x80\x94";
constexpr int kColAvgUs = 1;
constexpr int kColAvgPct = 4;
constexpr int kColLat = 7;
constexpr int kColNote = 8;

const char* const kHeaders[QUANTAP_TIMING_GRID_COLS] = {
    "Stage", "avg \xC2\xB5s", "max \xC2\xB5s", "sess \xC2\xB5s", "avg %", "max %", "sess %", "delay ms", ""};

void setCell(QuantapTimingGridRow* row, int col, const char* text) {
    snprintf(row->cells[col], sizeof(row->cells[col]), "%s", text);
}

void setNum(QuantapTimingGridRow* row, int col, int on, const char* fmt, double v) {
    if (on == 0) {
        setCell(row, col, kNone);
        return;
    }
    snprintf(row->cells[col], sizeof(row->cells[col]), fmt, v);
}

void setGroupedUs(QuantapTimingGridRow* row, int col, int on, double us) {
    if (on == 0) {
        setCell(row, col, kNone);
        return;
    }
    char grouped[24];
    quantap_timing_format_grouped(grouped, (int)sizeof(grouped), (long long)std::llround(us));
    setCell(row, col, grouped);
}

void setCPU(QuantapTimingGridRow* row, int on, const double us[3], const double pct[3]) {
    for (int i = 0; i < 3; ++i) setGroupedUs(row, kColAvgUs + i, on, us[i]);
    for (int i = 0; i < 3; ++i) setNum(row, kColAvgPct + i, on, "%.1f", pct[i]);
}

void setBlockNote(QuantapTimingGridRow* row, const QuantapTimingTable* t, int th) {
    if (t->threadBlockFrames[th] > 0 && t->threadPeriodMs[th] > 0) {
        char frames[24];
        quantap_timing_format_grouped(frames, (int)sizeof(frames), t->threadBlockFrames[th]);
        snprintf(row->cells[kColNote], sizeof(row->cells[kColNote]), "block %s fr / %.1f ms", frames,
                 t->threadPeriodMs[th]);
    } else if (t->threadPeriodMs[th] > 0) {
        snprintf(row->cells[kColNote], sizeof(row->cells[kColNote]), "allowance %.1f ms", t->threadPeriodMs[th]);
    }
}

QuantapTimingGridRow* addRow(QuantapTimingGrid* out, int kind, const char* label) {
    if (out->rowCount >= QUANTAP_TIMING_GRID_ROWS) return nullptr;
    QuantapTimingGridRow* row = &out->rows[out->rowCount];
    out->rowCount += 1;
    memset(row, 0, sizeof(*row));
    row->kind = kind;
    setCell(row, 0, label);
    return row;
}

void addStage(QuantapTimingGrid* out, const QuantapTimingRow& r, int stale) {
    QuantapTimingGridRow* row = addRow(out, quantapTimingGridKindStage, quantap_timing_stage_name(r.stage));
    if (row == nullptr) return;
    const int on = stale == 0 && r.present != 0;
    const int lat = on && quantap_timing_stage_has_lat(r.stage);
    const double us[3] = {r.avgUs, r.maxUs, r.sessMaxUs};
    const double pct[3] = {r.avgPct, r.maxPct, r.sessMaxPct};
    setCPU(row, on && quantap_timing_stage_is_cpu(r.stage), us, pct);
    setNum(row, kColLat, lat, "%.1f", r.latMs);
    if (lat && quantap_timing_stage_has_range(r.stage)) {
        snprintf(row->cells[kColNote], sizeof(row->cells[kColNote]), "%.0f\xE2\x80\x93%.0f ms", r.latMinMs, r.latMaxMs);
    }
    row->warn = on && r.warn != 0 ? 1 : 0;
}

void addOther(QuantapTimingGrid* out, const QuantapTimingTable* t, int th, int stale) {
    QuantapTimingGridRow* row = addRow(out, quantapTimingGridKindOther, "Other");
    if (row == nullptr) return;
    const int on = stale == 0 && t->threadPresent[th] != 0;
    int usOn = 0;
    double us[3], pct[3];
    quantap_timing_other_of_thread(t, th, &usOn, us, pct);
    setCPU(row, on, us, pct);
    if (on == 0 || usOn == 0) {
        for (int i = 0; i < 3; ++i) setNum(row, kColAvgUs + i, 0, "%.0f", 0);
    }
    setNum(row, kColLat, 0, "%.1f", 0);
}

void addSummary(QuantapTimingGrid* out, const QuantapTimingTable* t, int th, int stale) {
    QuantapTimingGridRow* row = addRow(out, quantapTimingGridKindSummary, quantap_timing_thread_total(th));
    if (row == nullptr) return;
    const int on = stale == 0 && t->threadPresent[th] != 0;
    const double us[3] = {t->threadAvgUs[th], t->threadMaxUs[th], t->threadSessMaxUs[th]};
    const double pct[3] = {t->threadAvgPct[th], t->threadMaxPct[th], t->threadSessMaxPct[th]};
    setCPU(row, on, us, pct);
    setNum(row, kColLat, 0, "%.1f", 0);
    if (on && t->threadPeriodMs[th] > 0) {
        snprintf(row->cells[kColNote], sizeof(row->cells[kColNote]), "of %.1f ms allowance", t->threadPeriodMs[th]);
    }
    row->warn = on && t->headroomPct[th] < 20.0 ? 1 : 0;
}

int threadShown(const QuantapTimingTable* t, int th) {
    if (t->threadPresent[th] != 0) return 1;
    for (int s = quantap_timing_thread_first_stage(th); s <= quantap_timing_thread_last_stage(th); ++s) {
        if (t->rows[s].present != 0) return 1;
    }
    return 0;
}

} // namespace

void quantap_timing_build_grid(const QuantapTimingTable* t, QuantapTimingGrid* out) {
    if (out == nullptr) return;
    memset(out, 0, sizeof(*out));
    if (t == nullptr) return;
    snprintf(out->title, sizeof(out->title), "Timing \xC2\xB7 2 s window");
    if (t->tapHz > 0) {
        snprintf(out->title, sizeof(out->title), "Timing \xC2\xB7 2 s window \xC2\xB7 Source %.1f kHz", t->tapHz / 1000.0);
    } else if (t->dacHz > 0) {
        snprintf(out->title, sizeof(out->title), "Timing \xC2\xB7 2 s window \xC2\xB7 DAC %.1f kHz", t->dacHz / 1000.0);
    }
    snprintf(out->caption, sizeof(out->caption),
             "%% is of that thread's allowed block time, shown on each group. "
             "Other is unused allowance. Delay is audio wait, not compute.");
    const int stale = (t->warn & kTWnStale) != 0 ? 1 : 0;
    if (t->e2ePresent != 0 && stale == 0) {
        snprintf(out->headline, sizeof(out->headline),
                 "End-to-end %.1f ms (%.1f\xE2\x80\x93%.1f) \xC2\xB7 sess max %.1f ms", t->e2eMs, t->e2eMinMs,
                 t->e2eMaxMs, t->e2eSessMaxMs);
    }
    for (int th = 0; th < kTThCount; ++th) {
        if (threadShown(t, th) == 0) continue;
        QuantapTimingGridRow* title = addRow(out, quantapTimingGridKindSection, quantap_timing_thread_title(th));
        if (title != nullptr) setBlockNote(title, t, th);
        for (int s = quantap_timing_thread_first_stage(th); s <= quantap_timing_thread_last_stage(th); ++s) {
            if (t->rows[s].present == 0 && stale == 0) continue;
            addStage(out, t->rows[s], stale);
        }
        addOther(out, t, th, stale);
        addSummary(out, t, th, stale);
    }
    snprintf(out->coreLoad, sizeof(out->coreLoad),
             "CPU load %.1f%% of one core, not of the block-time %% above", t->totalCorePct);
    snprintf(out->total, sizeof(out->total), "Delay %.1f ms (%.0f\xE2\x80\x93%.0f)", t->totalLatMs, t->totalLatMinMs,
             t->totalLatMaxMs);
    char skips[24], underruns[24], over[24], drops[24], starve[24];
    quantap_timing_format_grouped(skips, (int)sizeof(skips), (long long)t->skips);
    quantap_timing_format_grouped(underruns, (int)sizeof(underruns), (long long)t->underruns);
    quantap_timing_format_grouped(over, (int)sizeof(over), (long long)t->overBudget);
    quantap_timing_format_grouped(drops, (int)sizeof(drops), (long long)t->tapDrops);
    quantap_timing_format_grouped(starve, (int)sizeof(starve), (long long)t->dspInStarve);
    snprintf(out->counts, sizeof(out->counts),
             "skips %s \xC2\xB7 underruns %s \xC2\xB7 over budget %s \xC2\xB7 drops %s \xC2\xB7 starve %s", skips,
             underruns, over, drops, starve);
}

int quantap_timing_copy_grid(QuantapTimingGrid* out) {
    if (out == nullptr) return 0;
    QuantapTimingTable table;
    quantap_timing_copy_table(&table);
    quantap_timing_build_grid(&table, out);
    return out->rowCount;
}

double quantap_timing_live_delay_ms(void) {
    QuantapTimingTable table{};
    quantap_timing_copy_table(&table);
    if ((table.warn & kTWnStale) != 0) return 0.0;
    int anyThread = 0;
    for (int th = 0; th < kTThCount; ++th) {
        if (table.threadPresent[th] != 0) anyThread = 1;
    }
    if (anyThread == 0) return 0.0;
    if (table.e2ePresent != 0 && table.e2eMs > 0.0) return table.e2eMs;
    return table.totalLatMs > 0.0 ? table.totalLatMs : 0.0;
}

void quantap_timing_reset_peaks(void) {
    for (int th = 0; th < kTThCount; ++th) {
        quantap_timing_reset_bound_peaks(th);
    }
    quantap_timing_e2e_reset();
    quantap_timing_reset_health_peaks();
}

const char* quantap_timing_grid_cell(const QuantapTimingGrid* grid, int row, int col) {
    if (grid == nullptr || row < 0 || row >= grid->rowCount || col < 0 || col >= QUANTAP_TIMING_GRID_COLS) return "";
    return grid->rows[row].cells[col];
}

const char* quantap_timing_grid_header(int col) {
    if (col < 0 || col >= QUANTAP_TIMING_GRID_COLS) return "";
    return kHeaders[col];
}

const char* quantap_timing_stage_help(const char* label) {
    if (label == nullptr || label[0] == '\0') return "";
    if (strcmp(label, "TAP IOProc") == 0)
        return "CoreAudio process-tap callback: copies captured Music frames into the lock-free handoff slot.";
    if (strcmp(label, "Handoff") == 0)
        return "Audio wait inside the lock-free capture handoff queue between CoreAudio IOProc and the pack worker.";
    if (strcmp(label, "Grid + vote") == 0)
        return "Inspects incoming sample LSBs to confirm exact 16-bit or 24-bit integer depth and source cadence.";
    if (strcmp(label, "Hunt") == 0)
        return "Evaluates whether the mix nominal sample rate matches Music's native track clock.";
    if (strcmp(label, "Convert") == 0)
        return "Snaps CATap float32 samples once onto the exact integer grid (no dither or loss on clean PCM).";
    if (strcmp(label, "Ring write") == 0)
        return "Packs stereo integer words and writes them into the downstream lock-free audio ring.";
    if (strcmp(label, "DSP-in") == 0)
        return "Buffered audio waiting in the DSP ingress ring before the next convolution/upsampling block.";
    if (strcmp(label, "Lift") == 0)
        return "Widens 32-bit integer samples to 64-bit float for full-precision DSP processing.";
    if (strcmp(label, "EQ") == 0)
        return "64-bit EQ / tone shaping stage (Parametric, Graphic, or Convolution; shows linear-phase FIR group delay when active).";
    if (strcmp(label, "Loudness") == 0)
        return "4-band ISO 226:2023 equal-loudness contour applied post-EQ with pole-safe slewing.";
    if (strcmp(label, "Crossfeed") == 0)
        return "Headphone speaker-simulation crossfeed stage between left and right channels.";
    if (strcmp(label, "FIR") == 0)
        return "Linear-phase oversampling FIR convolution filter; fixed delay reflects filter group delay.";
    if (strcmp(label, "Limiter") == 0)
        return "Look-ahead peak limiter protecting against inter-sample overs before integer quantization.";
    if (strcmp(label, "Pack") == 0)
        return "Quantizes 64-bit DSP output back to 24-bit or 32-bit integer PCM (with optional TPDF/shaped dither).";
    if (strcmp(label, "A/B + write") == 0)
        return "Updates aligned A/B comparison lanes and writes finished integer PCM into the DAC egress ring.";
    if (strcmp(label, "Egress ring") == 0)
        return "Buffered output audio waiting in the lock-free egress ring ahead of the DAC hardware callback.";
    if (strcmp(label, "DAC render") == 0)
        return "Real-time AUHAL output callback filling the DAC hardware buffer.";
    if (strcmp(label, "Device") == 0)
        return "Hardware safety offset, stream buffer, and DAC transport latency reported by CoreAudio.";
    if (strcmp(label, "Other") == 0)
        return "Unattributed overhead on this thread; remaining % up to 100% is unused headroom.";
    if (strncmp(label, "Capture", 7) == 0 || strncmp(label, "TAP", 3) == 0)
        return "Capture & pack thread budget: % columns show share of one callback slice, not total CPU.";
    if (strncmp(label, "DSP", 3) == 0)
        return "DSP worker thread budget: % columns show share of one DSP block period.";
    if (strncmp(label, "DAC", 3) == 0 || strncmp(label, "Output", 6) == 0)
        return "Real-time DAC render callback budget: keep well below 100% to avoid audio dropouts.";
    return "";
}
