#include "AudioTimingAcc.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"
#include "QuantapRTLog.h"

#include <atomic>
#include <stdio.h>
#include <string.h>
#include <thread>

#include "AudioTimingAcc.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"
#include "QuantapRTLog.h"

#include <atomic>
#include <stdio.h>
#include <string.h>
#include <thread>

namespace AudioTimingTestsSupport {

struct NowGuard {
    NowGuard() {
        quantap_now_test_enable(1);
        quantap_now_test_set(0);
    }
    ~NowGuard() { quantap_now_test_enable(0); }
};

inline void drainLog() {
    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    while (quantap_rt_log_pop(&rec)) {
    }
}

struct Fixture {
    NowGuard clock;
    QuantapTimingAcc acc;
    Fixture() {
        acc.reset();
        quantap_timing_bind(kTThDSP, &acc);
        quantap_timing_reset_composer();
        drainLog();
    }
    ~Fixture() {
        quantap_timing_unbind(kTThDSP, &acc);
        drainLog();
    }
};

inline uint64_t periodAt(double hz) { return static_cast<uint64_t>(std::llround(1e9 * 4096.0 / hz)); }

inline void noteCPU(Fixture& f, uint64_t now, uint64_t period, const uint64_t* stages, int64_t frames, int xf) {
    quantap_now_test_set(now);
    quantap_timing_dsp_note(&f.acc, now, period, 4096, stages, frames, xf);
}

inline void closeWin(Fixture& f, uint64_t now, uint64_t period, const uint64_t* stages, int64_t frames, int xf) {
    noteCPU(f, now, period, stages, frames, xf);
}

} // namespace AudioTimingTestsSupport

namespace {
using namespace AudioTimingTestsSupport;

void testWindowRollover() {
    Fixture f;
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStLift] = 1000;
    noteCPU(f, 0, period, s, 4096, 0);
    QUANTAP_NATIVE_EXPECT_EQ(f.acc.calls, 1u);
    noteCPU(f, quantap_timing_window_ns() - 1, period, s, 4096, 0);
    QUANTAP_NATIVE_EXPECT_EQ(f.acc.calls, 2u);
    noteCPU(f, quantap_timing_window_ns(), period, s, 4096, 0);
    const bool rolled = f.acc.calls == 1u;
    QUANTAP_NATIVE_EXPECT(rolled);
    QuantapTimingPublished snap;
    const bool got = f.acc.tryRead(&snap) != 0;
    QUANTAP_NATIVE_EXPECT(got);
    QUANTAP_NATIVE_EXPECT_EQ(snap.calls, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sumNs[kTStLift], 2000ull);
}

void testAvgMaxSession() {
    Fixture f;
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t a[kTStCount] = {};
    uint64_t b[kTStCount] = {};
    uint64_t c[kTStCount] = {};
    a[kTStPEQ] = 2000;
    b[kTStPEQ] = 8000;
    c[kTStPEQ] = 1000;
    noteCPU(f, 0, period, a, 4096 + 1000, 0);
    noteCPU(f, 1, period, b, 4096 + 3000, 0);
    closeWin(f, quantap_timing_window_ns(), period, c, 1000, 0);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStPEQ].present, 1);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].avgUs, 5.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].maxUs, 8.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].sessMaxUs, 8.0);
    // Depth at read minus half a block: the average wait of a frame in the block read.
    const double tapHz = 4096.0 * 1e9 / (double)period;
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStDSPIn].latMinMs, (3048.0 / tapHz) * 1000.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStDSPIn].latMaxMs, (5048.0 / tapHz) * 1000.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStDSPIn].latMs, (4048.0 / tapHz) * 1000.0, 1e-9);
    closeWin(f, 2 * quantap_timing_window_ns(), period, c, 1000, 0);
    quantap_now_test_set(2 * quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].avgUs, 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].maxUs, 1.0);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStPEQ].sessMaxUs, 8.0);
}

void testOverBudget() {
    Fixture f;
    const uint64_t period = 1000;
    uint64_t s[kTStCount] = {};
    s[kTStLift] = 1500;
    noteCPU(f, 0, period, s, 0, 0);
    closeWin(f, quantap_timing_window_ns(), period, s, 0, 0);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.overBudget, 1ull);
    const bool over = (t.warn & kTWnOverBudget) != 0;
    QUANTAP_NATIVE_EXPECT(over);
}

void testPeriodPercent() {
    Fixture f;
    const uint64_t p44 = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStFIR] = p44 / 10;
    noteCPU(f, 0, p44, s, 4096, 0);
    closeWin(f, quantap_timing_window_ns(), p44, s, 4096, 0);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStFIR].avgPct, 10.0, 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.threadAvgPct[kTThDSP], 10.0, 0.05);

    Fixture g;
    const uint64_t p48 = periodAt(kPCMRate48000);
    s[kTStFIR] = p48 / 8;
    noteCPU(g, 0, p48, s, 4096, 0);
    closeWin(g, quantap_timing_window_ns(), p48, s, 4096, 0);
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStFIR].avgPct, 12.5, 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.threadAvgPct[kTThDSP], 12.5, 0.05);
}

void testStale() {
    Fixture f;
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStLift] = 100;
    noteCPU(f, 0, period, s, 4096, 0);
    closeWin(f, quantap_timing_window_ns(), period, s, 4096, 0);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns() + 4000000000ull);
    quantap_timing_copy_table(&t);
    const bool fresh = (t.warn & kTWnStale) == 0;
    QUANTAP_NATIVE_EXPECT(fresh);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStLift].present, 1);
    quantap_now_test_set(quantap_timing_window_ns() + 4000000001ull);
    quantap_timing_copy_table(&t);
    const bool stale = (t.warn & kTWnStale) != 0;
    QUANTAP_NATIVE_EXPECT(stale);
}

void testSeqlock() {
    QuantapTimingAcc acc;
    acc.reset();
    std::atomic<bool> writerPublished{false};
    std::atomic<int> stop{0};
    std::thread writer([&] {
        uint64_t now = 0;
        uint64_t stages[kTStCount] = {};
        const uint64_t period = 1'000'000ull;
        for (uint64_t i = 0; stop.load(std::memory_order_relaxed) == 0; ++i) {
            stages[kTStLift] = 10 + (i % 50);
            stages[kTStPEQ] = 20 + (i % 30);
            stages[kTStABWrite] = 5;
            now += 1000;
            if ((i % 256) == 0) now += quantap_timing_window_ns();
            quantap_timing_dsp_note(&acc, now, period, 4096, stages, 100, 1);
            if (i == 256) {
                writerPublished.store(true, std::memory_order_release);
            }
        }
    });
    while (!writerPublished.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    int ok = 0;
    for (int i = 0; i < 20000; ++i) {
        QuantapTimingPublished snap;
        if (acc.tryRead(&snap) == 0) continue;
        uint64_t sum = 0;
        for (int st = 0; st < kTStCount; ++st) {
            if (quantap_timing_stage_is_cpu(st) != 0) sum += snap.sumNs[st];
        }
        const bool held = sum <= snap.threadSumNs;
        QUANTAP_NATIVE_EXPECT(held);
        if (held) ok += 1;
    }
    stop.store(1, std::memory_order_relaxed);
    writer.join();
    QUANTAP_NATIVE_EXPECT(ok > 100);
}

// Stage and thread columns share one basis: per DSP block, from the same nanoseconds. A 4096-frame
// block at 44.1 kHz is 92.9 ms, so 7 ms FIR + 3 ms limiter is a 10 ms thread at 10.8%.

// Starve counts input gaps (a block more than 1.5 periods after the last), not empty polls.

} // namespace

int runAudioTimingTestsMore();

QUANTAP_NATIVE_BELT(AudioTimingTests) {
    const int start = quantap::native_test::failureCount();
    testWindowRollover();
    testAvgMaxSession();
    testOverBudget();
    testPeriodPercent();
    testStale();
    testSeqlock();
    drainLog();
    if (runAudioTimingTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace AudioTimingTestsSupport;

int widthOf(const char* s) { return quantap_timing_line_display_width(s); }

void testFormatterWidth() {
    QuantapTimingTable t{};
    t.tapHz = kPCMRate44100;
    t.blockFrames = 4096;
    t.threadPresent[kTThDSP] = 1;
    t.threadAvgPct[kTThDSP] = 3.5;
    t.threadMaxPct[kTThDSP] = 4.7;
    t.threadSessMaxPct[kTThDSP] = 4.7;
    t.headroomPct[kTThDSP] = 95;
    const int stages[] = {kTStLift, kTStPEQ, kTStLimiter, kTStDSPIn};
    const double vals[] = {0.0, 999.9, 1000.0, 99999.0};
    for (int i = 0; i < 4; ++i) {
        QuantapTimingRow& r = t.rows[stages[i]];
        r.stage = stages[i];
        r.thread = kTThDSP;
        r.present = 1;
        r.avgUs = vals[i];
        r.maxUs = vals[i];
        r.sessMaxUs = vals[i];
        r.avgPct = 0.1;
        r.maxPct = 21.0;
        r.sessMaxPct = 21.0;
        r.warn = (r.maxPct > 20.0) ? 1 : 0;
        if (stages[i] == kTStDSPIn) {
            r.avgUs = 0;
            r.maxUs = 0;
            r.latMs = 46.4;
            r.latMinMs = 12;
            r.latMaxMs = 93;
        }
        if (stages[i] == kTStPEQ) {
            r.latMs = 0;
            r.latMinMs = 0;
            r.latMaxMs = 0;
        }
    }
    quantap_timing_format_table(&t);
    QUANTAP_NATIVE_EXPECT(t.lineCount > 4);
    int width = -1;
    int rows = 0;
    for (int i = 0; i < t.lineCount; ++i) {
        if (t.lines[i][0] == '\0') continue;
        const int w = widthOf(t.lines[i]);
        if (width < 0) width = w;
        const bool same = w == width;
        QUANTAP_NATIVE_EXPECT(same);
        rows += 1;
    }
    QUANTAP_NATIVE_EXPECT(rows > 4);
    QUANTAP_NATIVE_EXPECT(width > 40);
    bool sawDash = false;
    bool sawBang = false;
    for (int i = 0; i < t.lineCount; ++i) {
        if (strstr(t.lines[i], "\xE2\x80\x94") != nullptr) sawDash = true;
        if (t.lines[i][0] == '!') sawBang = true;
    }
    QUANTAP_NATIVE_EXPECT(sawDash);
    QUANTAP_NATIVE_EXPECT(sawBang);
}

void testLogFits() {
    QuantapTimingTable t{};
    t.tapHz = 705600;
    t.dacHz = 768000;
    t.multiplier = 16;
    t.totalCorePct = 999.9;
    t.totalLatMs = 9999;
    t.totalLatMinMs = 9999;
    t.totalLatMaxMs = 9999;
    t.skips = 9999;
    t.underruns = 9999;
    t.overBudget = 9999;
    t.tapDrops = 9999;
    t.dspInStarve = 9999;
    t.threadAvgPct[kTThTapPack] = 999.9;
    t.threadMaxPct[kTThTapPack] = 999.9;
    t.threadAvgPct[kTThDSP] = 999.9;
    t.threadMaxPct[kTThDSP] = 999.9;
    t.threadAvgPct[kTThDAC] = 999.9;
    t.threadMaxPct[kTThDAC] = 999.9;
    const int ids[] = {kTStTapIOProc, kTStHandoff, kTStGrid, kTStHunt, kTStConvert, kTStTapRing, kTStDSPIn, kTStLift,
                       kTStPEQ, kTStCrossfeed, kTStFIR, kTStLimiter, kTStPack, kTStABWrite, kTStEgress, kTStDACRender, kTStDevice};
    for (int i = 0; i < 17; ++i) {
        QuantapTimingRow& r = t.rows[ids[i]];
        r.stage = ids[i];
        r.present = 1;
        r.avgUs = 99999;
        r.maxUs = 99999;
        r.latMs = (ids[i] == kTStEgress) ? 9999 : 999.9;
    }
    char line[1024];
    const int n = quantap_timing_format_log(&t, line, (int)sizeof(line));
    QUANTAP_NATIVE_EXPECT(n > 200);
    QUANTAP_NATIVE_EXPECT(static_cast<size_t>(n) + 1u <= sizeof(((QuantapRTLogRecord*)nullptr)->text));
}

void testThreadMatchesStages() {
    Fixture f;
    QuantapTimingAcc io;
    io.reset();
    quantap_timing_bind(kTThTapIO, &io);
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStFIR] = 7000000;
    s[kTStLimiter] = 3000000;
    uint64_t tap[kTStCount] = {};
    tap[kTStTapIOProc] = 9000;
    const uint64_t tapPeriod = quantap_timing_period_ns(512, kPCMRate44100);
    for (int i = 0; i < 2; ++i) {
        const uint64_t now = (uint64_t)i * quantap_timing_window_ns();
        quantap_timing_note(&io, now, tapPeriod, 512, tap, 0, 0, tap[kTStTapIOProc]);
        closeWin(f, now, period, s, 4096 + 10240, 0);
    }
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.threadAvgUs[kTThDSP], 10000.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStFIR].avgUs + t.rows[kTStLimiter].avgUs, t.threadAvgUs[kTThDSP], 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.threadAvgPct[kTThDSP], 100.0 * 10000.0 / ((double)period / 1000.0), 1e-6);
    QUANTAP_NATIVE_EXPECT_EQ(t.blockFrames, 4096);
    // The IO thread total is its stage, not 0 for want of a period.
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.threadAvgUs[kTThTapIO], 9.0, 1e-9);
    QUANTAP_NATIVE_EXPECT(t.threadAvgPct[kTThTapIO] > 0.0);
    // Total latency counts the 10 ms of block processing on top of the rows.
    double rows = 0;
    for (int i = 0; i < kTStCount; ++i) {
        if (t.rows[i].present != 0 && quantap_timing_stage_has_lat(i) != 0) rows += t.rows[i].latMs;
    }
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.totalLatMs, rows + 10.0, 1e-6);
    quantap_timing_unbind(kTThTapIO, &io);
}

void testStarveCountsGaps() {
    Fixture f;
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStLift] = 1000;
    uint64_t now = 0;
    for (int i = 0; i < 4; ++i) {
        noteCPU(f, now, period, s, 4096, 0);
        for (int poll = 1; poll < 40; ++poll) quantap_timing_dsp_tick(&f.acc, now + (uint64_t)poll * 2000000ull);
        now += period;
    }
    QUANTAP_NATIVE_EXPECT_EQ(f.acc.starveNow, 0ull);
    now += period;
    noteCPU(f, now, period, s, 4096, 0);
    QUANTAP_NATIVE_EXPECT_EQ(f.acc.starveNow, 1ull);
    quantap_timing_dsp_tick(&f.acc, now + quantap_timing_window_ns());
    QuantapTimingTable t{};
    quantap_now_test_set(now + quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.dspInStarve, 1ull);
}

void testCrossfeedPresence() {
    Fixture f;
    const uint64_t period = periodAt(kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStCrossfeed] = 1000;
    noteCPU(f, 0, period, s, 4096, 0);
    closeWin(f, quantap_timing_window_ns(), period, s, 4096, 0);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStCrossfeed].present, 0);
    noteCPU(f, quantap_timing_window_ns() + 1, period, s, 4096, 1);
    closeWin(f, 2 * quantap_timing_window_ns(), period, s, 4096, 1);
    quantap_now_test_set(2 * quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStCrossfeed].present, 1);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStCrossfeed].latMs, 0.0);
}

} // namespace

int runAudioTimingTestsMore() {
    const int start = quantap::native_test::failureCount();
    testFormatterWidth();
    testLogFits();
    testThreadMatchesStages();
    testStarveCountsGaps();
    testCrossfeedPresence();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runAudioTimingTestsMore() { return more_section::runAudioTimingTestsMore(); }
