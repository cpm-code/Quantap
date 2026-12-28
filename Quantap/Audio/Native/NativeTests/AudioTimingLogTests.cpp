#include "AudioTimingAcc.hpp"
#include "AudioTimingBridge.h"
#include "ControlHALPort.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"
#include "QuantapRTLog.h"

#include <stdlib.h>
#include <string.h>

namespace {

struct LogFixture {
    QuantapTimingAcc acc;
    int amount = 0;
    uint32_t components = 0;
    LogFixture() {
        quantap_now_test_enable(1);
        quantap_now_test_set(0);
        amount = quantap_rt_log_get_amount();
        components = quantap_rt_log_get_components();
        // Heartbeat is Debug+Mix-clock; warn stays General+Mix-clock.
        quantap_rt_log_set_amount(quantapLogAmountDebug);
        quantap_rt_log_set_components(quantapLogComponentMixClock);
        acc.reset();
        quantap_timing_bind(kTThDAC, &acc);
        quantap_timing_reset_composer();
        count(nullptr, nullptr);
    }
    ~LogFixture() {
        quantap_timing_unbind(kTThDAC, &acc);
        quantap_timing_reset_composer();
        count(nullptr, nullptr);
        quantap_rt_log_set_amount(amount);
        quantap_rt_log_set_components(components);
        quantap_now_test_enable(0);
    }
    // Drains the RT log; counts timing lines and timing-warn notes.
    static void count(int* lines, int* warns) {
        QuantapRTLogRecord rec = quantap_rt_log_record_zero();
        while (quantap_rt_log_pop(&rec)) {
            if (strncmp(rec.text, "timing-warn", 11) == 0) {
                QUANTAP_NATIVE_EXPECT_EQ((int)rec.amount, (int)quantapLogAmountGeneral);
                QUANTAP_NATIVE_EXPECT_EQ((int)rec.component, (int)quantapLogComponentMixClock);
                if (warns != nullptr) *warns += 1;
            } else if (strncmp(rec.text, "timing", 6) == 0) {
                QUANTAP_NATIVE_EXPECT_EQ((int)rec.amount, (int)quantapLogAmountDebug);
                QUANTAP_NATIVE_EXPECT_EQ((int)rec.component, (int)quantapLogComponentMixClock);
                if (lines != nullptr) *lines += 1;
            }
            rec = quantap_rt_log_record_zero();
        }
    }
    // Feeds one DAC block at `now`; a block past the window edge publishes.
    void note(uint64_t now) { noteFrames(now, 512); }
    void noteFrames(uint64_t now, int frames) {
        quantap_now_test_set(now);
        uint64_t stages[kTStCount] = {};
        stages[kTStDACRender] = 1000;
        quantap_timing_note(&acc, now, quantap_timing_period_ns(frames, kPCMRate48000), frames, stages, 1024, 1, 1000);
    }
};

void testCopyTableDoesNotLog() {
    LogFixture f;
    f.note(0);
    f.note(quantap_timing_window_ns());
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    int lines = 0, warns = 0;
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 0);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 0);
}

void testIdleTickIsSilent() {
    LogFixture f;
    quantap_timing_log_tick();
    int lines = 0, warns = 0;
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 0);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 0);
}

void testHeartbeatEvery30s() {
    LogFixture f;
    const uint64_t w = quantap_timing_window_ns();
    f.note(0);
    int lines = 0, warns = 0;
    for (uint64_t k = 1; k <= 16; ++k) {
        f.note(k * w);
        quantap_now_test_set(k * w);
        quantap_timing_log_tick();
        quantap_timing_log_tick();
        LogFixture::count(&lines, &warns);
        // First line on the first live tick, then nothing until 30 s later.
        const int want = (k * w - w) >= 30000000000ull ? 2 : 1;
        QUANTAP_NATIVE_EXPECT_EQ(lines, want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(lines, 2);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 0);
}

void testChangeAndNewWarnLog() {
    LogFixture f;
    const uint64_t w = quantap_timing_window_ns();
    f.note(0);
    f.note(w);
    quantap_now_test_set(w);
    quantap_timing_log_tick();
    int lines = 0, warns = 0;
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 1);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 0);
    quantap_timing_note_skip(1);
    quantap_now_test_set(w + w / 2);
    quantap_timing_log_tick();
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 2);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 1);
    // Second skip: the line changes, but the warning bit is not new.
    quantap_timing_note_skip(1);
    quantap_now_test_set(w + w);
    quantap_timing_log_tick();
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 3);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 1);
}

void testDACFramesField() {
    LogFixture f;
    f.note(0);
    f.note(quantap_timing_window_ns());
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.dacFrames, 512);
    QUANTAP_NATIVE_EXPECT(t.dacHz > 47999.0 && t.dacHz < 48001.0);
}

void testCopyTextJoinsLines() {
    LogFixture f;
    f.note(0);
    f.note(quantap_timing_window_ns());
    char text[2560];
    const int n = quantap_timing_copy_text(text, (int)sizeof(text));
    QUANTAP_NATIVE_EXPECT_EQ(n, (int)strlen(text));
    QUANTAP_NATIVE_EXPECT(strstr(text, "DAC render") != nullptr);
    QUANTAP_NATIVE_EXPECT(strchr(text, '\n') != nullptr);
    char tiny[8];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_text(tiny, (int)sizeof(tiny)), 7);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_text(nullptr, 8), 0);
}

// The grid carries every row as cells: one precision rule per column and the units in the header.
void testGridCells() {
    LogFixture f;
    f.note(0);
    f.note(quantap_timing_window_ns());
    QuantapTimingGrid g;
    const int rows = quantap_timing_copy_grid(&g);
    QUANTAP_NATIVE_EXPECT(rows >= 3);
    QUANTAP_NATIVE_EXPECT_EQ(rows, g.rowCount);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_header(1), "avg \xC2\xB5s") == 0);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_header(7), "delay ms") == 0);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_header(QUANTAP_TIMING_GRID_COLS), "") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(g.rows[0].kind, (int)quantapTimingGridKindSection);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, 0, 0), "DAC") == 0);
    int render = -1;
    int summary = -1;
    for (int r = 0; r < rows; ++r) {
        if (strcmp(quantap_timing_grid_cell(&g, r, 0), "DAC render") == 0) render = r;
        if (g.rows[r].kind == quantapTimingGridKindSummary) summary = r;
    }
    QUANTAP_NATIVE_EXPECT(render > 0);
    QUANTAP_NATIVE_EXPECT(summary > render);
    // 1000 ns per block: whole µs in the time columns, one decimal in % and ms.
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, render, 1), "1") == 0);
    QUANTAP_NATIVE_EXPECT(strchr(quantap_timing_grid_cell(&g, render, 4), '.') != nullptr);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, summary, 0), "DAC thread") == 0);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, summary, 1), "1") == 0);
    QUANTAP_NATIVE_EXPECT(strstr(quantap_timing_grid_cell(&g, summary, 8), "allowance") != nullptr);
    QUANTAP_NATIVE_EXPECT(strstr(g.coreLoad, "one core") != nullptr);
    QUANTAP_NATIVE_EXPECT(strstr(g.coreLoad, "not of the block-time") != nullptr);
    QUANTAP_NATIVE_EXPECT(strncmp(g.total, "Delay ", 6) == 0);
    QUANTAP_NATIVE_EXPECT(strstr(g.caption, "allowed block") != nullptr);
    QUANTAP_NATIVE_EXPECT(strstr(g.counts, "starve 0") != nullptr);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, rows, 0), "") == 0);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(nullptr, 0, 0), "") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_grid(nullptr), 0);
}

void testOtherAddsToAllowanceAndCoreLoadIsSeparate() {
    LogFixture f;
    f.note(0);
    f.note(quantap_timing_window_ns());
    QuantapTimingGrid g;
    const int rows = quantap_timing_copy_grid(&g);
    int other = -1, render = -1, section = -1;
    for (int r = 0; r < rows; ++r) {
        if (g.rows[r].kind == quantapTimingGridKindSection) section = r;
        if (strcmp(quantap_timing_grid_cell(&g, r, 0), "DAC render") == 0) render = r;
        if (g.rows[r].kind == quantapTimingGridKindOther) other = r;
    }
    QUANTAP_NATIVE_EXPECT(section >= 0);
    QUANTAP_NATIVE_EXPECT(render > section);
    QUANTAP_NATIVE_EXPECT(other > render);
    QUANTAP_NATIVE_EXPECT(strstr(quantap_timing_grid_cell(&g, section, 8), "512 fr") != nullptr);
    const double used = atof(quantap_timing_grid_cell(&g, render, 4));
    const double rest = atof(quantap_timing_grid_cell(&g, other, 4));
    QUANTAP_NATIVE_EXPECT(used + rest > 99.9 && used + rest < 100.1);
    QUANTAP_NATIVE_EXPECT(strcmp(quantap_timing_grid_cell(&g, other, 7), "\xE2\x80\x94") == 0);
    QUANTAP_NATIVE_EXPECT(strstr(g.coreLoad, "Total CPU") == nullptr);
    QUANTAP_NATIVE_EXPECT(strstr(g.total, "of one core") == nullptr);
}

void testGroupedThousands() {
    char buf[32];
    quantap_timing_format_grouped(buf, (int)sizeof(buf), 4096);
    QUANTAP_NATIVE_EXPECT(strcmp(buf, "4,096") == 0);
    quantap_timing_format_grouped(buf, (int)sizeof(buf), 512);
    QUANTAP_NATIVE_EXPECT(strcmp(buf, "512") == 0);
    quantap_timing_format_grouped(buf, (int)sizeof(buf), 1000000);
    QUANTAP_NATIVE_EXPECT(strcmp(buf, "1,000,000") == 0);
    quantap_timing_format_grouped(buf, (int)sizeof(buf), 0);
    QUANTAP_NATIVE_EXPECT(strcmp(buf, "0") == 0);

    LogFixture f;
    f.noteFrames(0, 4096);
    f.noteFrames(quantap_timing_window_ns(), 4096);
    QuantapTimingGrid g;
    const int rows = quantap_timing_copy_grid(&g);
    int section = -1;
    for (int r = 0; r < rows; ++r) {
        if (g.rows[r].kind == quantapTimingGridKindSection) section = r;
    }
    QUANTAP_NATIVE_EXPECT(section >= 0);
    QUANTAP_NATIVE_EXPECT(strstr(quantap_timing_grid_cell(&g, section, 8), "4,096") != nullptr);
    char text[2560];
    QUANTAP_NATIVE_EXPECT(quantap_timing_copy_text(text, (int)sizeof(text)) > 0);
    QUANTAP_NATIVE_EXPECT(strstr(text, "4,096") != nullptr);
}

void testDeviceLatencyFailsWithoutReads() {
    uint32_t frames = 77;
    QUANTAP_NATIVE_EXPECT(quantap_hal_device_latency_frames(0, &frames) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_hal_device_latency_frames(0x7FFFFFF0u, &frames) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(frames, 77u);
}

void testGeneralHidesHeartbeatKeepsWarn() {
    LogFixture f;
    quantap_rt_log_set_amount(quantapLogAmountGeneral);
    const uint64_t w = quantap_timing_window_ns();
    f.note(0);
    f.note(w);
    quantap_now_test_set(w);
    quantap_timing_log_tick();
    int lines = 0, warns = 0;
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 0);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 0);
    quantap_timing_note_skip(1);
    quantap_now_test_set(w + w / 2);
    quantap_timing_log_tick();
    LogFixture::count(&lines, &warns);
    QUANTAP_NATIVE_EXPECT_EQ(lines, 0);
    QUANTAP_NATIVE_EXPECT_EQ(warns, 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AudioTimingLogTests) {
    testCopyTableDoesNotLog();
    testIdleTickIsSilent();
    testHeartbeatEvery30s();
    testChangeAndNewWarnLog();
    testGeneralHidesHeartbeatKeepsWarn();
    testDACFramesField();
    testCopyTextJoinsLines();
    testGridCells();
    testGroupedThousands();
    testOtherAddsToAllowanceAndCoreLoadIsSeparate();
    testDeviceLatencyFailsWithoutReads();
}
